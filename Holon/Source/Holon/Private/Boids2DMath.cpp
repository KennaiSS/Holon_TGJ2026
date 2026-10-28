#include "Boids2DMath.h"

// 阅读入口：[核心 BOIDS] ComputeAcceleration 计算转向力，Advance 更新速度和位置。
// 这里仅处理 XY 平面的数学状态，不创建 Actor，也不负责画鱼、相机或调试界面。
namespace
{
    // [BOIDS 辅助] 限制向量长度：方向不变，只把过大的速度或加速度缩短。
    FVector2D LimitLength(const FVector2D& Value, double Maximum)
    {
        const double LengthSquared = Value.SizeSquared();
        return LengthSquared > Maximum * Maximum
            ? Value.GetSafeNormal() * Maximum : Value;
    }

    // [BOIDS 辅助] 根据目标方向和当前速度，计算一个有上限的转向加速度。
    FVector2D Seek(const FVector2D& Offset, const FVector2D& Velocity, double Speed, double Acceleration)
    {
        if (Offset.IsNearlyZero())
        {
            return FVector2D::ZeroVector;
        }
        return LimitLength((Offset.GetSafeNormal() * Speed - Velocity) * 2., Acceleration);
    }
}

// [鼠标控制] 求相机射线与游泳水平面的交点；平行、背向或无效射线返回 false。
bool FishBoids2D::ProjectRayToPlane(const FVector& Origin, const FVector& Direction,
    double PlaneHeight, FVector& OutPoint)
{
    if (Origin.ContainsNaN() || Direction.ContainsNaN() || !FMath::IsFinite(PlaneHeight)
        || FMath::Abs(Direction.Z) < 1.e-8)
    {
        return false;
    }
    const double Distance = (PlaneHeight - Origin.Z) / Direction.Z;
    if (Distance < 0. || !FMath::IsFinite(Distance))
    {
        return false;
    }
    OutPoint = Origin + Direction * Distance;
    OutPoint.Z = PlaneHeight;
    return !OutPoint.ContainsNaN();
}

// ===== [核心 BOIDS 开始] 鱼群行为计算，不包含 DEBUG 代码 =====
// [核心 BOIDS] 为一条鱼合并分离、对齐、聚合及额外的首领吸引力，返回最终加速度。
FVector2D FishBoids2D::ComputeAcceleration(int32 Index, const TArray<FBoid2DState>& Snapshot,
    const FVector2D& LeaderPosition, const FVector2D& LeaderVelocity, const FBoids2DSettings& Settings)
{
    if (!Snapshot.IsValidIndex(Index))
    {
        return FVector2D::ZeroVector;
    }
    const FBoid2DState& Self = Snapshot[Index];
    const double MaxSpeed = FMath::Max(1., double(Settings.MaxSpeed));
    const double MaxAcceleration = FMath::Max(1., double(Settings.MaxAcceleration));
    const double NeighborRadius = FMath::Max(1., double(Settings.NeighborRadius));
    const double SeparationRadius = FMath::Max(1., double(Settings.SeparationRadius));
    FVector2D Separation = FVector2D::ZeroVector;
    FVector2D PositionSum = FVector2D::ZeroVector;
    FVector2D VelocitySum = FVector2D::ZeroVector;
    int32 NeighborCount = 0;

    // 邻居搜索：只读取本步尚未更新的共享快照，收集附近鱼的位置和速度。
    // 当前逐一检查其他鱼，整群一轮约为 O(N²)，适合先验证小鱼群原型。
    for (int32 Other = 0; Other < Snapshot.Num(); ++Other)
    {
        if (Other == Index)
        {
            continue;
        }
        FVector2D Away = Self.Position - Snapshot[Other].Position;
        const double DistanceSquared = Away.SizeSquared();
        if (DistanceSquared < NeighborRadius * NeighborRadius)
        {
            PositionSum += Snapshot[Other].Position;
            VelocitySum += Snapshot[Other].Velocity;
            ++NeighborCount;
        }
        if (DistanceSquared < SeparationRadius * SeparationRadius)
        {
            // 分离准备：过近的鱼产生推开方向；这是软性避让，不是物理碰撞。
            if (DistanceSquared < 1.e-8)
            {
                // 完全重叠时给两条鱼相反的分离方向，避免零向量使它们一直挤在一起。
                const double Angle = (FMath::Min(Index, Other) * 37 + FMath::Max(Index, Other) * 71) * 0.37;
                Away = FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * (Index < Other ? 1. : -1.);
            }
            Separation += Away / FMath::Max(1., DistanceSquared);
        }
    }

    // 分离扩展：也给首领留一点空间，避免跟随鱼全部挤到首领身上。
    const FVector2D AwayFromLeader = Self.Position - LeaderPosition;
    if (AwayFromLeader.SizeSquared() < FMath::Square(SeparationRadius * 1.4))
    {
        Separation += AwayFromLeader / FMath::Max(1., AwayFromLeader.SizeSquared());
    }

    FVector2D Acceleration = FVector2D::ZeroVector;
    if (Settings.bSeparation)
    {
        // 规则 1 / Separation 分离：离近邻远一点。
        Acceleration += Seek(Separation, Self.Velocity, MaxSpeed, MaxAcceleration) * Settings.SeparationWeight;
    }
    if (NeighborCount > 0)
    {
        if (Settings.bAlignment)
        {
            // 规则 2 / Alignment 对齐：让自己的速度接近邻居的平均速度。
            Acceleration += LimitLength((VelocitySum / NeighborCount - Self.Velocity) * 2., MaxAcceleration)
                * Settings.AlignmentWeight;
        }
        if (Settings.bCohesion)
        {
            // 规则 3 / Cohesion 聚合：游向邻居的平均位置，不让小群轻易散开。
            Acceleration += Seek(PositionSum / NeighborCount - Self.Position, Self.Velocity,
                MaxSpeed, MaxAcceleration) * Settings.CohesionWeight;
        }
    }
    if (Settings.bLeaderAttraction)
    {
        // 项目扩展 / 首领吸引：结合首领的位置与速度追随它，不属于经典三规则。
        const FVector2D DesiredVelocity = LimitLength(LeaderVelocity + (LeaderPosition - Self.Position) * 1.1,
            MaxSpeed);
        Acceleration += LimitLength((DesiredVelocity - Self.Velocity) * 2., MaxAcceleration)
            * Settings.LeaderAttractionWeight;
    }
    // 合并各项权重后再限幅，避免一帧内突然大幅改变速度。
    return LimitLength(Acceleration, MaxAcceleration);
}

