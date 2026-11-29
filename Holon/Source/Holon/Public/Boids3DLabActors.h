
#pragma once
#include "CoreMinimal.h"
#include "Boids3DMath.h"
#include "Boids3DEnvironment.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/HUD.h"
#include "Boids3DLabActors.generated.h"

class UFishNavigationHUDRenderer;

class USphereComponent;
class UStaticMeshComponent;
class UInstancedStaticMeshComponent;
class USpringArmComponent;
class UCameraComponent;
class UMaterialInterface;
class UFishThreatEffectsComponent;

// 三种正式队形，默认使用沿轨迹跟随的一字队形。
UENUM(BlueprintType)
enum class EFishFormation : uint8
{
    Line        UMETA(DisplayName = "Line (Default)"),
    Streamlined UMETA(DisplayName = "Streamlined"),
    Defense     UMETA(DisplayName = "Defense")
};

// 一个路线点：记录位置，以及走到这里时的累计路程。
struct FLeaderTrailPoint
{
    FVector Position = FVector::ZeroVector;
    double Distance = 0.;
};

struct FSchoolSuctionSource
{
    FVector Origin = FVector::ZeroVector;
    float Radius = 1.f;
    float Acceleration = 0.f;
    double ExpiresAt = 0.;
};

struct FSchoolEnemyTestSnapshot
{
    TArray<FBoid3DState> States;
    TArray<FLeaderTrailPoint> Trail;
    double TrailDistance = 0.;
    int32 NextId = 0;
    EFishFormation Formation = EFishFormation::Line;
};

UCLASS()
class HOLON_API ABoids3DLeaderPawn : public APawn
{
    GENERATED_BODY()
public:
    ABoids3DLeaderPawn();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual FVector GetVelocity() const override { return ActualVelocity; }
    void SetSteeringInput(const FVector& Direction, double ClimbInput);
    double GetPitchInput() const { return PitchInput; }
    // 设置队形的运行时倍率；不修改编辑器中的基础 CruiseSpeed。
    void SetFormationMotion(float SpeedMultiplier, float AccelerationMultiplier);
    // 返回当前实际巡航指令速度，包含平滑后的队形加速。
    UFUNCTION(BlueprintPure, Category = "Fish|Formation")
    float GetEffectiveCruiseSpeed() const { return EffectiveCruiseSpeed; }
    // 敌人调用统一死亡入口；重复命中不会重复触发剧情或复活。
    UFUNCTION(BlueprintCallable, Category = "Fish|Life")
    bool KillByEnemy(AActor* Killer);
    // 读取首领是否已死亡；死亡时保留 Pawn 和相机引用。
    UFUNCTION(BlueprintPure, Category = "Fish|Life")
    bool IsDead() const { return bIsDead; }
    // 留给蓝图补充死亡表现，关卡切换和检查点复活由 Level Flow 处理。
    UFUNCTION(BlueprintImplementableEvent, Category = "Fish|Life")
    void OnLeaderDied(AActor* Killer);
    void ResetLeader();
    void SetLevelStart(const FTransform& Start);
    void SetEnemyAcceleration(AActor* Source, const FVector& Acceleration);
    void ClearEnemyAcceleration(AActor* Source);
    void ClearEnemyEffects();
    double GetTravelledDistance() const { return TravelledDistance; }
    // [DEBUG] 返回累计转角，验证鼠标确实改变了航向。
    double GetAccumulatedTurn() const { return AccumulatedTurn; }

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Fish")
    TObjectPtr<USphereComponent> Body;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Fish")
    TObjectPtr<UStaticMeshComponent> VisualMesh;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Fish|Threat Effects")
    TObjectPtr<UFishThreatEffectsComponent> ThreatEffects;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Camera")
    TObjectPtr<USpringArmComponent> OrthoBoom;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Camera")
    TObjectPtr<UCameraComponent> OrthoCamera;
    UPROPERTY(Transient, VisibleInstanceOnly, BlueprintReadOnly, Category = "Fish|Life")
    bool bIsDead = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Swimming", meta = (ClampMin = "1"))
    float CruiseSpeed = 210.f;
    // 巡航速度每秒允许改变多少，队形可提高这个加速度。
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Swimming", meta = (ClampMin = "1"))
    float CruiseAcceleration = 300.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Swimming", meta = (ClampMin = "1"))
    float TurnRate = 135.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Swimming", meta = (ClampMin = "0", ClampMax = "85", Units = "deg"))
    float MaxPitch = 60.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Swimming", meta = (ClampMin = "0", Units = "deg/s"))
    float PitchTurnRate = 90.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Water")
    FBoids3DEnvironmentSettings Environment;
private:
    friend class AFishEnemyTestArea;
    FVector InitialLocation = FVector::ZeroVector;
    // 保存关卡中摆放的水平朝向，开局和重置时保持一致。
    double InitialYaw = 0.;
    FVector ActualVelocity = FVector::ZeroVector;
    TMap<TWeakObjectPtr<AActor>, TPair<FVector, double>> EnemyAccelerations;
    FVector EnemyVelocity = FVector::ZeroVector;
    float EffectiveCruiseSpeed = 0.f;
    float RequestedFormationSpeedMultiplier = 1.f;
    float RequestedFormationAccelerationMultiplier = 1.f;
    FVector DesiredDirection = FVector::ForwardVector;
    double PitchInput = 0.;
    bool bInitialized = false;
    bool bCollisionEnabledBeforeDeath = true;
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
    UFUNCTION(BlueprintCallable, CallInEditor, Category = "Boids3D")
    void ResetSchool();
    // 在指定位置加入一条跟随鱼，不重置已有成员。
    UFUNCTION(BlueprintCallable, Category = "Fish|Recruitment")
    bool AddFishToSchool(
        FVector WorldPosition,
        FVector WorldDirection,
        int32& NewFishId);

