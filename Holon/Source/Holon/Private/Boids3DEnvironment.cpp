#include "Boids3DEnvironment.h"
#include "Boids3DMath.h"
#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Engine/World.h"

namespace
{
    // 在真正的世界球扫之外，也检测水域盒子的出口；返回更早发生的阻挡。
    bool Sweep(UWorld& World, const FVector& Start, const FVector& End,
        const FBoids3DEnvironmentSettings& Settings, const FCollisionQueryParams& Params, FHitResult& Hit)
    {
        const float Radius = FMath::Clamp(Settings.Radius, 1.f, 500.f);
        bool bBlocked = World.SweepSingleByChannel(Hit, Start, End, FQuat::Identity, ECC_Pawn,
            FCollisionShape::MakeSphere(Radius), Params);
        const FBox Bounds = FishBoids3DEnvironment::CenterBounds(Settings);
        const FVector Delta = End - Start;
        for (int32 Axis = 0; Axis < 3; ++Axis)
        {
            double Time = 2.;
            FVector Normal = FVector::ZeroVector;
            if (Delta[Axis] > 1.e-8 && End[Axis] > Bounds.Max[Axis])
            {
                Time = (Bounds.Max[Axis] - Start[Axis]) / Delta[Axis];
                Normal[Axis] = -1.;
            }
            else if (Delta[Axis] < -1.e-8 && End[Axis] < Bounds.Min[Axis])
            {
                Time = (Bounds.Min[Axis] - Start[Axis]) / Delta[Axis];
                Normal[Axis] = 1.;
            }
            if (Time >= 0. && Time <= 1. && (!bBlocked || Time < Hit.Time))
            {
                Hit = FHitResult();
                Hit.bBlockingHit = true;
                Hit.Time = Time;
                Hit.Normal = Hit.ImpactNormal = Normal;
                Hit.Distance = Delta.Size() * Time;
                Hit.Location = Start + Delta * Time;
                bBlocked = true;
            }
        }
        return bBlocked;
    }

    // 检查真正的球体是否嵌在世界障碍中，而不是只检查中心点。
    bool Overlapping(UWorld& World, const FVector& Position, const FBoids3DEnvironmentSettings& Settings,
        const FCollisionQueryParams& Params)
    {
        return World.OverlapBlockingTestByChannel(Position, FQuat::Identity, ECC_Pawn,
            FCollisionShape::MakeSphere(FMath::Clamp(Settings.Radius, 1.f, 500.f)), Params);
    }
}

// 获取鱼中心允许活动的范围，包含身体半径与表面余量。
FBox FishBoids3DEnvironment::CenterBounds(const FBoids3DEnvironmentSettings& Settings)
{
    const FVector Inset(FMath::Clamp(Settings.Radius, 1.f, 500.f) + FMath::Max(0.1f, Settings.SkinWidth));
    return FBox(Settings.WaterMin + Inset, Settings.WaterMax - Inset);
}

// [软边界] 提前 260 cm 回转；不会直接把鱼传送到盒子内部。
FVector FishBoids3DEnvironment::BoundaryForce(const FVector& Position, const FVector& Velocity,
    const FBoids3DEnvironmentSettings& Settings)
{
    const FBox Bounds = CenterBounds(Settings);
    FVector Force = FVector::ZeroVector;
    for (int32 Axis = 0; Axis < 3; ++Axis)
    {
        const double Lower = FMath::Clamp((260. - (Position[Axis] - Bounds.Min[Axis])) / 260., 0., 1.);
        const double Upper = FMath::Clamp((260. - (Bounds.Max[Axis] - Position[Axis])) / 260., 0., 1.);
        Force[Axis] = (Lower - Upper) * 420.;
    }
    return Force;
}

