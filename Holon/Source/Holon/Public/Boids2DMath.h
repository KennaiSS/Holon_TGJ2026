#pragma once

#include "CoreMinimal.h"
#include "Boids2DMath.generated.h"

// [核心 BOIDS 参数] 邻居范围、速度上限与规则权重；可在 UE Details 面板调整。
USTRUCT(BlueprintType)
struct HOLON_API FBoids2DSettings
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Neighborhood", meta=(ClampMin="1"))
    float NeighborRadius = 300.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Neighborhood", meta=(ClampMin="1"))
    float SeparationRadius = 75.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Motion", meta=(ClampMin="0"))
    float MinSpeed = 110.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Motion", meta=(ClampMin="1"))
    float MaxSpeed = 360.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Motion", meta=(ClampMin="1"))
    float MaxAcceleration = 320.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Weights", meta=(ClampMin="0"))
    float SeparationWeight = 1.8f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Weights", meta=(ClampMin="0"))
    float AlignmentWeight = 0.8f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Weights", meta=(ClampMin="0"))
    float CohesionWeight = 0.45f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Weights", meta=(ClampMin="0"))
    float LeaderAttractionWeight = 1.2f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Rules")
    bool bSeparation = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Rules")
    bool bAlignment = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Rules")
    bool bCohesion = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Rules")
    bool bLeaderAttraction = true;
};

// [核心 BOIDS 状态] 每条鱼只保存二维位置和速度；画面中的高度由 Actor 层补上。
struct FBoid2DState
{
    FVector2D Position = FVector2D::ZeroVector;
    FVector2D Velocity = FVector2D(200., 0.);
};

namespace FishBoids2D
{
    // [鼠标控制] 将一条世界空间射线投影到指定高度的水平面，不是鱼群算法。
    HOLON_API bool ProjectRayToPlane(const FVector& Origin, const FVector& Direction,
        double PlaneHeight, FVector& OutPoint);
    // [核心 BOIDS] 读取全体旧状态，计算指定鱼的四项合成转向加速度。
    HOLON_API FVector2D ComputeAcceleration(int32 Index, const TArray<FBoid2DState>& Snapshot,
        const FVector2D& LeaderPosition, const FVector2D& LeaderVelocity, const FBoids2DSettings& Settings);
    // [核心 BOIDS] 先统一算力，再更新所有鱼的位置与速度，完成一个时间步。
    HOLON_API void Advance(TArray<FBoid2DState>& States, const FVector2D& LeaderPosition,
        const FVector2D& LeaderVelocity, const FBoids2DSettings& Settings, double StepSeconds);
}