    // 返回当前实际跟随鱼数量，不包含首领。
    UFUNCTION(BlueprintPure, Category = "Fish|Recruitment")
    int32 GetFollowerCount() const;

    UFUNCTION(BlueprintPure, Category = "Fish|Enemies")
    TArray<int32> FindFishInSphere(FVector Center, float Radius) const;
    UFUNCTION(BlueprintPure, Category = "Fish|Enemies")
    TArray<int32> FindFishAlongSegment(FVector Start, FVector End, float Radius, float FishDeltaTime = 0.f) const;
    UFUNCTION(BlueprintCallable, Category = "Fish|Enemies")
    int32 ConsumeFish(const TArray<int32>& FishIds, int32 Limit);
    UFUNCTION(BlueprintCallable, Category = "Fish|Enemies")
    void ScatterFish(FVector Center, float Radius, FVector Direction, float Strength, float RecoveryTime);
    TArray<int32> ScatterFishAlongSegment(FVector Start, FVector End, const TArray<int32>& FishIds,
        FVector Direction, float Strength, float RecoveryTime);
    float GetFishCollisionRadius() const { return FMath::Clamp(Environment.Radius, 1.f, 500.f); }
    UFUNCTION(BlueprintPure, Category = "Fish|Enemies")
    float GetSchoolSpeed() const;
    UFUNCTION(BlueprintPure, Category = "Fish|Enemies")
    int32 GetDisruptedFishCount() const;
    void SetSuctionSource(AActor* Source, FVector Origin, float Radius, float Acceleration);
    void ClearSuctionSource(AActor* Source);
    void ClearEnemyEffects();
    FSchoolEnemyTestSnapshot CaptureEnemyTestSnapshot() const;
    void RestoreEnemyTestSnapshot(const FSchoolEnemyTestSnapshot& Snapshot);
    UFUNCTION(BlueprintCallable, Category = "Enemy Test")
    void SetEnemyTestFollowers(int32 Count, FVector Center);
    static FVector CalculateSuction(FVector Position, FVector Origin, float Radius, float Acceleration);

