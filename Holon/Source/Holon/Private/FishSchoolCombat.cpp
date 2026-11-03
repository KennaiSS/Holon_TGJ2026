#include "Boids3DLabActors.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/World.h"
#include "CollisionQueryParams.h"

namespace
{
    bool ContactTime(const FVector& Start, const FVector& Delta, double Radius, double& Time)
    {
        const double C = Start.SizeSquared() - Radius * Radius;
        if (C <= 0.) { Time = 0.; return true; }
        const double A = Delta.SizeSquared();
        const double B = FVector::DotProduct(Start, Delta);
        if (A < SMALL_NUMBER || B >= 0.) { return false; }
        const double Discriminant = B * B - A * C;
        if (Discriminant < 0.) { return false; }
        Time = (-B - FMath::Sqrt(Discriminant)) / A;
        return Time >= 0. && Time <= 1.;
    }
}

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
    return Delta / Distance * double(Acceleration) * (1. - Distance / Radius);
}

TArray<int32> ABoids3DSchoolActor::FindFishInSphere(FVector Center, float Radius) const
{
    TArray<int32> Indices;
    if (Center.ContainsNaN() || !FMath::IsFinite(Radius) || Radius < 0.f) { return Indices; }
    for (int32 Index = 0; Index < States.Num(); ++Index)
    {
        if (FVector::DistSquared(States[Index].Position, Center) <= FMath::Square(double(Radius + GetFishCollisionRadius()))) { Indices.Add(Index); }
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

TArray<int32> ABoids3DSchoolActor::FindFishAlongSegment(FVector Start, FVector End, float Radius, float FishDeltaTime) const
{
    TArray<int32> Ids;
    if (Start.ContainsNaN() || End.ContainsNaN() || !FMath::IsFinite(Radius) || Radius < 0.f
        || !FMath::IsFinite(FishDeltaTime)) { return Ids; }
    const FVector Segment = End - Start;
    TArray<TPair<double, int32>> Hits;
    for (const FBoid3DState& State : States)
    {
        double Alpha = 0.;
        const FVector RelativeMotion = Segment - State.Velocity * FMath::Max(0.f, FishDeltaTime);
        if (ContactTime(Start - State.Position, RelativeMotion, Radius + GetFishCollisionRadius(), Alpha))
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
    ScatterFishAlongSegment(Center, Center, FindFishInSphere(Center, Radius), Direction, Strength, RecoveryTime);
}

TArray<int32> ABoids3DSchoolActor::ScatterFishAlongSegment(FVector Start, FVector End, const TArray<int32>& FishIds,
    FVector Direction, float Strength, float RecoveryTime)
{
    TArray<int32> Affected;
    if (Start.ContainsNaN() || End.ContainsNaN() || Direction.ContainsNaN() || !FMath::IsFinite(Strength)
        || !FMath::IsFinite(RecoveryTime) || Strength <= 0.f || RecoveryTime <= 0.f) { return Affected; }
    const TSet<int32> Candidates(FishIds);
    const FVector Forward = Direction.GetSafeNormal(SMALL_NUMBER, FVector::ForwardVector);
    const FVector Right = FVector::CrossProduct(FVector::UpVector, Forward).GetSafeNormal(SMALL_NUMBER, FVector::RightVector);
    const FVector Up = FVector::CrossProduct(Forward, Right).GetSafeNormal(SMALL_NUMBER, FVector::UpVector);
    for (FBoid3DState& State : States)
    {
        if (!Candidates.Contains(State.Id)) { continue; }
        const FVector Closest = FMath::ClosestPointOnSegment(State.Position, Start, End);
        const FVector Offset = State.Position - Closest;
        const double Side = FVector::DotProduct(Offset, Right);
        const double Sign = FMath::Abs(Side) < GetFishCollisionRadius() * 0.2
            ? ((State.Id & 1) ? 1. : -1.) : FMath::Sign(Side);
        const double Lift = FMath::Clamp(FVector::DotProduct(Offset, Up) / (GetFishCollisionRadius() * 3.), -0.22, 0.22);
        const FVector Away = (Right * Sign + Up * Lift + Forward * 0.15).GetSafeNormal();
        const FVector Impulse = (Away * Strength * GetScatterMultiplier()).GetClampedToMaxSize(800.);
        const FVector Previous = State.EnemyVelocity;
        if (Previous.IsNearlyZero()) { State.SwimForward = State.Forward; }
        State.EnemyVelocity = (Previous + Impulse).GetClampedToMaxSize(800.);
        State.Velocity += State.EnemyVelocity - Previous;
        State.FollowState = EFishFollowState::Following;
        State.OutOfRangeTime = 0.;
        State.bEnemyRejoining = true;
        State.EnemyDisruptionDuration = RecoveryTime;
        State.EnemyDisruptionTime = State.EnemyDisruptionDuration;
        Affected.Add(State.Id);
    }
    return Affected;
}

void ABoids3DSchoolActor::ResolveEnemyContacts()
{
    if (!GetWorld()) { return; }
    if (!States.ContainsByPredicate([](const FBoid3DState& State)
        { return State.EnemyDisruptionTime > 0. || State.EnemyVelocity.SizeSquared() >= 100.; })) { return; }
    const double Diameter = GetFishCollisionRadius() * 2. + FMath::Max(0.1f, Environment.SkinWidth);
    FCollisionQueryParams Params(SCENE_QUERY_STAT(FishEnemySeparation), false, this);
    if (IsValid(Leader)) { Params.AddIgnoredActor(Leader); }
    for (int32 Pass = 0; Pass < 2; ++Pass)
    {
        for (int32 A = 0; A < States.Num(); ++A)
        {
            for (int32 B = A + 1; B < States.Num(); ++B)
            {
                auto& First = States[A];
                auto& Second = States[B];
                if (First.EnemyDisruptionTime <= 0. && Second.EnemyDisruptionTime <= 0.
                    && First.EnemyVelocity.SizeSquared() < 100. && Second.EnemyVelocity.SizeSquared() < 100.) { continue; }
                const FVector Delta = First.Position - Second.Position;
                const double Distance = Delta.Size();
                if (Distance >= Diameter) { continue; }
                const FVector Normal = Delta.GetSafeNormal(SMALL_NUMBER, ((First.Id ^ Second.Id) & 1) ? FVector::RightVector : FVector::UpVector);
                const FVector Correction = Normal * ((Diameter - Distance) * 0.5 + 0.1);
                const auto FirstMove = FishBoids3DEnvironment::Move(*GetWorld(), First.Position, First.Position + Correction,
                    First.Velocity, Environment, Params);
                const auto SecondMove = FishBoids3DEnvironment::Move(*GetWorld(), Second.Position, Second.Position - Correction,
                    Second.Velocity, Environment, Params);
                First.Position = FirstMove.Position;
                Second.Position = SecondMove.Position;
                const double Closing = FVector::DotProduct(First.EnemyVelocity - Second.EnemyVelocity, Normal);
                if (Closing < 0.)
                {
                    if (First.EnemyVelocity.IsNearlyZero()) { First.SwimForward = First.Forward; }
                    if (Second.EnemyVelocity.IsNearlyZero()) { Second.SwimForward = Second.Forward; }
                    const FVector Transfer = Normal * FMath::Min(-Closing * 0.5, 180.);
                    First.EnemyVelocity += Transfer;
                    Second.EnemyVelocity -= Transfer;
                    First.Velocity += Transfer;
                    Second.Velocity -= Transfer;
                }
                First.bEnemyRejoining = Second.bEnemyRejoining = true;
            }
        }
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
    for (auto& State : States)
    {
        State.Velocity -= State.EnemyVelocity;
        State.EnemyVelocity = FVector::ZeroVector;
        State.SwimForward = State.Forward;
        State.EnemyDisruptionTime = State.EnemyDisruptionDuration = 0.;
        State.bEnemyRejoining = false;
    }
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
