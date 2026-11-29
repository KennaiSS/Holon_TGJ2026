#pragma once

#include "CoreMinimal.h"
#include "Boids3DLabActors.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "FishLevelFlow.generated.h"

class UArrowComponent;
class UBoxComponent;
class AFishLevelEnd;

// 每个关卡入口决定死亡走剧情、返回检查点，或保持不死。
UENUM(BlueprintType)
enum class EFishLeaderDeathRule : uint8
{
    Disabled,
    SpecialDeathToLevel,
    RespawnCheckpoint
};

UCLASS(Blueprintable)
class HOLON_API AFishLevelStart : public AActor
{
    GENERATED_BODY()
public:
    AFishLevelStart();
    virtual void Tick(float DeltaSeconds) override;
    UFUNCTION(BlueprintPure, Category = "Level Start")
    float GetCameraFadeAmount() const;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Level Start")
    TObjectPtr<UArrowComponent> StartDirection;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Level Start")
    FName StartID = TEXT("Main");
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Level Start")
    bool bEnabled = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Level Start|Death")
    EFishLeaderDeathRule DeathRule = EFishLeaderDeathRule::Disabled;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Level Start|Death",
        meta = (EditCondition = "DeathRule == EFishLeaderDeathRule::SpecialDeathToLevel"))
    TSoftObjectPtr<UWorld> SpecialDeathLevel;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Level Start|Death",
        meta = (EditCondition = "DeathRule == EFishLeaderDeathRule::SpecialDeathToLevel"))
    FName SpecialDeathStartID = TEXT("Main");
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Level Start|Death", meta = (ClampMin = "0"))
    float DeathFadeOutDuration = 0.8f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Level Start|Death", meta = (ClampMin = "0"))
    float DeathFadeInDuration = 0.5f;
    // 仅给新一局的入口开启；普通死亡重载不会清除剧情死亡记录。
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Level Start|Death")
    bool bResetDeathProgressOnEntry = false;
    UPROPERTY(Transient, VisibleInstanceOnly, BlueprintReadOnly, Category = "Level Start")
    bool bSpawnInitialized = false;
    UPROPERTY(Transient, VisibleInstanceOnly, BlueprintReadOnly, Category = "Level Start")
    FString LastError;
};

// 可拖放的检查点：检测区负责激活，箭头决定复活位置和朝向。
UCLASS(Blueprintable)
class HOLON_API AFishCheckpoint : public AActor
{
    GENERATED_BODY()
public:
    AFishCheckpoint();
    UFUNCTION(BlueprintCallable, Category = "Checkpoint")
    bool Activate(AActor* EnteringActor);
    UFUNCTION(BlueprintPure, Category = "Checkpoint")
    FTransform GetRespawnTransform() const;
    // 存档成功后通知蓝图播放灯光、泡泡和音效；不改变检查点保存规则。
    UFUNCTION(BlueprintImplementableEvent, Category = "Checkpoint|Feedback")
    void OnCheckpointActivated();

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Checkpoint")
    TObjectPtr<UBoxComponent> CheckpointTrigger;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Checkpoint")
    TObjectPtr<UArrowComponent> RespawnPoint;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Checkpoint")
    FName CheckpointID = NAME_None;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Checkpoint")
    bool bEnabled = true;
    UPROPERTY(Transient, VisibleInstanceOnly, BlueprintReadOnly, Category = "Checkpoint")
    FString LastError;

private:
    UFUNCTION()
    void HandleOverlap(UPrimitiveComponent* Component, AActor* OtherActor, UPrimitiveComponent* OtherComponent,
        int32 BodyIndex, bool bFromSweep, const FHitResult& Hit);
};

// 只保存跨重载需要的数据；不持有旧世界 Actor，避免复活引用失效。
struct FFishCheckpointSave
{
    FName LevelPackage = NAME_None;
    FName CheckpointID = NAME_None;
    FTransform RespawnTransform = FTransform::Identity;
    int32 FollowerCount = 0;
    EFishFormation Formation = EFishFormation::Line;
    TSet<FName> CollectedRecruitableNames;
};

