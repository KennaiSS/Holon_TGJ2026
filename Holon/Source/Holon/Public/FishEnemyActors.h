#pragma once

#include "CoreMinimal.h"
#include "Boids3DLabActors.h"
#include "GameFramework/Actor.h"
#include "FishEnemyActors.generated.h"

class UStaticMeshComponent;
class UStaticMesh;
class UInstancedStaticMeshComponent;
class UMaterialInstanceDynamic;
class USphereComponent;
class AFishEnemyTestArea;
class UNiagaraComponent;
class UNiagaraSystem;

struct FEnemyCapturedVisual
{
    FTransform Start;
    float Age = 0.f;
};

UENUM(BlueprintType)
enum class EFishEnemyKind : uint8
{
    Small,
    Charge,
    Suction
};

UENUM(BlueprintType)
enum class EFishEnemyPhase : uint8
{
    Idle,
    Warning,
    Attacking,
    Cooldown
};

UCLASS(Blueprintable)
class HOLON_API AFishEnemyActor : public AActor
{
    GENERATED_BODY()
public:
    AFishEnemyActor();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void OnConstruction(const FTransform& Transform) override;

    UFUNCTION(BlueprintCallable, Category = "Enemy")
    bool RequestAttack();
    UFUNCTION(BlueprintCallable, Category = "Enemy")
    void ResetEnemy();
    UFUNCTION(BlueprintCallable, Category = "Enemy")
    void SetAttacksEnabled(bool bEnabled);
    UFUNCTION(BlueprintPure, Category = "Enemy")
    FVector GetMouthPosition() const;
    UFUNCTION(BlueprintPure, Category = "Enemy|Visual")
    bool IsThreatActive() const { return IsAllowed() && IsActorTickEnabled(); }
    float GetImpactAge() const { return ImpactAge; }
    FVector GetImpactPosition() const { return ImpactOrigin; }
    void HideDistortion();
    void ResetPresentation();

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Enemy")
    TObjectPtr<USphereComponent> Body;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Enemy|Collision")
    TObjectPtr<USphereComponent> CaptureCollider;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Enemy|Collision")
    TObjectPtr<USphereComponent> ImpactCollider;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Enemy")
    TObjectPtr<UStaticMeshComponent> VisualMesh;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Visual")
    TObjectPtr<UStaticMesh> EnemyMesh;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Visual")
    TArray<TObjectPtr<UMaterialInterface>> EnemyMaterials;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Visual")
    FTransform MeshReferenceTransform = FTransform::Identity;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Visual", meta = (ClampMin = "1"))
    float VisualSize = 1.5f;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Enemy")
    EFishEnemyKind Kind = EFishEnemyKind::Small;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Enemy")
    EFishEnemyPhase Phase = EFishEnemyPhase::Idle;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy")
    bool bAttacksEnabled = true;
    UPROPERTY(EditInstanceOnly, BlueprintReadWrite, Category = "Enemy")
    TObjectPtr<ABoids3DSchoolActor> School;
    UPROPERTY(EditInstanceOnly, BlueprintReadWrite, Category = "Enemy")
    TObjectPtr<AFishEnemyTestArea> TestArea;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Timing", meta = (ClampMin = "0.05"))
    float WarningTime = 0.3f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Timing", meta = (ClampMin = "0.1"))
    float CooldownTime = 2.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Timing", meta = (ClampMin = "0.1"))
    float AttackDuration = 0.6f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Detection", meta = (ClampMin = "50"))
    float DetectionRadius = 650.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Attack", meta = (ClampMin = "0"))
    float AttackSpeed = 850.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Attack", meta = (ClampMin = "1"))
    float AttackRadius = 100.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Attack", meta = (ClampMin = "1", ClampMax = "512"))
    int32 MinFishPerAttack = 1;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Attack", meta = (ClampMin = "1", ClampMax = "512"))
    int32 MaxFishPerAttack = 1;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Attack", meta = (ClampMin = "0"))
    float EscapeSpeedThreshold = 400.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Attack")
    int32 RandomSeed = 43;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Scatter", meta = (ClampMin = "0"))
    float ScatterRadius = 650.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Scatter", meta = (ClampMin = "0"))
    float ScatterStrength = 1200.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Scatter", meta = (ClampMin = "0"))
    float RecoveryTime = 1.5f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Suction", meta = (ClampMin = "1"))
    float SuctionRadius = 1400.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Suction", meta = (ClampMin = "0"))
    float SuctionAcceleration = 1100.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Suction", meta = (ClampMin = "0"))
    float ApproachSpeed = 90.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Suction", meta = (ClampMin = "0"))
    float MouthOffset = 250.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Visual")
    bool bShowAttackTelegraphs = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy|Visual")
    TObjectPtr<UMaterialInterface> WaterEffectMaterial;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Enemy|Visual")
    TObjectPtr<UInstancedStaticMeshComponent> WaterEffects;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Enemy|Visual")
    TObjectPtr<UInstancedStaticMeshComponent> CapturedFishVisuals;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Enemy|Visual")
    TObjectPtr<UNiagaraComponent> LocalDistortion;
    UPROPERTY(EditDefaultsOnly, Category = "Enemy|Visual")
    TSoftObjectPtr<UNiagaraSystem> DistortionSystem = TSoftObjectPtr<UNiagaraSystem>(FSoftObjectPath(TEXT("/Game/Art/VFX/Enemies/Niagara/NS_EnemyDistortion.NS_EnemyDistortion")));
    UPROPERTY(EditDefaultsOnly, Category = "Enemy|Visual")
    TSoftObjectPtr<UMaterialInterface> DistortionMaterial = TSoftObjectPtr<UMaterialInterface>(FSoftObjectPath(TEXT("/Game/Art/VFX/Enemies/Materials/M_EnemyLocalDistortion.M_EnemyLocalDistortion")));
    UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category = "Enemy|Visual")
    float LocalEffectIntensity = 0.f;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Enemy")
    int32 CapturedThisAttack = 0;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Enemy")
    int32 AttackCount = 0;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Enemy")
    bool bSpeedEvaded = false;

