#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "FishThreatEffects.generated.h"

class AFishEnemyActor;
class ABoids3DLeaderPawn;
class UNiagaraComponent;
class UNiagaraSystem;
class UTextRenderComponent;
class UCameraComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;

struct FFishThreatEncounter
{
    bool bAlerted = false;
    float OutsideTime = 0.f;
};

UCLASS(ClassGroup = (Fish), meta = (BlueprintSpawnableComponent))
class HOLON_API UFishThreatEffectsComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    UFishThreatEffectsComponent();
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

    UFUNCTION(BlueprintCallable, Category = "Fish|Threat Effects")
    void ResetEffects();
    UFUNCTION(BlueprintCallable, Category = "Fish|Threat Effects")
    void AlertForEnemy(AFishEnemyActor* Enemy);
    UFUNCTION(BlueprintCallable, Category = "Fish|Threat Effects|Assets")
    static bool PrepareDistortionAsset(UNiagaraSystem* System, UMaterialInterface* Material);

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fish|Threat Effects", meta = (ClampMin = "0"))
    float AlertDuration = 0.9f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fish|Threat Effects", meta = (ClampMin = "0"))
    float AlertCooldown = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fish|Threat Effects", meta = (ClampMin = "0"))
    float RearmDelay = 1.f;
    UPROPERTY(EditAnywhere, Category = "Fish|Threat Effects")
    TSoftObjectPtr<UNiagaraSystem> AlertSystem;
    UPROPERTY(EditAnywhere, Category = "Fish|Threat Effects")
    TArray<TSoftObjectPtr<UMaterialInterface>> CameraMaterials;
    UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category = "Fish|Threat Effects")
    TObjectPtr<UNiagaraComponent> AlertWave;
    UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category = "Fish|Threat Effects")
    TObjectPtr<UTextRenderComponent> AlertMark;
    UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category = "Fish|Threat Effects")
    int32 AlertCount = 0;
    UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category = "Fish|Threat Effects")
    float ScreenIntensity = 0.f;
    UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category = "Fish|Threat Effects")
    bool bEffectsSuppressed = true;
    UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category = "Fish|Threat Effects")
    TObjectPtr<AFishEnemyActor> ActiveThreat;
    UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category = "Fish|Threat Effects")
    TObjectPtr<AFishEnemyActor> LastAlertEnemy;

private:
    void SetScreen(float Strength, AFishEnemyActor* Enemy, const FVector2D& Center, const FVector2D& LeaderUV, const FVector2D& Direction, float Aspect);
    void UpdateAlert(APlayerController* Player);
    void BindCamera(ABoids3DLeaderPawn* Leader);
    TMap<TWeakObjectPtr<AFishEnemyActor>, FFishThreatEncounter> Encounters;
    TWeakObjectPtr<AActor> Stage01Flow;
    TWeakObjectPtr<AActor> Stage03Tutorial;
    TWeakObjectPtr<AActor> Stage04Flow;
    TWeakObjectPtr<UCameraComponent> BoundCamera;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UMaterialInstanceDynamic>> CameraMIDs;
    double AlertStartedAt = -100.;
    double LastAlertAt = -100.;
    bool bRevealWasPlaying = false;
};