struct FFishDeathTravelPlan
{
    AFishLevelStart* Driver = nullptr;
    FString LevelPackage;
    FName StartID = TEXT("Main");
    int32 FollowerCount = 0;
    EFishFormation Formation = EFishFormation::Line;
    bool bCheckpointRespawn = false;
    bool bSpecialDeath = false;
};

UCLASS(Blueprintable)
class HOLON_API AFishLevelEnd : public AActor
{
    GENERATED_BODY()
public:
    AFishLevelEnd();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;

    UFUNCTION(BlueprintCallable, Category = "Level End")
    bool RequestTransition(AActor* EnteringActor);

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Level End")
    TObjectPtr<UBoxComponent> EndTrigger;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Level End", meta = (EditCondition = "!bUseExistingEnding"))
    TSoftObjectPtr<UWorld> NextLevel;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Level End", meta = (EditCondition = "!bUseExistingEnding"))
    FName DestinationStartID = TEXT("Main");
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Level End", meta = (ClampMin = "0"))
    float FadeOutDuration = 0.8f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Level End", meta = (ClampMin = "0"))
    float FadeInDuration = 0.5f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Level End")
    bool bUseExistingEnding = false;
    UPROPERTY(EditInstanceOnly, BlueprintReadWrite, Category = "Level End", meta = (EditCondition = "bUseExistingEnding"))
    TObjectPtr<AActor> EndingFlow;
    UPROPERTY(EditInstanceOnly, BlueprintReadWrite, Category = "Level End|Compatibility")
    TObjectPtr<AActor> LegacyExit;
    UPROPERTY(Transient, VisibleInstanceOnly, BlueprintReadOnly, Category = "Level End")
    bool bTransitionStarted = false;
    UPROPERTY(Transient, VisibleInstanceOnly, BlueprintReadOnly, Category = "Level End")
    FString LastError;

private:
    UFUNCTION()
    void HandleOverlap(UPrimitiveComponent* Component, AActor* OtherActor, UPrimitiveComponent* OtherComponent,
        int32 BodyIndex, bool bFromSweep, const FHitResult& Hit);
};

UCLASS(BlueprintType)
class HOLON_API UFishLevelFlowSubsystem : public UGameInstanceSubsystem
{
    GENERATED_BODY()
public:
    UFUNCTION(BlueprintPure, Category = "Level Flow", meta = (WorldContext = "Context", DisplayName = "Get Fish Level Flow"))
    static UFishLevelFlowSubsystem* Get(const UObject* Context);
    void PrepareArrival(APlayerController* Player);
    void InitializeLevel(UWorld* World);
    bool BeginTransition(AFishLevelEnd* Exit, ABoids3DLeaderPawn* Leader);
    void UpdateDeparture(AFishLevelEnd* Exit);
    void UpdateArrival(AFishLevelStart* Start);
    // 先检查目标与出生点，再允许首领进入死亡状态。
    bool CanLeaderDie(const ABoids3DLeaderPawn* Leader) const;
    void HandleLeaderDeath(ABoids3DLeaderPawn* Leader);
    void UpdateDeath(AFishLevelStart* Start);
    UFUNCTION(BlueprintCallable, Category = "Checkpoint")
    bool ActivateCheckpoint(AFishCheckpoint* CheckpointActor, ABoids3DLeaderPawn* Leader);

