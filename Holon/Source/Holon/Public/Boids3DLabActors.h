#pragma once
#include "CoreMinimal.h"
#include "Boids3DMath.h"
#include "Boids3DEnvironment.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/HUD.h"
#include "Boids3DLabActors.generated.h"

class USphereComponent;
class UStaticMeshComponent;
class UInstancedStaticMeshComponent;
class USpringArmComponent;
class UCameraComponent;
class UMaterialInterface;

// TEST2 首领：复用 TEST1 的鼠标投影和平面转向方式，跟随鱼仍由独立的三维管理器模拟。
UCLASS()
class HOLON_API ABoids3DLeaderPawn : public APawn
{
    GENERATED_BODY()
public:
    // 创建碰撞球、圆锥和唯一的正交跟随相机。
    ABoids3DLeaderPawn();
    // 以关卡出生点的 Z 作为固定游泳高度，初始化鼠标控制与正交镜头。
    virtual void BeginPlay() override;
    // 平缓转向鼠标指定的水平方向，持续游动，碰撞后也不能改变高度。
    virtual void Tick(float DeltaSeconds) override;
    // 返回实际水平速度，供三维鱼群追随；首领的 Z 速度始终为零。
    virtual FVector GetVelocity() const override { return ActualVelocity; }
    // 与 TEST1 相同：只接收方向意图、忽略 Z，不会立即转身或移动。
    void SetDesiredDirection(const FVector& Direction);
    // 重置到最初出生的水平面，保持正交镜头。
    void ResetLeader();
    // 返回鼠标应投影到的固定游泳高度，不限制跟随鱼的高度。
    double GetSwimHeight() const { return InitialLocation.Z; }
    // [DEBUG] 返回实际游过的水平距离，防止只转向不前进也通过测试。
    double GetTravelledDistance() const { return TravelledDistance; }
    // [DEBUG] 返回累计转角，验证鼠标确实改变了航向。
    double GetAccumulatedTurn() const { return AccumulatedTurn; }

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Fish")
    TObjectPtr<USphereComponent> Body;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Fish")
    TObjectPtr<UStaticMeshComponent> VisualMesh;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Camera")
    TObjectPtr<USpringArmComponent> OrthoBoom;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Camera")
    TObjectPtr<UCameraComponent> OrthoCamera;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Swimming", meta=(ClampMin="1"))
    float CruiseSpeed = 210.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Swimming", meta=(ClampMin="1"))
    float TurnRate = 135.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Water")
    FBoids3DEnvironmentSettings Environment;
private:
    FVector InitialLocation = FVector::ZeroVector;
    FVector ActualVelocity = FVector::ZeroVector;
    FVector DesiredDirection = FVector::ForwardVector;
    bool bInitialized = false;
    // [DEBUG] 路程和转角只用于验证，不决定正常移动行为。
    double TravelledDistance = 0.;
    double AccumulatedTurn = 0.;
};