    // 切换队形，不重生鱼、不清路线、不重置迷离计时。
    UFUNCTION(BlueprintCallable, Category = "Fish|Formation")
    void SetFormation(EFishFormation NewFormation);
    // 只有正常跟随的成员提供流线体速度奖励。
    UFUNCTION(BlueprintPure, Category = "Fish|Formation")
    int32 GetActiveFollowerCount() const;
    // 敌人结算捕食时需要主动读取这个倍率；排列本身不会自动减伤。
    UFUNCTION(BlueprintPure, Category = "Fish|Formation")
    float GetPredationLossMultiplier() const;
    // 敌人施加冲击或击散时需要主动读取这个倍率。
    UFUNCTION(BlueprintPure, Category = "Fish|Formation")
    float GetScatterMultiplier() const;
    // 返回含队形奖励及追赶余量的运动设置，保留原始 Settings。
    UFUNCTION(BlueprintPure, Category = "Fish|Formation")
    FBoids3DSettings GetRuntimeSettings() const;
    // [DEBUG] 当前紧凑队形的理想局部槽位，不是实际鱼位置。
    const TArray<FVector>& GetFormationLocalSlots() const { return CompactLocalSlots; }

    // 当前使用的队形，由后续的切换函数统一修改。
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Fish|Formation")
    EFishFormation CurrentFormation = EFishFormation::Line;//default 队形是一条线

    // 相邻目标位置的间距，单位为厘米。
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fish|Formation",
        meta = (ClampMin = "1", Units = "cm"))
    float FormationSpacing = 120.f;

    // 首领到第一条跟随鱼的目标距离，避免进入首领的分离范围。
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fish|Formation",
        meta = (ClampMin = "1", Units = "cm"))
    float FormationLeaderGap = 180.f;
    // 紧凑队形参考朝向的最大转速，避免所有目标跟着首领瞬间甩转。
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fish|Formation", meta = (ClampMin = "1"))
    float FormationFrameTurnRate = 45.f;
    // 局部槽位变形速度，单位 cm/s；实际鱼仍受原有运动与碰撞约束。
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fish|Formation", meta = (ClampMin = "1"))
    float FormationMorphSpeed = 180.f;
    // 世界目标点速度不超过跟随鱼速度上限的这个比例。
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fish|Formation", meta = (ClampMin = "0.5", ClampMax = "0.95"))
    float FormationTargetSpeedRatio = 0.9f;
    // 跟随鱼相对首领当前速度的最低追赶倍率。
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fish|Formation", meta = (ClampMin = "1.15"))
    float FollowerCatchupRatio = 1.3f;
    // 转弯安全下限；避免旧地图里的低加速度令高速鱼大弧过冲。
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fish|Formation", meta = (ClampMin = "1"))
    float FormationMinAcceleration = 1800.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fish|Formation", meta = (ClampMin = "1"))
    float FormationMinTurnRate = 240.f;

    // 流线体轴比 = 1 + ExtraAspect / (1 + 总成员数 / RoundnessFishScale)。
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fish|Formation|Streamlined", meta = (ClampMin = "0"))
    float StreamExtraAspect = 1.5f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fish|Formation|Streamlined", meta = (ClampMin = "1"))
    float StreamRoundnessFishScale = 8.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fish|Formation|Streamlined", meta = (ClampMin = "0"))
    float StreamSpeedBonusPerFish = 0.02f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fish|Formation|Streamlined", meta = (ClampMin = "1"))
    float StreamMaxSpeedMultiplier = 1.8f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fish|Formation|Streamlined", meta = (ClampMin = "0"))
    float StreamAccelerationBonusPerFish = 0.04f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fish|Formation|Streamlined", meta = (ClampMin = "1"))
    float StreamMaxAccelerationMultiplier = 2.5f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fish|Formation|Defense", meta = (ClampMin = "0", ClampMax = "1"))
    float DefensePredationLossMultiplier = 0.5f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fish|Formation|Defense", meta = (ClampMin = "0", ClampMax = "1"))
    float DefenseScatterMultiplier = 0.35f;

    // 超出这个距离，进入迷离状态，单位 cm。
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fish|Following",
        meta = (ClampMin = "10", Units = "cm"))
    float StrayDistance = 1000.f;

    // 连续超距多久才进入迷离，单位秒。
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fish|Following",
        meta = (ClampMin = "0"))
    float StrayEnterDelay = 0.4f;

    // 回到这个距离以内，恢复跟随；应小于 StrayDistance。
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fish|Following",
        meta = (ClampMin = "0", Units = "cm"))
    float RejoinDistance = 850.f;

    // 迷离后最终保留进入时多少比例的速度。
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fish|Following",
        meta = (ClampMin = "0", ClampMax = "1"))
    float StraySpeedMultiplier = 0.15f;
    // 每秒降低多少速度，单位 cm/s²。
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fish|Following",
        meta = (ClampMin = "1"))
    float StrayDeceleration = 600.f;
    // [DEBUG] 显示正常/迷离状态。
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
    bool bDrawFollowState = true;

    // [DEBUG] 显示首领路线，验证完成后可以在详情面板关闭。
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
    bool bDrawFormationTrail = true;

    // 记录首领实际经过的位置，供一字队形使用。
    void RecordLeaderTrail();
    // 先统一判断全体成员的跟随状态，再进行运动计算。
    void UpdateFollowStates(double Step);


    // 沿历史路线向后寻找指定距离的位置和前进方向。
