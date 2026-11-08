#include "FishThreatEffects.h"
#include "Boids3DLabActors.h"
#include "FishEnemyActors.h"
#include "FishLevelFlow.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/TextRenderComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "NiagaraComponent.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraSpriteRendererProperties.h"
#include "NiagaraSystem.h"
#include "SceneView.h"
#include "UObject/UnrealType.h"

namespace
{
    bool Flag(UObject* Object, FName Name, bool Fallback = false)
    {
        const auto* Property = IsValid(Object) ? FindFProperty<FBoolProperty>(Object->GetClass(), Name) : nullptr;
        return Property ? Property->GetPropertyValue_InContainer(Object) : Fallback;
    }

    AActor* Reference(UObject* Object, FName Name)
    {
        const auto* Property = IsValid(Object) ? FindFProperty<FObjectPropertyBase>(Object->GetClass(), Name) : nullptr;
        return Property ? Cast<AActor>(Property->GetObjectPropertyValue_InContainer(Object)) : nullptr;
    }

    FLinearColor ThreatColor(const AFishEnemyActor* Enemy)
    {
        if (Enemy && Enemy->Kind == EFishEnemyKind::Suction) { return FLinearColor(0.08f, 0.65f, 1.f); }
        return Enemy && Enemy->Kind == EFishEnemyKind::Charge ? FLinearColor(1.f, 0.55f, 0.12f) : FLinearColor(1.f, 0.3f, 0.12f);
    }
}

UFishThreatEffectsComponent::UFishThreatEffectsComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
    PrimaryComponentTick.bTickEvenWhenPaused = true;
    AlertSystem = TSoftObjectPtr<UNiagaraSystem>(FSoftObjectPath(TEXT("/Game/Art/VFX/School/Niagara/NS_LeaderCall.NS_LeaderCall")));
    for (const TCHAR* Name : { TEXT("M_EnemyScreenFeedback") })
    {
        CameraMaterials.Emplace(FSoftObjectPath(FString::Printf(TEXT("/Game/Art/VFX/Enemies/Materials/%s.%s"), Name, Name)));
    }
}

bool UFishThreatEffectsComponent::PrepareDistortionAsset(UNiagaraSystem* System, UMaterialInterface* Material)
{
#if WITH_EDITOR
    if (!System || !Material) { return false; }
    const FNiagaraVariable Binding(FNiagaraTypeDefinition::GetUMaterialDef(), TEXT("User.EnemyDistortionMaterial"));
    System->Modify();
    System->GetExposedParameters().AddParameter(Binding);
    bool bFound = false;
    for (auto& Handle : System->GetEmitterHandles())
    {
        const auto Version = Handle.GetInstance();
        auto* Data = Version.Emitter ? Version.Emitter->GetEmitterData(Version.Version) : nullptr;
        if (!Data) { continue; }
        bool bEmitterDistortion = false;
        for (auto* Renderer : Data->GetRenderers())
        {
            auto* Sprite = Cast<UNiagaraSpriteRendererProperties>(Renderer);
            if (!Sprite) { continue; }
            Sprite->Modify();
            const bool bDistortion = Sprite->Material && (Sprite->Material == Material
                || Sprite->Material->GetPathName().Contains(TEXT("scene_blur"))
                || Sprite->Material->GetPathName().Contains(TEXT("EnemyLocalDistortion")));
            Sprite->SetIsEnabled(bDistortion);
            if (bDistortion)
            {
                Sprite->Material = Material;
                Sprite->MICMaterial = nullptr;
                Sprite->MaterialUserParamBinding.Parameter = Binding;
                bFound = true;
                bEmitterDistortion = true;
            }
        }
        Handle.SetIsEnabled(bEmitterDistortion, *System, true);
    }
    System->RequestCompile(true);
    System->WaitForCompilationComplete(false, false);
    System->MarkPackageDirty();
    return bFound;
#else
    return false;
#endif
}

