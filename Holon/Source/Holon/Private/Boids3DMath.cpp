#include "Boids3DMath.h"

// [核心 BOIDS 辅助] 只缩短过大的向量，不改变方向。
FVector FishBoids3D::Limit(const FVector& Value, double Maximum)
{
    return Value.GetClampedToMaxSize(FMath::Max(0., Maximum));
}

// [避障方向] 使用黄金角和等间隔轴向坐标布点；不需要逐项计算斐波那契数列。
TArray<FVector> FishBoids3D::FibonacciDirections(int32 Count)
{
    Count = FMath::Clamp(Count, 8, 128);
    TArray<FVector> Directions;
    Directions.Reserve(Count);
    const double GoldenAngle = PI * (3. - FMath::Sqrt(5.));
    for (int32 Index = 0; Index < Count; ++Index)
    {
        const double X = 1. - 2. * (Index + 0.5) / Count;
        const double Radius = FMath::Sqrt(FMath::Max(0., 1. - X * X));
        const double Angle = Index * GoldenAngle;
        Directions.Emplace(X, Radius * FMath::Cos(Angle), Radius * FMath::Sin(Angle));
    }
    return Directions;
}

// ===== [核心 BOIDS 3D 开始] 纯数学，不查询 UE 场景 =====
// 为一条鱼合并三维分离、对齐、聚合和首领吸引，所有鱼都读取同一份旧状态。
FVector FishBoids3D::ComputeAcceleration(int32 Index, const TArray<FBoid3DState>& Snapshot,
    const FVector& LeaderPosition, const FVector& LeaderVelocity, const FBoids3DSettings& Settings, double Time)
{
    if (!Snapshot.IsValidIndex(Index)) { return FVector::ZeroVector; }
    const FBoid3DState& Self = Snapshot[Index];
    FVector Separation = FVector::ZeroVector;
    FVector Positions = FVector::ZeroVector;
    FVector Velocities = FVector::ZeroVector;
    int32 Neighbors = 0;
    for (int32 Other = 0; Other < Snapshot.Num(); ++Other)
    {
        if (Other == Index) { continue; }
        FVector Away = Self.Position - Snapshot[Other].Position;
        const double DistanceSquared = Away.SizeSquared();
        if (DistanceSquared < FMath::Square(Settings.NeighborRadius))
        {
            Positions += Snapshot[Other].Position;
            Velocities += Snapshot[Other].Velocity;
            ++Neighbors;
        }
        if (DistanceSquared < FMath::Square(Settings.SeparationRadius))
        {
            if (DistanceSquared < 1.e-8)
            {
                // 完全重叠时依稳定 Id 生成相反方向，避免 NaN，也不依赖数组排列。
                const double Angle = (FMath::Min(Self.Id, Snapshot[Other].Id) * 37
                    + FMath::Max(Self.Id, Snapshot[Other].Id) * 71 + 1) * 0.37;
                Away = FVector(FMath::Cos(Angle), FMath::Sin(Angle), FMath::Sin(Angle * 1.7)).GetSafeNormal()
                    * (Self.Id < Snapshot[Other].Id ? 1. : -1.);
            }
            Separation += Away / FMath::Max(1., DistanceSquared);
        }
    }
    const double MaxSpeed = FMath::Max(1.f, Settings.MaxSpeed);
    const double MaxAcceleration = FMath::Max(1.f, Settings.MaxAcceleration);
    FVector Acceleration = FVector::ZeroVector;
    const FVector AwayFromLeader = Self.Position - LeaderPosition;
    if (AwayFromLeader.SizeSquared() < FMath::Square(Settings.SeparationRadius * 1.4))
    {
        Separation += AwayFromLeader / FMath::Max(1., AwayFromLeader.SizeSquared());
    }
    // 规则 1：分离，给邻居和首领留出空间；不是刚体碰撞。
    if (Settings.bSeparation && !Separation.IsNearlyZero())
    {
        Acceleration += Limit((Separation.GetSafeNormal() * MaxSpeed - Self.Velocity) * 2., MaxAcceleration)
            * Settings.SeparationWeight;
    }
    if (Neighbors > 0)
    {
        // 规则 2：对齐邻居的三维平均速度。
        if (Settings.bAlignment)
        {
            Acceleration += Limit((Velocities / Neighbors - Self.Velocity) * 2., MaxAcceleration) * Settings.AlignmentWeight;
        }
        // 规则 3：靠近邻居中心，但不能瞬移到中心。
        if (Settings.bCohesion)
        {
            const FVector Offset = Positions / Neighbors - Self.Position;
            Acceleration += Limit((Offset.GetSafeNormal() * MaxSpeed - Self.Velocity) * 2., MaxAcceleration) * Settings.CohesionWeight;
        }
    }
    if (Settings.bLeaderAttraction)
    {
        FVector Offset = LeaderPosition - Self.Position;
        // [立体跟随] 不把所有鱼吸到同一高度；不同鱼有柔和的高度偏好，而不是固定队形槽位。
        const double PreferredDepth = FMath::Sin((Self.Id + 1) * 2.399963) * Settings.DepthSpread * 0.8;
        Offset.Z = (LeaderPosition.Z + PreferredDepth - Self.Position.Z) * 0.7;
        const FVector DesiredVelocity = Limit(LeaderVelocity + Offset * 1.1, MaxSpeed);
        Acceleration += Limit((DesiredVelocity - Self.Velocity) * 2., MaxAcceleration) * Settings.LeaderWeight;
    }
    // 小幅连续转向扰动帮助保持体积；只加力，不直接改位置或绕过碰撞。
    Acceleration.Z += FMath::Sin(Time * 0.8 + Self.Id * 1.91) * 18.;
    return Limit(Acceleration, MaxAcceleration);
}