// 历史路线不够长时返回 false。
    bool SampleLeaderTrail(
        double DistanceBehindLeader,
        FVector& OutPosition,
        FVector& OutDirection) const;

    // 路线按旧到新的顺序保存。
    TArray<FLeaderTrailPoint> LeaderTrail;
    double LeaderTrailDistance = 0.;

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

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Boids3D")
    TObjectPtr<UInstancedStaticMeshComponent> FishInstances;
    UPROPERTY(EditInstanceOnly, BlueprintReadWrite, Category = "Boids3D")
    TObjectPtr<ABoids3DLeaderPawn> Leader;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Boids3D",
        meta = (ClampMin = "0", ClampMax = "512"))
    int32 FishCount = 0; //默认初始鱼群为0

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Boids3D")
    int32 RandomSeed = 1337;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Boids3D")
    FBoids3DSettings Settings;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Boids3D")
    FBoids3DEnvironmentSettings Environment;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Boids3D")
    TObjectPtr<UMaterialInterface> FollowerMaterial;
    // [模型显示] 模型相对于游动方向的朝向、偏移和缩放；不参与 Boids 或碰撞计算。
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Boids3D|Visual")
    FRotator FollowerMeshRotation = FRotator(0.f, -90.f, 0.f);
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Boids3D|Visual")
    FVector FollowerMeshOffset = FVector(6., 0., 0.);
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Boids3D|Visual",
        meta = (ClampMin = "0.001"))
    FVector FollowerMeshScale = FVector(0.15, 0.15, 0.15);
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
    bool bDrawCollision = false;
    // [DEBUG] 只画前三条鱼的方向表，避免全部 48 条同时画线影响观察与性能。
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
    bool bDrawAvoidance = false;
