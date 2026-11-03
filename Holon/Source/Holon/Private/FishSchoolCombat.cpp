#include "Boids3DLabActors.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/World.h"

void ABoids3DLeaderPawn::SetEnemyAcceleration(AActor* Source, const FVector& Acceleration)
{
    if (IsValid(Source) && GetWorld() && !Acceleration.ContainsNaN())
    {
        EnemyAccelerations.FindOrAdd(Source) = { Acceleration.GetClampedToMaxSize(1200.), GetWorld()->GetTimeSeconds() + 0.2 };
    }
}

void ABoids3DLeaderPawn::ClearEnemyAcceleration(AActor* Source)
{
    EnemyAccelerations.Remove(Source);
}

void ABoids3DLeaderPawn::ClearEnemyEffects()
{
    EnemyAccelerations.Reset();
    EnemyVelocity = FVector::ZeroVector;
}

FVector ABoids3DSchoolActor::CalculateSuction(FVector Position, FVector Origin, float Radius, float Acceleration)
{
    if (Position.ContainsNaN() || Origin.ContainsNaN() || !FMath::IsFinite(Radius)
        || !FMath::IsFinite(Acceleration) || Radius <= 0.f || Acceleration <= 0.f) { return FVector::ZeroVector; }
    const FVector Delta = Origin - Position;
    const double Distance = Delta.Size();
    if (Distance >= Radius || Distance < SMALL_NUMBER) { return FVector::ZeroVector; }
    return Delta / Distance * double(Acceleration) * FMath::Square(1. - Distance / Radius);
}

TArray<int32> ABoids3DSchoolActor::FindFishInSphere(FVector Center, float Radius) const
{
    TArray<int32> Indices;
    if (Center.ContainsNaN() || !FMath::IsFinite(Radius) || Radius < 0.f) { return Indices; }
    for (int32 Index = 0; Index < States.Num(); ++Index)
    {
        if (FVector::DistSquared(States[Index].Position, Center) <= FMath::Square(double(Radius))) { Indices.Add(Index); }
    }
    Indices.Sort([this, Center](int32 A, int32 B)
    {
        const double DA = FVector::DistSquared(States[A].Position, Center);
        const double DB = FVector::DistSquared(States[B].Position, Center);
        return DA == DB ? States[A].Id < States[B].Id : DA < DB;
    });
    TArray<int32> Ids;
    for (int32 Index : Indices) { Ids.Add(States[Index].Id); }
    return Ids;
}

TArray<int32> ABoids3DSchoolActor::FindFishAlongSegment(FVector Start, FVector End, float Radius) const
{
    TArray<int32> Ids;
    if (Start.ContainsNaN() || End.ContainsNaN() || !FMath::IsFinite(Radius) || Radius < 0.f) { return Ids; }
    const FVector Segment = End - Start;
    const double LengthSquared = Segment.SizeSquared();
    TArray<TPair<double, int32>> Hits;
    for (const FBoid3DState& State : States)
    {
        const double Alpha = LengthSquared > SMALL_NUMBER
            ? FMath::Clamp(FVector::DotProduct(State.Position - Start, Segment) / LengthSquared, 0., 1.) : 0.;
        if (FVector::DistSquared(State.Position, Start + Segment * Alpha) <= FMath::Square(double(Radius)))
        {
            Hits.Emplace(Alpha, State.Id);
        }
    }
    Hits.Sort([](const auto& A, const auto& B) { return A.Key == B.Key ? A.Value < B.Value : A.Key < B.Key; });
    for (const auto& Hit : Hits) { Ids.Add(Hit.Value); }
    return Ids;
}

int32 ABoids3DSchoolActor::ConsumeFish(const TArray<int32>& FishIds, int32 Limit)
{
    if (Limit <= 0 || FishIds.IsEmpty()) { return 0; }
    TSet<int32> RemoveIds;
    for (int32 Id : FishIds)
    {
        if (RemoveIds.Num() >= Limit) { break; }
        if (States.ContainsByPredicate([Id](const FBoid3DState& State) { return State.Id == Id; })) { RemoveIds.Add(Id); }
    }
    const int32 Removed = States.RemoveAll([&RemoveIds](const FBoid3DState& State) { return RemoveIds.Contains(State.Id); });
    if (Removed > 0) { RebuildFollowerStorage(); }
    return Removed;
}

