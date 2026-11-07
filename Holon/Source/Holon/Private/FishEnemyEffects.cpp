#include "FishEnemyActors.h"
#include "FishThreatEffects.h"
#include "Camera/CameraComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"

namespace
{
    void UpdateEffectInstances(UInstancedStaticMeshComponent* Component, const TArray<FTransform>& Transforms)
    {
        while (Component->GetInstanceCount() > Transforms.Num()) { Component->RemoveInstance(Component->GetInstanceCount() - 1); }
        while (Component->GetInstanceCount() < Transforms.Num()) { Component->AddInstance(FTransform::Identity, true); }
        if (!Transforms.IsEmpty()) { Component->BatchUpdateInstancesTransforms(0, Transforms, true, true, true); }
    }

}

void AFishEnemyActor::InitializeEffects()
{
    if (WaterEffectMaterial) { WaterEffects->SetMaterial(0, WaterEffectMaterial); }
    if (!VisualMaterial && VisualMesh->GetNumMaterials() > 0) { VisualMaterial = VisualMesh->CreateDynamicMaterialInstance(0); }
    if (IsValid(School) && School->FishInstances->GetStaticMesh())
    {
        CapturedFishVisuals->SetStaticMesh(School->FishInstances->GetStaticMesh());
        for (int32 Index = 0; Index < School->FishInstances->GetNumMaterials(); ++Index)
        {
            CapturedFishVisuals->SetMaterial(Index, School->FishInstances->GetMaterial(Index));
        }
    }
    if (GetNetMode() != NM_DedicatedServer && LocalDistortion)
    {
        LocalDistortion->SetAsset(DistortionSystem.LoadSynchronous());
        if (auto* Parent = DistortionMaterial.LoadSynchronous())
        {
            Parent->GetMaterial()->CacheShaders(EMaterialShaderPrecompileMode::Background);
            DistortionMID = UMaterialInstanceDynamic::Create(Parent, this);
            LocalDistortion->SetVariableMaterial(TEXT("User.EnemyDistortionMaterial"), DistortionMID);
            DistortionMID->SetScalarParameterValue(TEXT("EnemyIntensity"), 0.f);
            DistortionMID->SetScalarParameterValue(TEXT("Step"), Kind == EFishEnemyKind::Suction ? 16.f : (Kind == EFishEnemyKind::Charge ? 12.f : 8.f));
            DistortionMID->SetScalarParameterValue(TEXT("NoiseIntensity"), 0.2f);
            DistortionMID->SetScalarParameterValue(TEXT("Str"), Kind == EFishEnemyKind::Suction ? 0.18f : (Kind == EFishEnemyKind::Charge ? -0.22f : -0.1f));
            DistortionMID->SetScalarParameterValue(TEXT("EnemyStretch"), Kind == EFishEnemyKind::Charge ? 2.5f : 1.f);
            DistortionMID->SetScalarParameterValue(TEXT("LocalRadius"), Kind == EFishEnemyKind::Suction ? 0.35f : (Kind == EFishEnemyKind::Charge ? 0.23f : 0.12f));
        }
    }
}

void AFishEnemyActor::HideDistortion()
{
    LocalEffectIntensity = 0.f;
    if (DistortionMID) { DistortionMID->SetScalarParameterValue(TEXT("EnemyIntensity"), 0.f); }
    if (LocalDistortion)
    {
        LocalDistortion->SetVisibility(false);
        if (LocalDistortion->IsActive()) { LocalDistortion->DeactivateImmediate(); }
    }
}

void AFishEnemyActor::ResetPresentation()
{
    HideDistortion();
    ImpactAge = 1.f;
    CaptureVisuals.Reset();
    if (CapturedFishVisuals) { CapturedFishVisuals->ClearInstances(); }
}

int32 AFishEnemyActor::CaptureFish(const TArray<int32>& FishIds, int32 Limit)
{
    if (!IsValid(School) || Limit <= 0) { return 0; }
    TArray<int32> Candidates;
    TArray<FEnemyCapturedVisual> NewVisuals;
    const auto& States = School->GetStates();
    for (int32 Id : FishIds)
    {
        if (Candidates.Num() >= Limit) { break; }
        if (Candidates.Contains(Id)) { continue; }
        const int32 Index = States.IndexOfByPredicate([Id](const FBoid3DState& State) { return State.Id == Id; });
        if (Index == INDEX_NONE) { continue; }
        FTransform Transform;
        if (School->FishInstances->GetInstanceTransform(Index, Transform, true))
        {
            NewVisuals.Add({ Transform, 0.f });
        }
        Candidates.Add(Id);
    }
    const int32 Captured = School->ConsumeFish(Candidates, Limit);
    if (Captured > 0)
    {
        CaptureVisuals.Append(NewVisuals);
        if (Kind != EFishEnemyKind::Suction)
        {
            ImpactOrigin = GetMouthPosition();
            ImpactDirection = GetActorForwardVector();
            ImpactAge = 0.f;
        }
    }
    return Captured;
}

