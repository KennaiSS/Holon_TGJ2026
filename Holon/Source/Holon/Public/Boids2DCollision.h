#pragma once

#include "CoreMinimal.h"
#include "Boids2DCollision.generated.h"

class UWorld;
struct FCollisionQueryParams;

// [障碍碰撞参数] 使用查询球保护跟随鱼，不依赖实例网格自身的物理碰撞。
USTRUCT(BlueprintType)
struct HOLON_API FBoids2DCollisionSettings
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Collision")
    bool bEnabled = true;
    // 默认圆锥长约 62 cm；半径 34 cm 的球能包住它，但不是精确的鱼形碰撞体。
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Collision", meta=(ClampMin="1", ClampMax="500", Units="cm"))
    float Radius = 34.f;
    // 与表面留一点距离，减少浮点误差造成的反复嵌入。
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Collision", meta=(ClampMin="0.1", ClampMax="10", Units="cm"))
    float SkinWidth = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Collision", meta=(ClampMin="1", ClampMax="8"))
    int32 MaxSlideIterations = 3;
};

// 一次移动的结果；位置和速度用于正常运动，其余字段供 DEBUG 统计和显示使用。
struct FBoids2DCollisionResult
{
    FVector Position = FVector::ZeroVector;
    FVector2D Velocity = FVector2D::ZeroVector;
    int32 BlockingHits = 0;
    bool bStartedPenetrating = false;
    bool bUnresolvedPenetration = false;
};

namespace FishBoids2DCollision
{
    // [障碍碰撞] 球形扫描整段位移，遇墙后停止或沿表面滑动，并保持原有 Z 高度。
    // 检测响应 Pawn 通道的阻挡物；忽略哪些 Actor 由调用者的 QueryParams 指定。
    HOLON_API FBoids2DCollisionResult ResolveMove(UWorld& World, const FVector& Start,
        const FVector& DesiredEnd, const FVector2D& DesiredVelocity,
        const FBoids2DCollisionSettings& Settings, const FCollisionQueryParams& QueryParams);
}