void ABoids3DSchoolActor::ScatterFish(FVector Center, float Radius, FVector Direction, float Strength, float RecoveryTime)
{
    if (Center.ContainsNaN() || Direction.ContainsNaN() || !FMath::IsFinite(Radius)
        || !FMath::IsFinite(Strength) || !FMath::IsFinite(RecoveryTime) || Radius <= 0.f) { return; }
    const double Resistance = GetScatterMultiplier();
    const FVector Forward = Direction.GetSafeNormal(SMALL_NUMBER, FVector::ForwardVector);
    for (FBoid3DState& State : States)
    {
        const FVector Delta = State.Position - Center;
        if (Delta.SizeSquared() > FMath::Square(double(Radius))) { continue; }
        FVector Away = Delta.GetSafeNormal(SMALL_NUMBER, FVector::RightVector);
        Away = (Away + Forward * 0.5).GetSafeNormal();
        State.Velocity += Away * FMath::Max(0.f, Strength) * Resistance;
        State.FollowState = EFishFollowState::Following;
        State.OutOfRangeTime = 0.;
        State.EnemyDisruptionDuration = FMath::Max(0.f, RecoveryTime);
        State.EnemyDisruptionTime = State.EnemyDisruptionDuration;
    }
}

float ABoids3DSchoolActor::GetSchoolSpeed() const
{
    if (States.IsEmpty()) { return IsValid(Leader) ? Leader->GetVelocity().Size() : 0.f; }
    double Speed = 0.;
    int32 Count = 0;
    for (const auto& State : States)
    {
        if (State.FollowState == EFishFollowState::Following) { Speed += State.Velocity.Size(); ++Count; }
    }
    return Count > 0 ? float(Speed / Count) : 0.f;
}

int32 ABoids3DSchoolActor::GetDisruptedFishCount() const
{
    int32 Count = 0;
    for (const auto& State : States) { Count += State.EnemyDisruptionTime > 0.; }
    return Count;
}

void ABoids3DSchoolActor::SetSuctionSource(AActor* Source, FVector Origin, float Radius, float Acceleration)
{
    if (!IsValid(Source) || !GetWorld() || Origin.ContainsNaN() || Radius <= 0.f || !FMath::IsFinite(Acceleration)) { return; }
    SuctionSources.FindOrAdd(Source) = { Origin, Radius, FMath::Max(0.f, Acceleration), GetWorld()->GetTimeSeconds() + 0.2 };
}

void ABoids3DSchoolActor::ClearSuctionSource(AActor* Source)
{
    SuctionSources.Remove(Source);
}

void ABoids3DSchoolActor::ClearEnemyEffects()
{
    SuctionSources.Reset();
    for (auto& State : States) { State.EnemyDisruptionTime = State.EnemyDisruptionDuration = 0.; }
}

void ABoids3DSchoolActor::RebuildFollowerStorage()
{
    const int32 Count = States.Num();
    Probes.Init(FBoids3DProbe(), Count);
    NextProbeTime.Init(SimulatedSeconds, Count);
    AvoidanceSince.Init(SimulatedSeconds - 1., Count);
    CollisionFlags.Init(0, Count);
    VisualRotations.Init(FQuat::Identity, Count);
    for (int32 Index = 0; Index < Count; ++Index)
    {
        VisualRotations[Index] = FishBoids3D::FacingRotation(States[Index].Forward, FQuat::Identity);
    }
    Directions = FishBoids3D::FibonacciDirections(Environment.DirectionCount);
    CompactLocalSlots.Reset();
    CurrentLocalSlots.Reset();
    CompactWorldGoals.Reset();
    CompactGoalVelocities.Reset();
    bCompactTargetsInitialized = false;
    FishInstances->ClearInstances();
    for (const auto& State : States) { FishInstances->AddInstance(FTransform(State.Position), true); }
    UpdateInstances(1.f);
}

FSchoolEnemyTestSnapshot ABoids3DSchoolActor::CaptureEnemyTestSnapshot() const
{
    return { States, LeaderTrail, LeaderTrailDistance, NextFishId, CurrentFormation };
}

void ABoids3DSchoolActor::RestoreEnemyTestSnapshot(const FSchoolEnemyTestSnapshot& Snapshot)
{
    ClearEnemyEffects();
    States = Snapshot.States;
    LeaderTrail = Snapshot.Trail;
    LeaderTrailDistance = Snapshot.TrailDistance;
    NextFishId = Snapshot.NextId;
    CurrentFormation = Snapshot.Formation;
    RebuildFollowerStorage();
}

void ABoids3DSchoolActor::SetEnemyTestFollowers(int32 Count, FVector Center)
{
    ClearEnemyEffects();
    States.Reset();
    LeaderTrail.Reset();
    LeaderTrailDistance = 0.;
    CurrentFormation = EFishFormation::Line;
    const FBox Bounds = FishBoids3DEnvironment::CenterBounds(Environment);
    for (int32 Index = 0; Index < FMath::Clamp(Count, 0, 512); ++Index)
    {
        FBoid3DState State;
        State.Id = NextFishId++;
        State.Position = Bounds.GetClosestPointTo(Center + FVector(-180. - (Index / 6) * 100., ((Index % 3) - 1) * 105., ((Index / 3) % 2) * 90. - 45.));
        State.Forward = IsValid(Leader) ? Leader->GetActorForwardVector() : FVector::ForwardVector;
        State.Velocity = State.Forward * 210.;
        States.Add(State);
    }
    RebuildFollowerStorage();
    RecordLeaderTrail();
}