private:
    // 更新运行时速度需求、缓转的参考朝向，以及连续移动的紧凑队形目标。
    void UpdateFormationRuntime(float DeltaSeconds);
    // 生成固定格点布局；只改变目标，不直接修改鱼的实际位置。
    void RebuildCompactSlots();
    // 保证目标间距不小于分离与碰撞所需间距。
    float GetSafeFormationSpacing() const;
    // 从基础速度计算有上限的流线体奖励，不累计相乘。
    float GetDesiredSpeedMultiplier() const;
    float GetDesiredAccelerationMultiplier() const;
    TArray<FVector> CompactLocalSlots;
    TArray<FVector> CurrentLocalSlots;
    TArray<FVector> CompactWorldGoals;
    TArray<FVector> CompactGoalVelocities;
    FQuat FormationFrame = FQuat::Identity;
    bool bCompactTargetsInitialized = false;
    // [核心 BOIDS 调用] 先为全体算力，再积分、扫描和回写，不边更新边计算邻居。
    void SimulateStep(double Step);
    // 将真正的 XYZ 状态和俯仰朝向批量写入网格。
    void UpdateInstances(float DeltaSeconds);
    // [模型显示] 新成员和每帧显示共用同一个变换，避免招募瞬间出现错误朝向或尺寸。
    FTransform MakeFollowerMeshTransform(const FVector& Position, const FQuat& Facing) const;
    // [DEBUG] 绘制检测球、选中方向、球面候选方向和水域盒。
    void DrawDebug() const;
    // [DEBUG] 运行时截图与回归检查，只在专用命令行开关下执行。
    void UpdateSmokeTest();
    TArray<FBoid3DState> States;
    TMap<TWeakObjectPtr<AActor>, FSchoolSuctionSource> SuctionSources;
    void RebuildFollowerStorage();
    void ResolveEnemyContacts();
    int32 NextFishId = 0;//新成员新编号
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
    FRotator SmokePreviousRotation = FRotator::ZeroRotator;
    FRotator SmokeCameraRotation = FRotator::ZeroRotator;
    bool bHaveSmokeCameraRotation = false;
    bool bSmokeLeaderValid = true;
    bool bSmokeClimbed = false;
    bool bSmokeDived = false;
    bool bSmokeLevelled = false;
};

UCLASS()
class HOLON_API ABoids3DPlayerController : public APlayerController
{
    GENERATED_BODY()
public:
    // 与 TEST1 相同，显示鼠标并允许游戏与 UI 共用输入。
    virtual void BeginPlay() override;
    virtual void PlayerTick(float DeltaSeconds) override;
    // 仅绑定 R、C、V 和四种规则的调试开关，不绑定 WASD、Ctrl 或 Space。
    virtual void SetupInputComponent() override;
    bool SteerFromScreenPosition(const FVector2D& ScreenPosition, ABoids3DLeaderPawn* Leader);
    static double ComputePitchInput(const FVector2D& ScreenPosition, const FVector2D& LeaderScreenPosition,
        const FVector2D& ViewportSize, double DeadZonePixels, double RangeFraction, double Sensitivity);
    int32 GetSuccessfulSteeringCount() const { return SuccessfulSteeringCount; }
    UPROPERTY(EditAnywhere, Category = "Cursor", meta = (ClampMin = "0"))
    float CursorDeadZone = 24.f;
    UPROPERTY(EditAnywhere, Category = "Cursor", meta = (ClampMin = "0", Units = "cm"))
    float HeadingDeadZone = 45.f;
    UPROPERTY(EditAnywhere, Category = "Cursor", meta = (ClampMin = "0.01", ClampMax = "1"))
    float SteeringRangeFraction = 0.35f;
    UPROPERTY(EditAnywhere, Category = "Cursor", meta = (ClampMin = "0.01"))
    float SteeringSensitivity = 1.f;
private:
    // 正式队形按键；1/2/3 不再开关 Boids 规则。
    void SelectLineFormation();
    void SelectStreamlinedFormation();
    void SelectDefenseFormation();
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
    int32 SuccessfulSteeringCount = 0;
    bool bGameViewportFocused = false;
};

UCLASS()
class HOLON_API ABoids3DHUD : public AHUD
{
    GENERATED_BODY()
public:
    // Break the exploration trail while cinematic HUD visibility is disabled.
    virtual void PostRender() override;
    virtual void DrawHUD() override;
    // Navigation display is owned by this HUD and follows the existing cinematic visibility.
    UPROPERTY(Transient)
    TObjectPtr<UFishNavigationHUDRenderer> NavigationRenderer;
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