// [避障] 方向从鱼中心发出；局部 +X 对齐前进方向，不把球面点当作新的扫描起点。
FBoids3DProbe FishBoids3DEnvironment::Probe(UWorld& World, const FVector& Position, const FVector& Forward,
    const TArray<FVector>& Directions, const FVector& PreviousAvoidance,
    const FBoids3DEnvironmentSettings& Settings, const FCollisionQueryParams& Params)
{
    FBoids3DProbe Result;
    Result.Direction = Forward.GetSafeNormal(SMALL_NUMBER, FVector::ForwardVector);
    Result.Clearance = Settings.LookAhead;
    FHitResult Hit;
    ++Result.Queries;
    if (!Sweep(World, Position, Position + Result.Direction * Settings.LookAhead, Settings, Params, Hit)) { return Result; }
    Result.bThreat = true;
    Result.bHasClearDirection = false;
    Result.Clearance = Hit.bStartPenetrating ? 0. : Hit.Distance;

    // 延续短时间内已选中的绕行方向，减少在障碍前左右抖动；正前方已畅通时不会走到这里。
    if (!PreviousAvoidance.IsNearlyZero())
    {
        ++Result.Queries;
        if (!Sweep(World, Position, Position + PreviousAvoidance.GetSafeNormal() * Settings.LookAhead, Settings, Params, Hit))
        {
            Result.Direction = PreviousAvoidance.GetSafeNormal();
            Result.Clearance = Settings.LookAhead;
            Result.bHasClearDirection = true;
            return Result;
        }
    }
    const FQuat LocalToWorld = FishBoids3D::FacingRotation(Result.Direction, FQuat::Identity);
    for (const FVector& LocalDirection : Directions)
    {
        const FVector Direction = LocalToWorld.RotateVector(LocalDirection).GetSafeNormal();
        ++Result.Queries;
        if (!Sweep(World, Position, Position + Direction * Settings.LookAhead, Settings, Params, Hit))
        {
            Result.Direction = Direction;
            Result.Clearance = Settings.LookAhead;
            Result.bHasClearDirection = true;
            return Result;
        }
        const double Clearance = Hit.bStartPenetrating ? 0. : Hit.Distance;
        if (Clearance > Result.Clearance)
        {
            Result.Clearance = Clearance;
            Result.Direction = Direction;
        }
    }
    // 所有方向都受阻：只选择空隙最大的方向，真正能走多远还要通过 Move 约束。
    return Result;
}

// [碰撞约束] 全三维法线与位移，不再清零 Z；每次滑动都重新检查剩余路径。
FBoids3DMove FishBoids3DEnvironment::Move(UWorld& World, const FVector& Start, const FVector& End,
    const FVector& Velocity, const FBoids3DEnvironmentSettings& Settings, const FCollisionQueryParams& InParams)
{
    FBoids3DMove Result;
    Result.Position = Start;
    Result.Velocity = Velocity;
    if (Start.ContainsNaN() || End.ContainsNaN() || Velocity.ContainsNaN())
    {
        Result.Velocity = FVector::ZeroVector;
        Result.bUnresolved = true;
        return Result;
    }
    const FBox Bounds = CenterBounds(Settings);
    FCollisionQueryParams Params(InParams);
    Params.bFindInitialOverlaps = true;
    // 出生位置越界只恢复到边界内；随后检查该位置是否仍与石头重叠。
    Result.Position = Bounds.GetClosestPointTo(Start);
    const double Skin = FMath::Clamp(double(Settings.SkinWidth), 0.1, 10.);
    for (int32 Attempt = 0; Attempt < 6; ++Attempt)
    {
        FHitResult Hit;
        World.SweepSingleByChannel(Hit, Result.Position, Result.Position, FQuat::Identity, ECC_Pawn,
            FCollisionShape::MakeSphere(FMath::Clamp(Settings.Radius, 1.f, 500.f)), Params);
        if (!Hit.bStartPenetrating) { break; }
        ++Result.BlockingHits;
        Result.Position = Bounds.GetClosestPointTo(Result.Position + Hit.Normal * (Hit.PenetrationDepth + Skin));
    }
    if (Overlapping(World, Result.Position, Settings, Params))
    {
        Result.Velocity = FVector::ZeroVector;
        Result.bUnresolved = true;
        return Result;
    }
    FVector SafePosition = Result.Position;
    FVector Remaining = End - Start;
    for (int32 Iteration = 0; Iteration < FMath::Clamp(Settings.MaxSlides, 1, 8) && !Remaining.IsNearlyZero(0.0001); ++Iteration)
    {
        FHitResult Hit;
        if (!Sweep(World, Result.Position, Result.Position + Remaining, Settings, Params, Hit))
        {
            Result.Position += Remaining;
            break;
        }
        ++Result.BlockingHits;
        if (Hit.bStartPenetrating)
        {
            Result.Position = SafePosition;
            Result.Velocity = FVector::ZeroVector;
            break;
        }
        const double Fraction = FMath::Clamp(double(Hit.Time) - Skin / Remaining.Size(), 0., 1.);
        const FVector Candidate = Result.Position + Remaining * Fraction;
        if (Overlapping(World, Candidate, Settings, Params))
        {
            Result.Velocity = FVector::ZeroVector;
            break;
        }
        Result.Position = SafePosition = Candidate;
        Remaining *= 1. - Fraction;
        Remaining -= Hit.Normal * FMath::Min(0., FVector::DotProduct(Remaining, Hit.Normal));
        Result.Velocity -= Hit.Normal * FMath::Min(0., FVector::DotProduct(Result.Velocity, Hit.Normal));
    }
    if (Overlapping(World, Result.Position, Settings, Params) || !Bounds.IsInsideOrOn(Result.Position))
    {
        Result.Position = SafePosition;
        Result.Velocity = FVector::ZeroVector;
    }
    return Result;
}