// TEST2 三维管理器：算法状态、环境探路、碰撞约束和实例化显示相互分开。
UCLASS()
class HOLON_API ABoids3DSchoolActor : public AActor
{
    GENERATED_BODY()
public:
    // 创建没有自身物理碰撞的实例化圆锥组件，默认开启投影。
    ABoids3DSchoolActor();
    // [编辑器预览] 在关卡里显示三维初始鱼群。
    virtual void OnConstruction(const FTransform& Transform) override;
    // 寻找首领，安排先首领后鱼群的更新顺序。
    virtual void BeginPlay() override;
    // 使用固定时间步模拟，再更新显示和可选调试信息。
    virtual void Tick(float DeltaSeconds) override;
    // 在首领后方生成有高度差的鱼群，也用于 R 键重置。
    UFUNCTION(BlueprintCallable, CallInEditor, Category="Boids3D")
    void ResetSchool();
    // [DEBUG] 返回只读状态，供测试核对真实三维位置，而非仅观察画面。
    const TArray<FBoid3DState>& GetStates() const { return States; }
    // [DEBUG] 返回当前鱼群的高度跨度。
    float GetDepthSpan() const;
    // [DEBUG] 返回鱼群离首领的三维平均距离。
    float GetMeanLeaderDistance() const;
    // [DEBUG] 返回累计探路查询次数。
    int64 GetProbeQueries() const { return ProbeQueries; }
    // [DEBUG] 返回最近一步的碰撞鱼数。
    int32 GetBlockedCount() const { return BlockedCount; }

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Boids3D")
    TObjectPtr<UInstancedStaticMeshComponent> FishInstances;
    UPROPERTY(EditInstanceOnly, BlueprintReadWrite, Category="Boids3D")
    TObjectPtr<ABoids3DLeaderPawn> Leader;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Boids3D", meta=(ClampMin="1", ClampMax="512"))
    int32 FishCount = 48;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Boids3D")
    int32 RandomSeed = 1337;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Boids3D")
    FBoids3DSettings Settings;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Boids3D")
    FBoids3DEnvironmentSettings Environment;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Boids3D")
    TObjectPtr<UMaterialInterface> FollowerMaterial;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Debug")
    bool bDrawCollision = false;
    // [DEBUG] 只画前三条鱼的方向表，避免全部 48 条同时画线影响观察与性能。
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Debug")
    bool bDrawAvoidance = false;
private:
    // [核心 BOIDS 调用] 先为全体算力，再积分、扫描和回写，不边更新边计算邻居。
    void SimulateStep(double Step);
    // 将真正的 XYZ 状态和俯仰朝向批量写入网格。
    void UpdateInstances(float DeltaSeconds);
    // [DEBUG] 绘制检测球、选中方向、球面候选方向和水域盒。
    void DrawDebug() const;
    // [DEBUG] 运行时截图与回归检查，只在专用命令行开关下执行。
    void UpdateSmokeTest();
    TArray<FBoid3DState> States;
    TArray<FVector> Directions;
    TArray<FBoids3DProbe> Probes;
    TArray<double> NextProbeTime;
    TArray<double> AvoidanceSince;
    TArray<uint8> CollisionFlags;
    TArray<FQuat> VisualRotations;
    double Accumulator = 0.;
    double SimulatedSeconds = 0.;
    int64 ProbeQueries = 0;
    int32 BlockedCount = 0;
    // [DEBUG] 以下只用于自动测试，不决定普通游玩的行为。
    bool bSmoke = false;
    bool bScreenshot = false;
    bool bOrthoShot = false;
    bool bSteeringShot = false;
    bool bFinishedSmoke = false;
    double LeaderMinZ = BIG_NUMBER;
    double LeaderMaxZ = -BIG_NUMBER;
    FVector SmokeLeaderStart = FVector::ZeroVector;
};

UCLASS()
class HOLON_API ABoids3DPlayerController : public APlayerController
{
    GENERATED_BODY()
public:
    // 与 TEST1 相同，显示鼠标并允许游戏与 UI 共用输入。
    virtual void BeginPlay() override;
    // 将鼠标投影到首领的固定水平面；专用测试也走相同的投影入口。
    virtual void PlayerTick(float DeltaSeconds) override;
    // 仅绑定 R、C、V 和四种规则的调试开关，不绑定 WASD、Ctrl 或 Space。
    virtual void SetupInputComponent() override;
    // 屏幕坐标经世界射线投影到首领平面，死区外才更新目标方向。
    bool SteerFromScreenPosition(const FVector2D& ScreenPosition, ABoids3DLeaderPawn* Leader);
    // [DEBUG] 返回成功投影次数，供真实关卡的鼠标回归测试使用。
    int32 GetSuccessfulProjectionCount() const { return SuccessfulProjectionCount; }
    UPROPERTY(EditAnywhere, Category="Cursor", meta=(ClampMin="0"))
    float CursorDeadZone = 45.f;
private:
    // 寻找当前三维鱼群，用于重置和调试开关。
    ABoids3DSchoolActor* FindSchool() const;
    // [DEBUG] R 键重置首领与鱼群。
    void ResetExperiment();
    // [DEBUG] C 键切换碰撞球。
    void ToggleCollision();
    // [DEBUG] V 键切换探路方向和水域边界。
    void ToggleAvoidance();
    // [DEBUG] 1 键切换分离规则。
    void ToggleSeparation();
    // [DEBUG] 2 键切换对齐规则。
    void ToggleAlignment();
    // [DEBUG] 3 键切换聚合规则。
    void ToggleCohesion();
    // [DEBUG] 4 键切换首领吸引。
    void ToggleLeader();
    double SmokeTime = 0.;
    FVector CursorTarget = FVector::ZeroVector;
    int32 SuccessfulProjectionCount = 0;
};

UCLASS()
class HOLON_API ABoids3DHUD : public AHUD
{
    GENERATED_BODY()
public:
    // [DEBUG] 显示鼠标平面操控、正交相机、三维鱼群高度跨度及查询统计。
    virtual void DrawHUD() override;
};

UCLASS()
class HOLON_API ABoids3DGameMode : public AGameModeBase
{
    GENERATED_BODY()
public:
    // 仅为 TEST2 配置三维 Pawn、控制器和 HUD。
    ABoids3DGameMode();
    // 只在自动测试模式固定帧时间。
    virtual void StartPlay() override;
    // 优先复用已放在关卡里的三维首领，避免生成重叠的第二条鱼。
    virtual APawn* SpawnDefaultPawnFor_Implementation(AController* NewPlayer, AActor* StartSpot) override;
};
