#pragma once

#include "CoreMinimal.h"
#include "Boids3DLabActors.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "FishLevelFlow.generated.h"

class UArrowComponent;
class UBoxComponent;
class AFishLevelEnd;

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
    UPROPERTY(Transient, VisibleInstanceOnly, BlueprintReadOnly, Category = "Level Start")
    bool bSpawnInitialized = false;
    UPROPERTY(Transient, VisibleInstanceOnly, BlueprintReadOnly, Category = "Level Start")
    FString LastError;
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

UCLASS()
class HOLON_API UFishLevelFlowSubsystem : public UGameInstanceSubsystem
{
    GENERATED_BODY()
public:
    static UFishLevelFlowSubsystem* Get(const UObject* Context);
    void PrepareArrival(APlayerController* Player);
    void InitializeLevel(UWorld* World);
    bool BeginTransition(AFishLevelEnd* Exit, ABoids3DLeaderPawn* Leader);
    void UpdateDeparture(AFishLevelEnd* Exit);
    void UpdateArrival(AFishLevelStart* Start);

    UFUNCTION(BlueprintPure, Category = "Level Flow")
    bool IsTransitioning() const { return bTransitioning; }
    UFUNCTION(BlueprintPure, Category = "Level Flow")
    int32 GetCarriedFollowerCount() const { return CarriedCount; }

private:
    bool IsDestination(const UWorld* World) const;
    void FreezeGameplay(UWorld* World);
    void LockPlayer(APlayerController* Player);
    void RestoreGameplay();
    void SetFade(UWorld* World, float Amount) const;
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