private:
    bool ResolveSchool();
    bool IsAllowed() const;
    bool FindTarget(FVector& OutTarget) const;
    // [首领捕食] 用捕食球的相对运动扫掠检测独行首领，只在本次攻击具有资格时调用死亡入口。
    bool TryKillLeaderAlongSegment(FVector Start, FVector End, float Radius, float LeaderDeltaTime);
    void StepEnemy(float Step);
    void BeginStrike();
    void FinishStrike();
    void ClearForces();
    void DrawTelegraphs() const;
    int32 CaptureFish(const TArray<int32>& FishIds, int32 Limit);
    void InitializeEffects();
    void UpdateEffects(float DeltaSeconds);
    FVector MoveEnemy(FVector DesiredPosition);
    FTransform HomeTransform;
    FVector LockedTarget = FVector::ZeroVector;
    FVector StrikeDirection = FVector::ForwardVector;
    float PhaseElapsed = 0.f;
    float ContactElapsed = -1.f;
    FVector PendingImpactStart = FVector::ZeroVector;
    double TickAccumulator = 0.;
    int32 CaptureLimit = 0;
    // [首领捕食] 进入本次警告时锁存；期间出现跟随成员后只会取消，不会再次开启。
    bool bCanKillLeaderThisAttack = false;
    bool bScattered = false;
    bool bHasHome = false;
    FRandomStream Random;
    TSet<int32> HitFish;
    TSet<int32> ScatteredFish;
    TArray<FEnemyCapturedVisual> CaptureVisuals;
    FVector ImpactOrigin = FVector::ZeroVector;
    FVector ImpactDirection = FVector::ForwardVector;
    float ImpactAge = 1.f;
    UPROPERTY()
    TObjectPtr<UMaterialInstanceDynamic> VisualMaterial;
    UPROPERTY(Transient)
    TObjectPtr<UMaterialInstanceDynamic> DistortionMID;
};

UCLASS(Blueprintable)
class HOLON_API AFishSmallEnemy : public AFishEnemyActor
{
    GENERATED_BODY()
public:
    AFishSmallEnemy();
};

UCLASS(Blueprintable)
class HOLON_API AFishChargeEnemy : public AFishEnemyActor
{
    GENERATED_BODY()
public:
    AFishChargeEnemy();
};

UCLASS(Blueprintable)
class HOLON_API AFishSuctionEnemy : public AFishEnemyActor
{
    GENERATED_BODY()
public:
    AFishSuctionEnemy();
};

UCLASS(Blueprintable)
class HOLON_API AFishEnemyTestArea : public AActor
{
    GENERATED_BODY()
public:
    AFishEnemyTestArea();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    UFUNCTION(BlueprintCallable, Category = "Enemy Test")
    void ToggleTest();
    UFUNCTION(BlueprintCallable, Category = "Enemy Test")
    void SelectEnemy(int32 Index);
    UFUNCTION(BlueprintCallable, Category = "Enemy Test")
    void ResetTest();
    UFUNCTION(BlueprintCallable, Category = "Enemy Test")
    void LeaveTest();
    UFUNCTION(BlueprintPure, Category = "Enemy Test")
    bool IsTestActive() const { return bTestActive; }
    UFUNCTION(BlueprintPure, Category = "Enemy Test")
    FVector GetLaneCenter(int32 Index) const;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy Test")
    bool bEnableTestControls = false;
    UPROPERTY(EditInstanceOnly, BlueprintReadWrite, Category = "Enemy Test")
    TArray<TObjectPtr<AFishEnemyActor>> Enemies;
    UPROPERTY(EditInstanceOnly, BlueprintReadWrite, Category = "Enemy Test")
    TSubclassOf<AActor> TestPickupClass;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy Test", meta = (ClampMin = "1", ClampMax = "100"))
    int32 TestFollowerCount = 30;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy Test")
    float LaneSpacing = 3200.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Enemy Test", meta = (ClampMin = "1"))
    float TestBoostMultiplier = 2.1f;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Enemy Test")
    int32 SelectedEnemy = 0;
private:
    void EnsureTestInput();
    void BoostPressed();
    void BoostReleased();
    bool CaptureMainState();
    void ShowControls() const;
    TWeakObjectPtr<APlayerController> InputPlayer;
    bool bTestInputBound = false;
    UPROPERTY()
    TObjectPtr<ABoids3DSchoolActor> School;
    UPROPERTY()
    TObjectPtr<ABoids3DLeaderPawn> Leader;
    UPROPERTY()
    TArray<TObjectPtr<AActor>> TestPickups;
    FSchoolEnemyTestSnapshot SavedSchool;
    FTransform SavedLeaderTransform;
    FVector SavedVelocity;
    FVector SavedDirection;
    double SavedPitch = 0.;
    float SavedCruiseSpeed = 0.f;
    float SavedEffectiveSpeed = 0.f;
    float SavedSpeedMultiplier = 1.f;
    float SavedAccelerationMultiplier = 1.f;
    float SavedStrayDistance = 0.f;
    float SavedRejoinDistance = 0.f;
    bool bTestActive = false;
    int32 PendingTestIndex = INDEX_NONE;
};
