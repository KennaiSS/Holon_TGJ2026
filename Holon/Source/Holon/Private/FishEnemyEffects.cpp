#include "FishEnemyActors.h"
#include "Camera/CameraComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace
{
    void UpdateEffectInstances(UInstancedStaticMeshComponent* Component, const TArray<FTransform>& Transforms)
    {
        while (Component->GetInstanceCount() > Transforms.Num()) { Component->RemoveInstance(Component->GetInstanceCount() - 1); }
        while (Component->GetInstanceCount() < Transforms.Num()) { Component->AddInstance(FTransform::Identity, true); }
        if (!Transforms.IsEmpty()) { Component->BatchUpdateInstancesTransforms(0, Transforms, true, true, true); }
    }

    void AddWaterStreak(TArray<FTransform>& Transforms, const FVector& Position, const FVector& Direction, double Length, double Radius)
    {
        if (Radius < 0.1 || Length < 0.1) { return; }
        Transforms.Emplace(Direction.Rotation().Quaternion(), Position, FVector(Length / 100., Radius / 50., Radius / 50.));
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

    TArray<FTransform> WaterTransforms;
    WaterEffects->SetVisibility(WaterEffectMaterial != nullptr && bActive);
    if (WaterEffectMaterial && bActive)
    {
        FVector Right = GetActorRightVector();
        FVector Up = GetActorUpVector();
        if (IsValid(School->Leader->OrthoCamera))
        {
            Right = School->Leader->OrthoCamera->GetRightVector();
            Up = School->Leader->OrthoCamera->GetUpVector();
        }
        const FVector Mouth = GetMouthPosition();
        if (Kind == EFishEnemyKind::Suction && (bWarning || bAttacking))
        {
            const double RingRadius = AttackRadius * (0.6 + 0.15 * FMath::Sin(Time * 10.));
            for (int32 Index = 0; Index < 24; ++Index)
            {
                const double Angle = Index * 2. * PI / 24.;
                const FVector Radial = Right * FMath::Cos(Angle) + Up * FMath::Sin(Angle);
                const FVector Tangent = -Right * FMath::Sin(Angle) + Up * FMath::Cos(Angle);
                AddWaterStreak(WaterTransforms, Mouth + Radial * RingRadius, Tangent, 24., 5.);
            }
            if (bAttacking)
            {
                const auto Directions = FishBoids3D::FibonacciDirections(32);
                for (int32 Index = 0; Index < Directions.Num(); ++Index)
                {
                    for (int32 Layer = 0; Layer < 2; ++Layer)
                    {
                        const double Travel = Index * 0.61803398875 + Layer * 0.5 - Time * 0.9;
                        const double PhaseOffset = Travel - FMath::FloorToDouble(Travel);
                        const double Distance = FMath::Lerp(double(AttackRadius) * 0.4, double(SuctionRadius), PhaseOffset);
                        const double Size = 1. - PhaseOffset * 0.45;
                        AddWaterStreak(WaterTransforms, Mouth + Directions[Index] * Distance, -Directions[Index],
                            65. * Size, 6. * Size);
                    }
                }
            }
        }
        if (ImpactAge < 0.4f)
        {
            const double Progress = ImpactAge / 0.4;
            const double Radius = 55. + Progress * (Kind == EFishEnemyKind::Charge ? 380. : 100.);
            for (int32 Index = 0; Index < 24; ++Index)
            {
                const double Angle = Index * 2. * PI / 24.;
                const FVector Radial = Right * FMath::Cos(Angle) + Up * FMath::Sin(Angle);
                AddWaterStreak(WaterTransforms, ImpactOrigin + Radial * Radius, Radial,
                    55. * (1. - Progress), 9. * (1. - Progress));
            }
        }
        if (Kind == EFishEnemyKind::Charge)
        {
            for (const auto& State : School->GetStates())
            {
                if (!ScatteredFish.Contains(State.Id) || State.EnemyDisruptionTime <= 0.) { continue; }
                const double Speed = State.EnemyVelocity.Size();
                if (Speed < 25.) { continue; }
                const FVector Direction = State.EnemyVelocity / Speed;
                const double Length = FMath::Clamp(Speed * 0.14, 20., 110.);
                AddWaterStreak(WaterTransforms, State.Position - Direction * Length * 0.65, Direction, Length, 4.);
            }
        }
    }
    UpdateEffectInstances(WaterEffects, WaterTransforms);
}
