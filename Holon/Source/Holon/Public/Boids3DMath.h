#pragma once
#include "CoreMinimal.h"
#include "Boids3DMath.generated.h"

// [核心 BOIDS 3D] 所有距离、速度和转向都计算 XYZ，不是给二维结果添加显示偏移。
USTRUCT(BlueprintType)
struct HOLON_API FBoids3DSettings
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Neighbors", meta=(ClampMin="1"))
    float NeighborRadius = 320.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Neighbors", meta=(ClampMin="1"))
    float SeparationRadius = 90.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Motion", meta=(ClampMin="0"))
    float MinSpeed = 100.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Motion", meta=(ClampMin="1"))
    float MaxSpeed = 360.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Motion", meta=(ClampMin="1"))
    float MaxAcceleration = 420.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Motion", meta=(ClampMin="1"))
    float MaxTurnRate = 150.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Weights")
    float SeparationWeight = 1.8f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Weights")
    float AlignmentWeight = 0.7f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Weights")
    float CohesionWeight = 0.35f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Weights")
    float LeaderWeight = 1.2f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Volume", meta=(ClampMin="1"))
    float DepthSpread = 180.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Rules")
    bool bSeparation = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Rules")
    bool bAlignment = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Rules")
    bool bCohesion = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Rules")
    bool bLeaderAttraction = true;
};

struct FBoid3DState
{
    int32 Id = 0;
    FVector Position = FVector::ZeroVector;
    FVector Velocity = FVector(200., 0., 0.);
    FVector Forward = FVector::ForwardVector;
};

namespace FishBoids3D
{
    // [核心 BOIDS 辅助] 限制向量总长度，不分别限制三个分量。
    HOLON_API FVector Limit(const FVector& Value, double Maximum);
    // [避障方向] 预生成近似均匀的球面方向，按局部 +X 前向到后向排列。
    HOLON_API TArray<FVector> FibonacciDirections(int32 Count);
    // [核心 BOIDS] 只读旧快照，计算三规则和有厚度的首领跟随力。
    HOLON_API FVector ComputeAcceleration(int32 Index, const TArray<FBoid3DState>& Snapshot,
        const FVector& LeaderPosition, const FVector& LeaderVelocity, const FBoids3DSettings& Settings, double Time);
    // [核心 BOIDS] 限制加速度和实际转向速度后更新状态；避障时允许低于最低巡航速度。
    HOLON_API void Integrate(FBoid3DState& State, const FVector& Acceleration,
        const FBoids3DSettings& Settings, double Step, bool bAllowStop = false);
    // [显示朝向] 尽量保持背部朝上，在接近竖直时使用上一帧的上方向避免翻面。
    HOLON_API FQuat FacingRotation(const FVector& Forward, const FQuat& Previous);
}