void UFishThreatEffectsComponent::BeginPlay()
{
    Super::BeginPlay();
    auto* Leader = Cast<ABoids3DLeaderPawn>(GetOwner());
    if (!Leader || GetNetMode() == NM_DedicatedServer) { return; }
    AlertWave = NewObject<UNiagaraComponent>(Leader, TEXT("EnemyRangeAlert"));
    AlertWave->SetAutoActivate(false);
    AlertWave->SetupAttachment(Leader->GetRootComponent());
    AlertWave->SetAsset(AlertSystem.LoadSynchronous());
    Leader->AddInstanceComponent(AlertWave);
    AlertWave->RegisterComponent();
    AlertMark = NewObject<UTextRenderComponent>(Leader, TEXT("EnemyRangeMark"));
    AlertMark->SetupAttachment(Leader->GetRootComponent());
    AlertMark->SetText(FText::FromString(TEXT("!")));
    AlertMark->SetHorizontalAlignment(EHTA_Center);
    AlertMark->SetVerticalAlignment(EVRTA_TextCenter);
    AlertMark->SetWorldSize(75.f);
    AlertMark->SetVisibility(false);
    AlertMark->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    AlertMark->SetCastShadow(false);
    Leader->AddInstanceComponent(AlertMark);
    AlertMark->RegisterComponent();
    for (TActorIterator<AActor> It(GetWorld()); It; ++It)
    {
        if (It->GetClass()->GetName() == TEXT("BP_Stage01Flow_C")) { Stage01Flow = *It; }
        if (It->GetClass()->GetName() == TEXT("BP_Stage03DefenseTutorial_C")) { Stage03Tutorial = *It; }
        if (It->GetClass()->GetName() == TEXT("BP_Stage04Flow_C")) { Stage04Flow = *It; }
    }
}

void UFishThreatEffectsComponent::BindCamera(ABoids3DLeaderPawn* Leader)
{
    if (!Leader || !IsValid(Leader->OrthoCamera) || BoundCamera == Leader->OrthoCamera) { return; }
    if (BoundCamera.IsValid())
    {
        for (const auto& Material : CameraMIDs) { BoundCamera->RemoveBlendable(Material.Get()); }
    }
    BoundCamera = Leader->OrthoCamera;
    CameraMIDs.Reset();
    for (const auto& Material : CameraMaterials)
    {
        auto* Parent = Material.LoadSynchronous();
        if (Parent) { Parent->GetMaterial()->CacheShaders(EMaterialShaderPrecompileMode::Background); }
        auto* MID = Parent ? UMaterialInstanceDynamic::Create(Parent, this) : nullptr;
        CameraMIDs.Add(MID);
        if (MID)
        {
            MID->SetScalarParameterValue(TEXT("EnemyIntensity"), 0.f);
            MID->SetScalarParameterValue(TEXT("Blur_str"), 0.12f);
            MID->SetScalarParameterValue(TEXT("Offset"), 0.003f);
            BoundCamera->AddOrUpdateBlendable(MID, 0.f);
        }
    }
}

void UFishThreatEffectsComponent::AlertForEnemy(AFishEnemyActor* Enemy)
{
    if (!IsValid(Enemy) || !AlertWave || !AlertMark) { return; }
    const double Now = GetWorld()->GetRealTimeSeconds();
    if (Now - LastAlertAt < AlertCooldown) { return; }
    LastAlertAt = AlertStartedAt = Now;
    LastAlertEnemy = Enemy;
    ++AlertCount;
    Encounters.FindOrAdd(Enemy).bAlerted = true;
    AlertWave->Activate(true);
    AlertMark->SetTextRenderColor(ThreatColor(Enemy).ToFColor(true));
    AlertMark->SetVisibility(true);
}

void UFishThreatEffectsComponent::UpdateAlert(APlayerController* Player)
{
    if (!AlertWave || !AlertMark || !Player || !Player->PlayerCameraManager) { return; }
    const bool bShow = GetWorld()->GetRealTimeSeconds() - AlertStartedAt < AlertDuration
        && IsValid(LastAlertEnemy) && (LastAlertEnemy->IsThreatActive() || bRevealWasPlaying);
    AlertMark->SetVisibility(bShow);
    const FVector Head = GetOwner()->GetActorLocation() + FVector(0., 0., 145.);
    AlertWave->SetWorldLocation(GetOwner()->GetActorLocation() + FVector(0., 0., 60.));
    AlertMark->SetWorldLocation(Head);
    const FRotator View = Player->PlayerCameraManager->GetCameraRotation();
    AlertMark->SetWorldRotation(FRotationMatrix::MakeFromXZ(-View.Vector(), FRotationMatrix(View).GetUnitAxis(EAxis::Z)).Rotator());
    if (!bShow && AlertWave->IsActive()) { AlertWave->DeactivateImmediate(); }
}

