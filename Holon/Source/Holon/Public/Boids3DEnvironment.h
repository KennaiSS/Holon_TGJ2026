#pragma once
#include "CoreMinimal.h"
#include "Boids3DEnvironment.generated.h"

class UWorld;
struct FCollisionQueryParams;

USTRUCT(BlueprintType)
struct HOLON_API FBoids3DEnvironmentSettings
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Collision", meta=(ClampMin="1"))
    float Radius = 34.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Collision", meta=(ClampMin="0.1"))
    float SkinWidth = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Collision", meta=(ClampMin="1", ClampMax="8"))
    int32 MaxSlides = 4;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Avoidance")
    bool bAvoidance = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Avoidance", meta=(ClampMin="50"))
    float LookAhead = 340.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Avoidance", meta=(ClampMin="8", ClampMax="128"))
    int32 DirectionCount = 32;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Avoidance", meta=(ClampMin="0.016", ClampMax="1"))
    float ProbeInterval = 0.1f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Water")
    FVector WaterMin = FVector(-19000., -19000., 0.);
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Water")
    FVector WaterMax = FVector(19000., 19000., 1600.);
};

struct FBoids3DProbe
{
    bool bThreat = false;
    bool bHasClearDirection = true;
    FVector Direction = FVector::ForwardVector;
    double Clearance = 0.;
    int32 Queries = 0;
};

struct FBoids3DMove
{
    FVector Position = FVector::ZeroVector;
    FVector Velocity = FVector::ZeroVector;
    int32 BlockingHits = 0;
    bool bUnresolved = false;
};

namespace FishBoids3DEnvironment
{
    // 将水域边界向内缩一个鱼身半径，避免仅鱼中心在水域里而身体越界。
    HOLON_API FBox CenterBounds(const FBoids3DEnvironmentSettings& Settings);
    // 提前靠近边界时给出柔和的回转加速度；最终是否能移动仍由碰撞约束决定。
    HOLON_API FVector BoundaryForce(const FVector& Position, const FVector& Velocity,
        const FBoids3DEnvironmentSettings& Settings);
    // [避障] 前方受阻后按小转弯优先检查球面方向；全受阻时返回通行距离最远的方向。
    HOLON_API FBoids3DProbe Probe(UWorld& World, const FVector& Position, const FVector& Forward,
        const TArray<FVector>& Directions, const FVector& PreviousAvoidance,
        const FBoids3DEnvironmentSettings& Settings, const FCollisionQueryParams& Params);
    // [碰撞约束] 三维球扫、初始重叠恢复和多次滑动，水域边界也参与本次位移检查。
    HOLON_API FBoids3DMove Move(UWorld& World, const FVector& Start, const FVector& End,
        const FVector& Velocity, const FBoids3DEnvironmentSettings& Settings, const FCollisionQueryParams& Params);
}