void AFishEnemyActor::UpdateEffects(float DeltaSeconds)
{
    ImpactAge += DeltaSeconds;
    const double Time = GetWorld()->GetTimeSeconds();
    const bool bActive = IsAllowed();
    const bool bWarning = bActive && Phase == EFishEnemyPhase::Warning;
    const bool bAttacking = bActive && Phase == EFishEnemyPhase::Attacking;
    if (VisualMaterial)
    {
        float Glow = bWarning ? 0.2f + 0.15f * FMath::Sin(float(Time) * 12.f) : (bAttacking ? 0.35f : 0.f);
        if (bActive) { Glow = FMath::Max(Glow, FMath::Max(0.f, 1.f - ImpactAge / 0.35f)); }
        VisualMaterial->SetScalarParameterValue(TEXT("AttackGlow"), Glow);
    }
    TArray<FTransform> CapturedTransforms;
    for (auto& Capture : CaptureVisuals)
    {
        Capture.Age += DeltaSeconds;
        const double Alpha = FMath::Clamp(double(Capture.Age) / 0.24, 0., 1.);
        if (Alpha >= 1.) { continue; }
        FTransform Transform = Capture.Start;
        Transform.SetLocation(FMath::Lerp(Capture.Start.GetLocation(), GetMouthPosition(), Alpha * Alpha));
        Transform.SetScale3D(Capture.Start.GetScale3D() * (1. - Alpha * Alpha * 0.95));
        CapturedTransforms.Add(Transform);
    }
    CaptureVisuals.RemoveAll([](const FEnemyCapturedVisual& Visual) { return Visual.Age >= 0.24f; });
    UpdateEffectInstances(CapturedFishVisuals, CapturedTransforms);

    WaterEffects->SetVisibility(false);
    if (WaterEffects->GetInstanceCount() > 0) { WaterEffects->ClearInstances(); }
    const auto* Presentation = IsValid(School) && IsValid(School->Leader) ? School->Leader->ThreatEffects.Get() : nullptr;
    const bool bVisible = bActive && Presentation && !Presentation->bEffectsSuppressed;
    if (!bVisible || !DistortionMID || !DistortionMID->GetMaterial()->IsComplete() || !LocalDistortion || !LocalDistortion->GetAsset())
    {
        HideDistortion();
        return;
    }
    const float Duration = Kind == EFishEnemyKind::Charge ? 0.4f : 0.15f;
    const float Impact = Kind == EFishEnemyKind::Suction ? 0.f : FMath::Clamp(1.f - ImpactAge / Duration, 0.f, 1.f);
    const float Target = FMath::Max(Impact, bAttacking ? 0.75f : (bWarning ? 0.18f : 0.f));
    LocalEffectIntensity = FMath::FInterpTo(LocalEffectIntensity, Target, DeltaSeconds, Target > LocalEffectIntensity ? 25.f : 12.f);
    if (LocalEffectIntensity < 0.005f)
    {
        HideDistortion();
        return;
    }
    const FVector Mouth = GetMouthPosition();
    DistortionMID->SetScalarParameterValue(TEXT("EnemyIntensity"), LocalEffectIntensity);
    DistortionMID->SetVectorParameterValue(TEXT("MouthPosition"), FLinearColor(Mouth));
    FVector2D Axis(1., 0.);
    if (IsValid(School->Leader->OrthoCamera))
    {
        Axis = FVector2D(FVector::DotProduct(GetActorForwardVector(), School->Leader->OrthoCamera->GetRightVector()),
            -FVector::DotProduct(GetActorForwardVector(), School->Leader->OrthoCamera->GetUpVector())).GetSafeNormal();
    }
    DistortionMID->SetVectorParameterValue(TEXT("LocalAxis"), FLinearColor(Axis.X, Axis.Y, 0.f));
    LocalDistortion->SetWorldLocation(Mouth);
    LocalDistortion->SetWorldScale3D(FVector(Kind == EFishEnemyKind::Suction ? 3.f : (Kind == EFishEnemyKind::Charge ? 1.8f : 0.8f)));
    LocalDistortion->SetVisibility(true);
    if (!LocalDistortion->IsActive() || LocalDistortion->IsComplete()) { LocalDistortion->Activate(true); }
}