// [核心 BOIDS] 应用力，再限制真实速度方向的转角；不是只让模型看起来转得慢。
void FishBoids3D::Integrate(FBoid3DState& State, const FVector& Acceleration,
    const FBoids3DSettings& Settings, double Step, bool bAllowStop)
{
    if (Step <= 0. || !FMath::IsFinite(Step) || Acceleration.ContainsNaN()) { return; }
    FVector DesiredVelocity = Limit(State.Velocity + Limit(Acceleration, Settings.MaxAcceleration) * Step, Settings.MaxSpeed);
    const double Minimum = bAllowStop ? 0. : FMath::Min(Settings.MinSpeed, Settings.MaxSpeed);
    const double Speed = FMath::Clamp(DesiredVelocity.Size(), Minimum, double(FMath::Max(1.f, Settings.MaxSpeed)));
    FVector Direction = DesiredVelocity.GetSafeNormal();
    const FVector PreviousDirection = State.Forward.GetSafeNormal(SMALL_NUMBER, FVector::ForwardVector);
    if (Direction.IsNearlyZero()) { Direction = PreviousDirection; }
    const double Angle = FMath::Acos(FMath::Clamp(FVector::DotProduct(PreviousDirection, Direction), -1., 1.));
    if (Angle > 1.e-6)
    {
        const double Fraction = FMath::Min(1., FMath::DegreesToRadians(Settings.MaxTurnRate) * Step / Angle);
        Direction = FQuat::Slerp(FQuat::Identity, FQuat::FindBetweenNormals(PreviousDirection, Direction), Fraction)
            .RotateVector(PreviousDirection).GetSafeNormal();
    }
    State.Velocity = Direction * Speed;
    if (Speed > 0.01) { State.Forward = Direction; }
    State.Position += State.Velocity * Step;
}
// ===== [核心 BOIDS 3D 结束] =====

// 保持背部朝上；接近竖直游动时保留上一帧的参考上方向，避免突然翻面。
FQuat FishBoids3D::FacingRotation(const FVector& Forward, const FQuat& Previous)
{
    const FVector Direction = Forward.GetSafeNormal(SMALL_NUMBER, FVector::ForwardVector);
    FVector Up = FVector::UpVector - Direction * FVector::DotProduct(FVector::UpVector, Direction);
    if (Up.SizeSquared() < 0.01)
    {
        Up = Previous.GetUpVector() - Direction * FVector::DotProduct(Previous.GetUpVector(), Direction);
    }
    if (Up.IsNearlyZero()) { Up = FVector::RightVector; }
    return FRotationMatrix::MakeFromXZ(Direction, Up.GetSafeNormal()).ToQuat();
}