void UFishThreatEffectsComponent::SetScreen(float Strength, AFishEnemyActor* Enemy, const FVector2D& Center,
    const FVector2D& LeaderUV, const FVector2D& Direction, float Aspect)
{
    ScreenIntensity = FMath::Clamp(Strength, 0.f, 0.6f);
    ActiveThreat = ScreenIntensity > 0.001f ? Enemy : nullptr;
    const FLinearColor Color = ThreatColor(Enemy);
    for (int32 Index = 0; Index < CameraMIDs.Num(); ++Index)
    {
        auto* MID = CameraMIDs[Index].Get();
        if (!MID || !BoundCamera.IsValid()) { continue; }
        MID->SetScalarParameterValue(TEXT("EnemyIntensity"), ScreenIntensity * (Index == 1 ? 0.4f : (Index == 2 ? 0.3f : 1.f)));
        MID->SetScalarParameterValue(TEXT("EnemyAspect"), Aspect);
        MID->SetScalarParameterValue(TEXT("SuctionMode"), Enemy && Enemy->Kind == EFishEnemyKind::Suction ? 1.f : 0.f);
        MID->SetVectorParameterValue(TEXT("EnemyCenter"), FLinearColor(Center.X, Center.Y, 0.f));
        MID->SetVectorParameterValue(TEXT("LeaderCenter"), FLinearColor(LeaderUV.X, LeaderUV.Y, 0.f));
        MID->SetVectorParameterValue(TEXT("EnemyDirection"), FLinearColor(Direction.X, Direction.Y, 0.f));
        MID->SetVectorParameterValue(TEXT("ColorA"), Color);
        MID->SetVectorParameterValue(TEXT("ColorB"), Color * 0.65f);
        BoundCamera->AddOrUpdateBlendable(MID, MID->GetMaterial()->IsComplete() && ScreenIntensity > 0.001f ? 1.f : 0.f);
    }
}

void UFishThreatEffectsComponent::ResetEffects()
{
    Encounters.Reset();
    LastAlertEnemy = nullptr;
    AlertStartedAt = LastAlertAt = -100.;
    if (AlertWave) { AlertWave->DeactivateImmediate(); }
    if (AlertMark) { AlertMark->SetVisibility(false); }
    SetScreen(0.f, nullptr, FVector2D(0.5), FVector2D(0.5), FVector2D(1., 0.), 1.f);
    if (GetWorld()) { for (TActorIterator<AFishEnemyActor> It(GetWorld()); It; ++It) { It->ResetPresentation(); } }
}

void UFishThreatEffectsComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
    auto* Leader = Cast<ABoids3DLeaderPawn>(GetOwner());
    auto* Player = Leader ? Cast<APlayerController>(Leader->GetController()) : nullptr;
    if (!Leader || !Player || !Player->IsLocalPlayerController()) { return; }
    BindCamera(Leader);
    if (Stage01Flow.IsValid())
    {
        TInlineComponentArray<USceneComponent*> Components(Stage01Flow.Get());
        for (auto* Component : Components)
        {
            if (Component->GetFName() == TEXT("EnemyAlertFX") || Component->GetFName() == TEXT("EnemyAlertMark"))
            {
                Component->SetVisibility(false, true);
                if (auto* FX = Cast<UNiagaraComponent>(Component); FX && FX->IsActive()) { FX->DeactivateImmediate(); }
            }
        }
    }
    const bool bReveal = Flag(Stage01Flow.Get(), TEXT("FirstEnemyRevealPlaying"));
    if (bReveal && !bRevealWasPlaying) { AlertForEnemy(Cast<AFishEnemyActor>(Reference(Stage01Flow.Get(), TEXT("FirstEnemyRef")))); }
    bRevealWasPlaying = bReveal;
    const auto* Flow = UFishLevelFlowSubsystem::Get(this);
    bEffectsSuppressed = !Leader->IsActorTickEnabled() || Player->IsMoveInputIgnored() || Player->GetViewTarget() != Leader
        || (Flow && Flow->IsTransitioning()) || !Flag(Stage01Flow.Get(), TEXT("GameStarted"), true)
        || Flag(Stage01Flow.Get(), TEXT("CS01Playing")) || bReveal || Flag(Stage01Flow.Get(), TEXT("TutorialActive"))
        || Flag(Stage03Tutorial.Get(), TEXT("TutorialActive"))
        || Flag(Stage04Flow.Get(), TEXT("EndingStarted")) || GetWorld()->IsPaused();
    if (bEffectsSuppressed)
    {
        SetScreen(0.f, nullptr, FVector2D(0.5), FVector2D(0.5), FVector2D(1., 0.), 1.f);
        for (TActorIterator<AFishEnemyActor> It(GetWorld()); It; ++It) { It->HideDistortion(); }
        if (!bReveal) { AlertStartedAt = -100.; }
        UpdateAlert(Player);
        return;
    }

    AFishEnemyActor* Alert = nullptr;
    AFishEnemyActor* Strongest = nullptr;
    float NearestDistance = TNumericLimits<float>::Max();
    float Target = 0.f;
    for (auto It = Encounters.CreateIterator(); It; ++It) { if (!It.Key().IsValid()) { It.RemoveCurrent(); } }
    for (TActorIterator<AFishEnemyActor> It(GetWorld()); It; ++It)
    {
        auto* Enemy = *It;
        auto& Encounter = Encounters.FindOrAdd(Enemy);
        const float Distance = FVector::Distance(Leader->GetActorLocation(), Enemy->GetActorLocation());
        const bool bActive = Enemy->IsThreatActive() && !Enemy->IsHidden();
        if (!bActive || Distance > Enemy->DetectionRadius * 1.15f)
        {
            Encounter.OutsideTime += DeltaTime;
            if (Encounter.OutsideTime >= RearmDelay) { Encounter.bAlerted = false; }
        }
        else { Encounter.OutsideTime = 0.f; }
        if (!bActive) { continue; }
        if (Distance <= Enemy->DetectionRadius && !Encounter.bAlerted)
        {
            Encounter.bAlerted = true;
            if (Distance < NearestDistance) { Alert = Enemy; NearestDistance = Distance; }
        }
        float Intensity = 0.f;
        if (Enemy->Kind == EFishEnemyKind::Suction && Enemy->Phase == EFishEnemyPhase::Attacking)
        {
            const float MouthDistance = FVector::Distance(Leader->GetActorLocation(), Enemy->GetMouthPosition());
            Intensity = FMath::Clamp(1.f - MouthDistance / Enemy->SuctionRadius, 0.f, 1.f) * 0.45f;
        }
        else if (Enemy->Kind != EFishEnemyKind::Suction)
        {
            const bool bCharge = Enemy->Kind == EFishEnemyKind::Charge;
            const float Duration = bCharge ? 0.4f : 0.15f;
            Intensity = FMath::Clamp(1.f - Enemy->GetImpactAge() / Duration, 0.f, 1.f) * (bCharge ? 0.58f : 0.16f);
        }
        if (Intensity > Target && Distance <= Enemy->DetectionRadius * 1.5f) { Strongest = Enemy; Target = Intensity; }
    }
    if (Alert) { AlertForEnemy(Alert); }
    UpdateAlert(Player);

    if (!Strongest && IsValid(ActiveThreat) && ActiveThreat->Kind == EFishEnemyKind::Suction && ActiveThreat->IsThreatActive())
    {
        Strongest = ActiveThreat;
    }
    if (Strongest && Strongest->Kind == EFishEnemyKind::Suction)
    {
        Target = FMath::FInterpConstantTo(ScreenIntensity, Target, DeltaTime, Target > ScreenIntensity ? 3.f : 2.25f);
    }

    FVector2D Center(0.5), LeaderUV(0.5), Direction(1., 0.);
    float Aspect = 1.f;
    FSceneViewProjectionData Projection;
    const auto* Local = Player->GetLocalPlayer();
    const auto* Viewport = GetWorld()->GetGameViewport();
    if (Local && Viewport && Viewport->Viewport && Local->GetProjectionData(Viewport->Viewport, Projection))
    {
        const FIntRect Rect = Projection.GetConstrainedViewRect();
        const FVector2D Size(Rect.Width(), Rect.Height());
        const FMatrix Matrix = Projection.ComputeViewProjectionMatrix();
        auto Project = [&](const FVector& Point, FVector2D& Result)
        {
            FVector2D Pixel;
            if (!FSceneView::ProjectWorldToScreen(Point, Rect, Matrix, Pixel)) { return false; }
            Result = (Pixel - FVector2D(Rect.Min)) / Size;
            return true;
        };
        Aspect = Size.X / FMath::Max(1., Size.Y);
        Project(Leader->GetActorLocation(), LeaderUV);
        if (Strongest)
        {
            const FVector Point = Strongest->Kind == EFishEnemyKind::Suction ? Strongest->GetMouthPosition() : Strongest->GetImpactPosition();
            if (!Project(Point, Center) || Center.X < -0.1 || Center.X > 1.1 || Center.Y < -0.1 || Center.Y > 1.1) { Target = 0.f; }
            Direction = (Center - LeaderUV).GetSafeNormal();
        }
    }
    SetScreen(Target, Strongest, Center, LeaderUV, Direction, Aspect);
}

void UFishThreatEffectsComponent::EndPlay(const EEndPlayReason::Type Reason)
{
    if (BoundCamera.IsValid()) { for (const auto& Material : CameraMIDs) { BoundCamera->RemoveBlendable(Material.Get()); } }
    if (AlertWave) { AlertWave->DeactivateImmediate(); }
    Super::EndPlay(Reason);
}
