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


// 鱼仍属于鱼群时的两种状态。
// 正式掉队后会交给独立小鱼蓝图管理。
UENUM(BlueprintType)
enum class EFishFollowState : uint8
{
    Following,
    Straying
};

struct FBoid3DState
{
    int32 Id = 0;
    FVector Position = FVector::ZeroVector;
    FVector Velocity = FVector(200., 0., 0.);
    FVector Forward = FVector::ForwardVector;
    // 跟随状态及迷离计时。
    EFishFollowState FollowState = EFishFollowState::Following;
    double StrayTime = 0.;

    // 进入迷离时记录方向和速度，之后逐渐减速。
    FVector StrayDirection = FVector::ForwardVector;
    double StrayStartSpeed = 0.;
    double StraySpeed = 0.;

    // 连续超出跟随范围的时间，回到范围内便清零。
    double OutOfRangeTime = 0.;
    double EnemyDisruptionTime = 0.;
    double EnemyDisruptionDuration = 0.;
    FVector EnemyVelocity = FVector::ZeroVector;
    FVector SwimForward = FVector::ForwardVector;
    bool bEnemyRejoining = false;
};

// 队形目标：是否可用、应该去哪里、目标正在怎样移动。
struct FBoids3DFormationTarget
{
    bool bValid = false;
    FVector Position = FVector::ZeroVector;
    FVector Velocity = FVector::ZeroVector;
};

namespace FishBoids3D
{
    // [核心 BOIDS 辅助] 限制向量总长度，不分别限制三个分量。
    HOLON_API FVector Limit(const FVector& Value, double Maximum);
    // [避障方向] 预生成近似均匀的球面方向，按局部 +X 前向到后向排列。
    HOLON_API TArray<FVector> FibonacciDirections(int32 Count);
    // [核心 BOIDS] 合并邻居规则与队形目标，读取同一份旧状态。
    HOLON_API FVector ComputeAcceleration(
        int32 Index,
        const TArray<FBoid3DState>& Snapshot,
        const FVector& LeaderPosition,
        const FVector& LeaderVelocity,
        const FBoids3DSettings& Settings,
        double Time,
        const FBoids3DFormationTarget& Target);
    // [核心 BOIDS] 限制加速度和实际转向速度后更新状态；避障时允许低于最低巡航速度。
    HOLON_API void Integrate(FBoid3DState& State, const FVector& Acceleration,
        const FBoids3DSettings& Settings, double Step, bool bAllowStop = false);
    // [显示朝向] 尽量保持背部朝上，在接近竖直时使用上一帧的上方向避免翻面。
    HOLON_API FQuat FacingRotation(const FVector& Forward, const FQuat& Previous);

    // 根据当前朝向与目标方向，降低急转弯时的期望速度。
    HOLON_API double TurnSpeedScale(
        const FVector& Forward,
        const FVector& DesiredDirection);
}
