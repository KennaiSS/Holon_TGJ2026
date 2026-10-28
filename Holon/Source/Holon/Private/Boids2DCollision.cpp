#include "Boids2DCollision.h"

#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Engine/World.h"

// 本文件不是 Boids 的转向算法，而是 Boids 算完后、显示网格前的世界碰撞约束。
namespace
{
    // 将碰撞法线压到 XY 平面；鱼不能靠升高或降低 Z 来穿过障碍。
    FVector GetPlanarNormal(const FVector& Normal)
    {
        return FVector(Normal.X, Normal.Y, 0.).GetSafeNormal();
    }

    // 去掉向量中朝墙内的部分，保留沿墙或离墙的部分；也允许速度变成零。
    FVector ClipIntoWall(const FVector& Value, const FVector& Normal)
    {
        return Value - Normal * FMath::Min(0., FVector::DotProduct(Value, Normal));
    }

    // 尝试把出生时已嵌入障碍的鱼推出表面；无法在固定高度解开时停止并报告。
    bool RecoverInitialOverlap(UWorld& World, const FCollisionShape& Shape,
        const FCollisionQueryParams& Params, double Skin, FBoids2DCollisionResult& Result)
    {
        constexpr int32 MaxRecoveryIterations = 6;
        for (int32 Attempt = 0; Attempt < MaxRecoveryIterations; ++Attempt)
        {
            FHitResult Hit;
            World.SweepSingleByChannel(Hit, Result.Position, Result.Position, FQuat::Identity,
                ECC_Pawn, Shape, Params);
            if (!Hit.bStartPenetrating)
            {
                return !World.OverlapBlockingTestByChannel(Result.Position, FQuat::Identity,
                    ECC_Pawn, Shape, Params);
            }
            Result.bStartedPenetrating = true;
            ++Result.BlockingHits;
            const double PlanarLength = FVector(Hit.Normal.X, Hit.Normal.Y, 0.).Size();
            if (PlanarLength < 0.01)
            {
                // 例如海底升得过高：仅靠 XY 移动不能沿竖直法线推出，不能偷偷改变游泳高度。
                return false;
            }
            Result.Position += GetPlanarNormal(Hit.Normal)
                * FMath::Min((double(Hit.PenetrationDepth) + Skin) / PlanarLength, 500.);
        }
        return !World.OverlapBlockingTestByChannel(Result.Position, FQuat::Identity, ECC_Pawn, Shape, Params);
    }
}

// [障碍碰撞] 先处理初始重叠，再逐段扫描和滑动；每次滑动也重新检查，避免穿过墙角。
FBoids2DCollisionResult FishBoids2DCollision::ResolveMove(UWorld& World, const FVector& Start,
    const FVector& DesiredEnd, const FVector2D& DesiredVelocity,
    const FBoids2DCollisionSettings& Settings, const FCollisionQueryParams& QueryParams)
{
    FBoids2DCollisionResult Result;
    Result.Position = Start;
    Result.Velocity = DesiredVelocity;
    if (Start.ContainsNaN() || DesiredEnd.ContainsNaN() || DesiredVelocity.ContainsNaN())
    {
        Result.Velocity = FVector2D::ZeroVector;
        return Result;
    }
    if (!Settings.bEnabled)
    {
        Result.Position = FVector(DesiredEnd.X, DesiredEnd.Y, Start.Z);
        return Result;
    }

    const FCollisionShape Shape = FCollisionShape::MakeSphere(FMath::Clamp(Settings.Radius, 1.f, 500.f));
    const double Skin = FMath::Clamp(double(Settings.SkinWidth), 0.1, 10.);
    FCollisionQueryParams Params(QueryParams);
    Params.bFindInitialOverlaps = true;
    if (!RecoverInitialOverlap(World, Shape, Params, Skin, Result))
    {
        Result.Position = Start;
        Result.Velocity = FVector2D::ZeroVector;
        Result.bUnresolvedPenetration = true;
        return Result;
    }

    // 使用原本想移动的位移；脱离初始重叠后不再强行游回障碍里的旧目标点。
    FVector Remaining(DesiredEnd.X - Start.X, DesiredEnd.Y - Start.Y, 0.);
    FVector Velocity(DesiredVelocity.X, DesiredVelocity.Y, 0.);
    FVector LastSafePosition = Result.Position;
    const int32 Iterations = FMath::Clamp(Settings.MaxSlideIterations, 1, 8);
    for (int32 Iteration = 0; Iteration < Iterations && !Remaining.IsNearlyZero(0.0001); ++Iteration)
    {
        FHitResult Hit;
        const FVector End = Result.Position + Remaining;
        if (!World.SweepSingleByChannel(Hit, Result.Position, End, FQuat::Identity, ECC_Pawn, Shape, Params))
        {
            Result.Position = End;
            break;
        }
        ++Result.BlockingHits;
        if (Hit.bStartPenetrating)
        {
            // 数值误差或复杂墙角：宁可停在上一处安全位置，也不直接穿过去。
            Result.Position = LastSafePosition;
            Velocity = FVector::ZeroVector;
            break;
        }

        const double Distance = Remaining.Size();
        const double SafeFraction = FMath::Clamp(double(Hit.Time) - Skin / Distance, 0., 1.);
        Result.Position += Remaining * SafeFraction;
        if (World.OverlapBlockingTestByChannel(Result.Position, FQuat::Identity, ECC_Pawn, Shape, Params))
        {
            Result.Position = LastSafePosition;
            Velocity = FVector::ZeroVector;
            break;
        }
        LastSafePosition = Result.Position;
        const FVector Normal = GetPlanarNormal(Hit.Normal);
        if (Normal.IsNearlyZero())
        {
            Velocity = FVector::ZeroVector;
            break;
        }
        // 碰撞约束在最低巡航速度之后执行：被堵住的鱼允许停下，不再被强行推进墙内。
        Remaining = ClipIntoWall(Remaining * (1. - SafeFraction), Normal);
        Velocity = ClipIntoWall(Velocity, Normal);
    }

    // 最终保险：只接受没有阻挡重叠的位置，并保持输入的游泳高度。
    Result.Position.Z = Start.Z;
    if (World.OverlapBlockingTestByChannel(Result.Position, FQuat::Identity, ECC_Pawn, Shape, Params))
    {
        Result.Position = LastSafePosition;
        Velocity = FVector::ZeroVector;
    }
    Result.Velocity = FVector2D(Velocity.X, Velocity.Y);
    return Result;
}