// [核心 BOIDS] 推进一步模拟：先为全体算加速度，再统一更新速度和位置。
void FishBoids2D::Advance(TArray<FBoid2DState>& States, const FVector2D& LeaderPosition,
    const FVector2D& LeaderVelocity, const FBoids2DSettings& Settings, double StepSeconds)
{
    if (StepSeconds <= 0. || !FMath::IsFinite(StepSeconds))
    {
        return;
    }
    const double MaxSpeed = FMath::Max(1., double(Settings.MaxSpeed));
    const double MinSpeed = FMath::Clamp(double(Settings.MinSpeed), 0., MaxSpeed);
    TArray<FVector2D, TInlineAllocator<128>> Accelerations;
    Accelerations.Reserve(States.Num());
    // 第一阶段只读旧状态，不移动任何鱼，保证结果不依赖鱼的更新顺序。
    for (int32 Index = 0; Index < States.Num(); ++Index)
    {
        Accelerations.Add(ComputeAcceleration(Index, States, LeaderPosition, LeaderVelocity, Settings));
    }
    // 第二阶段应用加速度：速度 += 加速度 × 时间，位置 += 速度 × 时间。
    for (int32 Index = 0; Index < States.Num(); ++Index)
    {
        FBoid2DState& State = States[Index];
        const FVector2D PreviousDirection = State.Velocity.GetSafeNormal();
        State.Velocity = LimitLength(State.Velocity + Accelerations[Index] * StepSeconds, MaxSpeed);
        if (State.Velocity.SizeSquared() < MinSpeed * MinSpeed)
        {
            // 保留最低巡航速度；没有有效方向时使用旧方向或默认的 +X 方向。
            FVector2D Direction = State.Velocity.GetSafeNormal();
            if (Direction.IsNearlyZero())
            {
                Direction = PreviousDirection.IsNearlyZero() ? FVector2D(1., 0.) : PreviousDirection;
            }
            State.Velocity = Direction * MinSpeed;
        }
        State.Position += State.Velocity * StepSeconds;
    }
}
// ===== [核心 BOIDS 结束] =====