    UFUNCTION(BlueprintPure, Category = "Level Flow")
    bool IsTransitioning() const { return bTransitioning; }
    UFUNCTION(BlueprintPure, Category = "Level Flow")
    int32 GetCarriedFollowerCount() const { return CarriedCount; }
    UFUNCTION(BlueprintPure, Category = "Checkpoint")
    bool HasCheckpoint() const { return bHasCheckpoint; }
    UFUNCTION(BlueprintPure, Category = "Checkpoint")
    int32 GetCheckpointFollowerCount() const { return bHasCheckpoint ? Checkpoint.FollowerCount : 0; }
    UFUNCTION(BlueprintPure, Category = "Checkpoint")
    FVector GetCheckpointLocation() const { return Checkpoint.RespawnTransform.GetLocation(); }
    UFUNCTION(BlueprintPure, Category = "Checkpoint")
    FTransform GetCheckpointTransform() const { return Checkpoint.RespawnTransform; }
    UFUNCTION(BlueprintPure, Category = "Checkpoint")
    EFishFormation GetCheckpointFormation() const { return Checkpoint.Formation; }
    UFUNCTION(BlueprintPure, Category = "Checkpoint")
    FName GetCheckpointID() const { return Checkpoint.CheckpointID; }
    // 同时检查关卡和有效 ID，供蓝图静默恢复最近检查点的柔光。
    UFUNCTION(BlueprintPure, Category = "Checkpoint")
    bool IsCurrentCheckpoint(const AFishCheckpoint* CheckpointActor) const;
    UFUNCTION(BlueprintPure, Category = "Checkpoint")
    bool HasUsedSpecialDeath() const { return bSpecialDeathUsed; }
    // A destination Blueprint may take over this one special arrival's fade/input;
    // checkpoint reloads and ordinary travel never issue another ticket.
    UFUNCTION(BlueprintCallable, Category = "Level Flow|Death", meta = (WorldContext = "Context"))
    bool ConsumeSpecialDeathArrival(const UObject* Context);
    UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category = "Level Flow|Death")
    FString LastDeathError;

private:
    bool IsDestination(const UWorld* World) const;
    void FreezeGameplay(UWorld* World);
    void LockPlayer(APlayerController* Player);
    void RestoreGameplay();
    void SetFade(UWorld* World, float Amount) const;
    bool BuildDeathTravelPlan(const ABoids3DLeaderPawn* Leader, FFishDeathTravelPlan& Plan, FString& Error) const;
    void CaptureOriginalRecruitables(UWorld* World);
    void CaptureCheckpoint(UWorld* World, const FTransform& Transform, FName ID, const ABoids3DSchoolActor& School);
    void RemoveCheckpointCollectedRecruitables(UWorld* World) const;
    void AbortArrival(UWorld* World, AFishLevelStart* Start, const FString& Error);
    TWeakObjectPtr<AFishLevelStart> CurrentStart;
    TWeakObjectPtr<AFishLevelStart> DeathDriver;
    FFishCheckpointSave Checkpoint;
    TSet<FName> OriginalRecruitableNames;
    bool bHasCheckpoint = false;
    bool bSpecialDeathUsed = false;
    bool bSpecialArrivalPresentationAvailable = false;
    bool bDeathDepartureActive = false;
    bool bPendingCheckpointRespawn = false;
    bool bPendingSpecialDeath = false;
    float DeathFadeOutDuration = 0.8f;
    bool bTransitioning = false;
    bool bPendingTravel = false;
    bool bArrivalActive = false;
    bool bDepartureBlackFrame = false;
    bool bArrivalBlackFrame = false;
    FString DestinationPackage;
    FName ArrivalStartID = TEXT("Main");
    int32 CarriedCount = 0;
    EFishFormation CarriedFormation = EFishFormation::Line;
    float ArrivalFadeDuration = 0.5f;
    double FadeStartedAt = 0.;
    TWeakObjectPtr<UWorld> TransitionWorld;
    TWeakObjectPtr<UWorld> InitializedWorld;
    TWeakObjectPtr<APlayerController> LockedPlayer;
    bool bSavedCursor = true;
    TArray<TPair<TWeakObjectPtr<AActor>, bool>> FrozenActors;
};
