#include "FishEnemyActors.h"
#include "NiagaraComponent.h"
#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Components/InputComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/Engine.h"
#include "Engine/LatentActionManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "UObject/ConstructorHelpers.h"

AFishEnemyActor::AFishEnemyActor()
{
    PrimaryActorTick.bCanEverTick = true;
    Body = CreateDefaultSubobject<USphereComponent>(TEXT("EnemyBody"));
    SetRootComponent(Body);
    Body->InitSphereRadius(45.f);
    Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Body->SetCanEverAffectNavigation(false);
    CaptureCollider = CreateDefaultSubobject<USphereComponent>(TEXT("CaptureCollider"));
    CaptureCollider->SetupAttachment(Body);
    ImpactCollider = CreateDefaultSubobject<USphereComponent>(TEXT("ImpactCollider"));
    ImpactCollider->SetupAttachment(Body);
    for (auto* Collider : { CaptureCollider.Get(), ImpactCollider.Get() })
    {
        Collider->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Collider->SetCollisionResponseToAllChannels(ECR_Ignore);
        Collider->SetGenerateOverlapEvents(false);
        Collider->SetCanEverAffectNavigation(false);
    }
    VisualMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("EnemyFishVisual"));
    VisualMesh->SetupAttachment(Body);
    VisualMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    VisualMesh->SetCanEverAffectNavigation(false);
    WaterEffects = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("EnemyWaterEffects"));
    CapturedFishVisuals = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("CapturedFishVisuals"));
    LocalDistortion = CreateDefaultSubobject<UNiagaraComponent>(TEXT("EnemyDistortion"));
    LocalDistortion->SetupAttachment(Body);
    LocalDistortion->SetAutoActivate(false);
    LocalDistortion->SetAutoDestroy(false);
    LocalDistortion->SetCastShadow(false);
    for (auto* Effect : { WaterEffects.Get(), CapturedFishVisuals.Get() })
    {
        Effect->SetupAttachment(Body);
        Effect->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Effect->SetCanEverAffectNavigation(false);
        Effect->SetCastShadow(false);
    }
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    if (Sphere.Succeeded()) { WaterEffects->SetStaticMesh(Sphere.Object); }
}

AFishSmallEnemy::AFishSmallEnemy() {}

AFishChargeEnemy::AFishChargeEnemy()
{
    Kind = EFishEnemyKind::Charge;
    VisualSize = 3.f;
    WarningTime = 0.75f;
    CooldownTime = 4.f;
    AttackDuration = 1.5f;
    DetectionRadius = 1800.f;
    AttackSpeed = 1400.f;
    AttackRadius = 220.f;
    ScatterRadius = 360.f;
    MinFishPerAttack = 3;
    MaxFishPerAttack = 5;
    Body->SetSphereRadius(80.f);
}

AFishSuctionEnemy::AFishSuctionEnemy()
{
    Kind = EFishEnemyKind::Suction;
    VisualSize = 6.f;
    WarningTime = 1.f;
    CooldownTime = 6.f;
    AttackDuration = 2.f;
    DetectionRadius = 1900.f;
    AttackSpeed = 0.f;
    AttackRadius = 170.f;
    MinFishPerAttack = MaxFishPerAttack = 9;
    Body->SetSphereRadius(140.f);
}

void AFishEnemyActor::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    if (EnemyMesh) { VisualMesh->SetStaticMesh(EnemyMesh); }
    FTransform MeshTransform = MeshReferenceTransform;
    MeshTransform.SetScale3D(MeshReferenceTransform.GetScale3D() * VisualSize);
    MeshTransform.SetTranslation(MeshReferenceTransform.GetTranslation() * VisualSize);
    VisualMesh->SetRelativeTransform(MeshTransform);
    for (int32 Index = 0; Index < EnemyMaterials.Num(); ++Index) { VisualMesh->SetMaterial(Index, EnemyMaterials[Index]); }
    if (VisualMesh->GetStaticMesh())
    {
        const FBoxSphereBounds Bounds = VisualMesh->CalcBounds(VisualMesh->GetRelativeTransform());
        MouthOffset = FMath::Max(100.f, float(Bounds.Origin.X + Bounds.BoxExtent.X * 0.8));
    }
    CaptureCollider->SetSphereRadius(FMath::Max(1.f, AttackRadius));
    CaptureCollider->SetRelativeLocation(FVector(MouthOffset * (Kind == EFishEnemyKind::Suction ? 1. : 0.35), 0., 0.));
    ImpactCollider->SetSphereRadius(FMath::Max(Body->GetUnscaledSphereRadius(), ScatterRadius));
}

bool AFishEnemyActor::ResolveSchool()
{
    if (!IsValid(School))
    {
        for (TActorIterator<ABoids3DSchoolActor> It(GetWorld()); It; ++It) { School = *It; break; }
    }
    return IsValid(School) && IsValid(School->Leader);
}

void AFishEnemyActor::BeginPlay()
{
    Super::BeginPlay();
    HomeTransform = GetActorTransform();
    bHasHome = true;
    Random.Initialize(RandomSeed);
    if (ResolveSchool())
    {
        InitializeEffects();
        School->AddTickPrerequisiteActor(this);
        School->Leader->AddTickPrerequisiteActor(this);
    }
}

bool AFishEnemyActor::IsAllowed() const
{
    return bAttacksEnabled && IsValid(School) && IsValid(School->Leader)
        && !School->Leader->IsDead()
        && (!IsValid(TestArea) || TestArea->IsTestActive());
}

bool AFishEnemyActor::FindTarget(FVector& OutTarget) const
{
    if (!IsValid(School) || !IsValid(School->Leader) || School->Leader->IsDead()) { return false; }
    const TArray<int32> Nearby = School->FindFishInSphere(GetActorLocation(), DetectionRadius);
    if (!Nearby.IsEmpty())
    {
        if (Kind == EFishEnemyKind::Charge)
        {
            FVector Center = FVector::ZeroVector;
            int32 Count = 0;
            for (int32 Index = 0; Index < FMath::Min(12, Nearby.Num()); ++Index)
            {
                for (const auto& State : School->GetStates())
                {
                    if (State.Id == Nearby[Index]) { Center += State.Position; ++Count; break; }
                }
            }
            if (Count > 0) { OutTarget = Center / Count; return true; }
        }
        for (const auto& State : School->GetStates())
        {
            if (State.Id == Nearby[0]) { OutTarget = State.Position; return true; }
        }
    }
    if (IsValid(School->Leader) && FVector::DistSquared(GetActorLocation(), School->Leader->GetActorLocation()) <= FMath::Square(double(DetectionRadius)))
    {
        OutTarget = School->Leader->GetActorLocation();
        return true;
    }
    return false;
}

// [首领捕食] 沿捕食球的实际移动段进行相对运动 CCD，避免冲刺穿过独行首领却漏判。
bool AFishEnemyActor::TryKillLeaderAlongSegment(FVector Start, FVector End, float Radius, float LeaderDeltaTime)
{
    if (!bCanKillLeaderThisAttack || !IsAllowed()) { return false; }
    if (School->GetFollowerCount() > 0)
    {
        bCanKillLeaderThisAttack = false;
        return false;
    }
    if (Kind == EFishEnemyKind::Small && bSpeedEvaded) { return false; }
    const auto* LeaderBody = School->Leader->Body.Get();
    if (!IsValid(LeaderBody) || Start.ContainsNaN() || End.ContainsNaN()
        || !FMath::IsFinite(Radius) || Radius < 0.f || !FMath::IsFinite(LeaderDeltaTime)) { return false; }

    const FVector LeaderCenter = LeaderBody->GetComponentLocation();
    const FVector LeaderVelocity = School->Leader->GetVelocity();
    if (LeaderCenter.ContainsNaN() || LeaderVelocity.ContainsNaN()) { return false; }
    const double CombinedRadius = double(Radius) + LeaderBody->GetScaledSphereRadius();
    const FVector RelativeStart = Start - LeaderCenter;
    const FVector RelativeMotion = End - Start - LeaderVelocity * FMath::Max(0.f, LeaderDeltaTime);
    const double C = RelativeStart.SizeSquared() - CombinedRadius * CombinedRadius;
    if (C > 0.)
    {
        // 与 FishSchoolCombat 的成员扫掠采用同一个球体接触时间方程。
        const double A = RelativeMotion.SizeSquared();
        const double B = FVector::DotProduct(RelativeStart, RelativeMotion);
        if (A < SMALL_NUMBER || B >= 0.) { return false; }
        const double Discriminant = B * B - A * C;
        if (Discriminant < 0.) { return false; }
        const double ContactTime = (-B - FMath::Sqrt(Discriminant)) / A;
        if (ContactTime < 0. || ContactTime > 1.) { return false; }
    }
    return School->Leader->KillByEnemy(this);
}

bool AFishEnemyActor::RequestAttack()
{
    if (!ResolveSchool() || !IsAllowed() || Phase != EFishEnemyPhase::Idle || !FindTarget(LockedTarget)) { return false; }
    if (Kind == EFishEnemyKind::Suction && FVector::Dist(GetMouthPosition(), LockedTarget) > SuctionRadius) { return false; }
    bCanKillLeaderThisAttack = School->GetFollowerCount() == 0;
    Phase = EFishEnemyPhase::Warning;
    PhaseElapsed = 0.f;
    ContactElapsed = -1.f;
    return true;
}

void AFishEnemyActor::BeginStrike()
{
    Phase = EFishEnemyPhase::Attacking;
    PhaseElapsed = 0.f;
    CapturedThisAttack = 0;
    bScattered = false;
    bSpeedEvaded = false;
    HitFish.Reset();
    ScatteredFish.Reset();
    ++AttackCount;
    const int32 Minimum = FMath::Max(1, FMath::Min(MinFishPerAttack, MaxFishPerAttack));
    const int32 Maximum = FMath::Max(Minimum, MaxFishPerAttack);
    CaptureLimit = FMath::Clamp(FMath::CeilToInt(Random.RandRange(Minimum, Maximum) * School->GetPredationLossMultiplier()), 0, 512);
    if (Kind == EFishEnemyKind::Small) { CaptureLimit = 1; }
    StrikeDirection = (LockedTarget - GetActorLocation()).GetSafeNormal(SMALL_NUMBER, GetActorForwardVector());
    SetActorRotation(StrikeDirection.Rotation());
}

void AFishEnemyActor::ClearForces()
{
    if (IsValid(School))
    {
        School->ClearSuctionSource(this);
        if (IsValid(School->Leader)) { School->Leader->ClearEnemyAcceleration(this); }
    }
}

void AFishEnemyActor::FinishStrike()
{
    ClearForces();
    bCanKillLeaderThisAttack = false;
    Phase = EFishEnemyPhase::Cooldown;
    PhaseElapsed = 0.f;
}

FVector AFishEnemyActor::GetMouthPosition() const
{
    return GetActorLocation() + GetActorForwardVector() * MouthOffset;
}

FVector AFishEnemyActor::MoveEnemy(FVector DesiredPosition)
{
    if (IsValid(School))
    {
        auto Bounds = School->Environment;
        Bounds.Radius = Body->GetScaledSphereRadius();
        DesiredPosition = FishBoids3DEnvironment::CenterBounds(Bounds).GetClosestPointTo(DesiredPosition);
    }
    FCollisionQueryParams Params(SCENE_QUERY_STAT(FishEnemyMovement), false, this);
    if (IsValid(School))
    {
        Params.AddIgnoredActor(School);
        Params.AddIgnoredActor(School->Leader);
    }
    FHitResult Hit;
    if (GetWorld()->SweepSingleByChannel(Hit, GetActorLocation(), DesiredPosition, FQuat::Identity, ECC_WorldStatic,
        FCollisionShape::MakeSphere(Body->GetScaledSphereRadius()), Params))
    {
        DesiredPosition = Hit.Location;
    }
    SetActorLocation(DesiredPosition, false);
    return GetActorLocation();
}

void AFishEnemyActor::StepEnemy(float Step)
{
    if (!IsAllowed()) { ClearForces(); return; }
    // [首领捕食] 本次攻击期间只要出现过成员，就始终保护首领直到下一次新攻击。
    if (School->GetFollowerCount() > 0) { bCanKillLeaderThisAttack = false; }
    if (Phase == EFishEnemyPhase::Idle)
    {
        if (Kind == EFishEnemyKind::Suction && FindTarget(LockedTarget))
        {
            const FVector Toward = (LockedTarget - GetActorLocation()).GetSafeNormal();
            SetActorRotation(FMath::RInterpConstantTo(GetActorRotation(), Toward.Rotation(), Step, 45.f));
            MoveEnemy(GetActorLocation() + Toward * ApproachSpeed * Step);
        }
        RequestAttack();
        return;
    }
    PhaseElapsed += Step;
    if (Phase == EFishEnemyPhase::Warning)
    {
        FVector Target;
        if (FindTarget(Target)) { LockedTarget = Target; }
        if (PhaseElapsed >= FMath::Max(0.05f, WarningTime)) { BeginStrike(); }
        return;
    }
    if (Phase == EFishEnemyPhase::Cooldown)
    {
        bool bReadyToAttackAgain = true;
        if (Kind != EFishEnemyKind::Suction)
        {
            const FVector Home = HomeTransform.GetLocation();
            const FVector ReturnDirection = (Home - GetActorLocation()).GetSafeNormal();
            MoveEnemy(FMath::VInterpConstantTo(GetActorLocation(), Home, Step, 500.f));
            if (Kind == EFishEnemyKind::Small)
            {
                // [攻击收尾] 教学可能把伏击鱼带离出生点；冷却到时也必须先归位，不能在鱼群中连环出击。
                bReadyToAttackAgain = GetActorLocation().Equals(Home, 1.);
                if (!ReturnDirection.IsNearlyZero())
                {
                    SetActorRotation(FMath::RInterpConstantTo(GetActorRotation(), ReturnDirection.Rotation(), Step, 360.f));
                }
            }
        }
        if (bReadyToAttackAgain && PhaseElapsed >= FMath::Max(0.1f, CooldownTime))
        {
            Phase = EFishEnemyPhase::Idle;
            PhaseElapsed = 0.f;
        }
        return;
    }
    if (Kind == EFishEnemyKind::Suction)
    {
        const FVector Mouth = GetMouthPosition();
        School->SetSuctionSource(this, Mouth, SuctionRadius, SuctionAcceleration);
        School->Leader->SetEnemyAcceleration(this, ABoids3DSchoolActor::CalculateSuction(School->Leader->GetActorLocation(),
            Mouth, SuctionRadius, SuctionAcceleration * School->GetScatterMultiplier()));
        const int32 Captured = CaptureFish(School->FindFishInSphere(Mouth, CaptureCollider->GetScaledSphereRadius()), CaptureLimit - CapturedThisAttack);
        CapturedThisAttack += Captured;
        if (Captured > 0) { bCanKillLeaderThisAttack = false; }
        // 吸力大范围只负责拉扯；真正进入嘴部捕食球才允许吞掉独行首领。
        if (TryKillLeaderAlongSegment(Mouth, Mouth, CaptureCollider->GetScaledSphereRadius(), Step))
        {
            FinishStrike();
            return;
        }
        if ((CapturedThisAttack >= CaptureLimit && PhaseElapsed >= 0.6f) || PhaseElapsed >= AttackDuration) { FinishStrike(); }
        return;
    }
    const FVector Start = GetActorLocation();
    const FVector CaptureStart = CaptureCollider->GetComponentLocation();
    const FVector End = Start + StrikeDirection * AttackSpeed * Step;
    const FVector Moved = MoveEnemy(End);
    // [鱼群保护] 只有真正存在跟随鱼时才能获得高速免捕食；独行首领依靠走位避开命中。
    if (Kind == EFishEnemyKind::Small && School->GetFollowerCount() > 0
        && School->GetSchoolSpeed() >= EscapeSpeedThreshold) { bSpeedEvaded = true; }
    TArray<int32> Hits = School->FindFishAlongSegment(CaptureStart, CaptureCollider->GetComponentLocation(),
        CaptureCollider->GetScaledSphereRadius(), Step);
    Hits.RemoveAll([this](int32 Id) { return HitFish.Contains(Id); });
    if (!Hits.IsEmpty())
    {
        for (int32 Id : Hits) { HitFish.Add(Id); }
        if (!bSpeedEvaded)
        {
            const int32 Captured = CaptureFish(Hits, CaptureLimit - CapturedThisAttack);
            CapturedThisAttack += Captured;
            if (Captured > 0) { bCanKillLeaderThisAttack = false; }
        }
        if (Kind == EFishEnemyKind::Small) { FinishStrike(); return; }
        if (Kind == EFishEnemyKind::Charge && ContactElapsed < 0.f)
        {
            ContactElapsed = 0.f;
            PendingImpactStart = Start;
        }
    }
    // 没有成员时 Hits 必然为空，因此首领命中检测独立于成员捕食与击散分支。
    if (TryKillLeaderAlongSegment(CaptureStart, CaptureCollider->GetComponentLocation(),
        CaptureCollider->GetScaledSphereRadius(), Step))
    {
        FinishStrike();
        return;
    }
    if (Kind == EFishEnemyKind::Charge && ContactElapsed >= 0.f)
    {
        ContactElapsed += Step;
        if (ContactElapsed >= 0.1f || CapturedThisAttack >= CaptureLimit || !Moved.Equals(End, 1.))
        {
            const FVector SweepStart = bScattered ? Start : PendingImpactStart;
            TArray<int32> ImpactHits = School->FindFishAlongSegment(SweepStart, Moved,
                ImpactCollider->GetScaledSphereRadius(), Step);
            ImpactHits.RemoveAll([this](int32 Id) { return ScatteredFish.Contains(Id); });
            const auto Affected = School->ScatterFishAlongSegment(SweepStart, Moved, ImpactHits,
                StrikeDirection, ScatterStrength, RecoveryTime);
            for (int32 Id : Affected) { ScatteredFish.Add(Id); }
            if (!Affected.IsEmpty() && !bScattered)
            {
                ImpactOrigin = Moved;
                ImpactDirection = StrikeDirection;
                ImpactAge = 0.f;
            }
            bScattered = true;
        }
    }
    if (PhaseElapsed >= AttackDuration || !Moved.Equals(End, 1.)) { FinishStrike(); }
}

void AFishEnemyActor::DrawTelegraphs() const
{
    if (!bShowAttackTelegraphs || !IsAllowed() || !School->bDrawCollision || (Phase != EFishEnemyPhase::Warning && Phase != EFishEnemyPhase::Attacking)) { return; }
    const FColor Color = Phase == EFishEnemyPhase::Warning ? FColor::Yellow : FColor::Red;
    if (Kind == EFishEnemyKind::Suction)
    {
        DrawDebugCircle(GetWorld(), GetMouthPosition(), SuctionRadius, 64, Color, false, 0.f, 0, 4.f, FVector::ForwardVector, FVector::RightVector, false);
        DrawDebugSphere(GetWorld(), GetMouthPosition(), AttackRadius, 16, FColor::Red, false, 0.f, 0, 3.f);
    }
    else
    {
        const FVector Direction = Phase == EFishEnemyPhase::Warning
            ? (LockedTarget - GetActorLocation()).GetSafeNormal() : StrikeDirection;
        DrawDebugDirectionalArrow(GetWorld(), GetActorLocation(), GetActorLocation() + Direction * AttackSpeed * AttackDuration,
            120.f, Color, false, 0.f, 0, 5.f);
    }
    if (School->bDrawCollision)
    {
        DrawDebugSphere(GetWorld(), CaptureCollider->GetComponentLocation(), CaptureCollider->GetScaledSphereRadius(), 20, FColor::Red);
        if (Kind == EFishEnemyKind::Charge)
        {
            DrawDebugSphere(GetWorld(), ImpactCollider->GetComponentLocation(), ImpactCollider->GetScaledSphereRadius(), 20, FColor::Orange);
        }
    }
}

void AFishEnemyActor::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!ResolveSchool() || !FMath::IsFinite(DeltaSeconds) || DeltaSeconds <= 0.f) { return; }
    TickAccumulator = FMath::Min(TickAccumulator + DeltaSeconds, 8. / 60.);
    while (TickAccumulator >= 1. / 60. - 1.e-9)
    {
        StepEnemy(1.f / 60.f);
        TickAccumulator -= 1. / 60.;
    }
    DrawTelegraphs();
    UpdateEffects(DeltaSeconds);
}

void AFishEnemyActor::ResetEnemy()
{
    ResetPresentation();
    ClearForces();
    Phase = EFishEnemyPhase::Idle;
    PhaseElapsed = 0.f;
    ContactElapsed = -1.f;
    TickAccumulator = 0.;
    CapturedThisAttack = AttackCount = CaptureLimit = 0;
    bCanKillLeaderThisAttack = false;
    bSpeedEvaded = bScattered = false;
    HitFish.Reset();
    ScatteredFish.Reset();
    CaptureVisuals.Reset();
    WaterEffects->ClearInstances();
    CapturedFishVisuals->ClearInstances();
    ImpactAge = 1.f;
    Random.Initialize(RandomSeed);
    if (bHasHome) { SetActorTransform(HomeTransform); }
}

void AFishEnemyActor::SetAttacksEnabled(bool bEnabled)
{
    if (bAttacksEnabled != bEnabled) { ResetEnemy(); }
    bAttacksEnabled = bEnabled;
    if (!bEnabled) { ClearForces(); }
}

void AFishEnemyActor::EndPlay(const EEndPlayReason::Type Reason)
{
    ClearForces();
    if (IsValid(School))
    {
        School->RemoveTickPrerequisiteActor(this);
        if (IsValid(School->Leader)) { School->Leader->RemoveTickPrerequisiteActor(this); }
    }
    Super::EndPlay(Reason);
}

AFishEnemyTestArea::AFishEnemyTestArea()
{
    PrimaryActorTick.bCanEverTick = true;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("TestSectionRoot")));
}

void AFishEnemyTestArea::BeginPlay()
{
    Super::BeginPlay();
    for (AFishEnemyActor* Enemy : Enemies) { if (IsValid(Enemy)) { Enemy->TestArea = this; Enemy->SetAttacksEnabled(false); } }
    EnsureTestInput();
}

void AFishEnemyTestArea::EnsureTestInput()
{
    if (!bEnableTestControls)
    {
        if (InputPlayer.IsValid()) { DisableInput(InputPlayer.Get()); }
        InputPlayer.Reset();
        return;
    }
    auto* Player = UGameplayStatics::GetPlayerController(this, 0);
    if (!IsValid(Player)) { return; }
    if (InputPlayer.Get() != Player || !InputComponent || !Player->IsInputComponentInStack(InputComponent))
    {
        if (InputPlayer.IsValid() && InputPlayer.Get() != Player) { DisableInput(InputPlayer.Get()); }
        InputPriority = 10;
        EnableInput(Player);
        InputPlayer = Player;
    }
    if (InputComponent && !bTestInputBound)
    {
        InputComponent->BindKey(EKeys::T, IE_Pressed, this, &AFishEnemyTestArea::ToggleTest);
        InputComponent->BindKey(EKeys::Y, IE_Pressed, this, &AFishEnemyTestArea::ResetTest);
        InputComponent->BindKey(EKeys::LeftShift, IE_Pressed, this, &AFishEnemyTestArea::BoostPressed);
        InputComponent->BindKey(EKeys::LeftShift, IE_Released, this, &AFishEnemyTestArea::BoostReleased);
        bTestInputBound = true;
    }
}

FVector AFishEnemyTestArea::GetLaneCenter(int32 Index) const
{
    return GetActorLocation() + FVector((FMath::Clamp(Index, 0, 2) - 1) * LaneSpacing, 0., 650.);
}

bool AFishEnemyTestArea::CaptureMainState()
{
    for (TActorIterator<ABoids3DSchoolActor> It(GetWorld()); It; ++It) { School = *It; break; }
    if (!IsValid(School) || !IsValid(School->Leader)) { return false; }
    Leader = School->Leader;
    if (GetWorld()->GetLatentActionManager().GetNumActionsForObject(Leader) > 0) { return false; }
    SavedSchool = School->CaptureEnemyTestSnapshot();
    SavedLeaderTransform = Leader->GetActorTransform();
    SavedVelocity = Leader->ActualVelocity;
    SavedDirection = Leader->DesiredDirection;
    SavedPitch = Leader->PitchInput;
    SavedCruiseSpeed = Leader->CruiseSpeed;
    SavedEffectiveSpeed = Leader->EffectiveCruiseSpeed;
    SavedSpeedMultiplier = Leader->RequestedFormationSpeedMultiplier;
    SavedAccelerationMultiplier = Leader->RequestedFormationAccelerationMultiplier;
    SavedStrayDistance = School->StrayDistance;
    SavedRejoinDistance = School->RejoinDistance;
    return true;
}

void AFishEnemyTestArea::SelectEnemy(int32 Index)
{
    if (!Enemies.IsValidIndex(Index) || !IsValid(Enemies[Index])) { return; }
    if (!bTestActive)
    {
        if (!CaptureMainState()) { PendingTestIndex = Index; return; }
        bTestActive = true;
    }
    SelectedEnemy = Index;
    PendingTestIndex = INDEX_NONE;
    ResetTest();
}

void AFishEnemyTestArea::ResetTest()
{
    if (!bTestActive || !IsValid(School) || !IsValid(Leader)) { return; }
    for (AFishEnemyActor* Enemy : Enemies) { if (IsValid(Enemy)) { Enemy->SetAttacksEnabled(false); Enemy->ResetEnemy(); } }
    Leader->ClearEnemyEffects();
    Leader->CruiseSpeed = SavedCruiseSpeed;
    Leader->RequestedFormationSpeedMultiplier = Leader->RequestedFormationAccelerationMultiplier = 1.f;
    Leader->EffectiveCruiseSpeed = SavedCruiseSpeed;
    const FVector Spawn = GetLaneCenter(SelectedEnemy) - FVector(1100., 0., 0.);
    Leader->SetActorLocationAndRotation(Spawn, FRotator::ZeroRotator, false, nullptr, ETeleportType::TeleportPhysics);
    Leader->SetSteeringInput(FVector::ForwardVector, 0.);
    Leader->ActualVelocity = FVector(SavedCruiseSpeed, 0., 0.);
    School->StrayDistance = 6000.f;
    School->RejoinDistance = 5500.f;
    School->SetEnemyTestFollowers(TestFollowerCount, Spawn);
    for (AActor* Pickup : TestPickups) { if (IsValid(Pickup)) { Pickup->Destroy(); } }
    TestPickups.Reset();
    if (TestPickupClass)
    {
        for (int32 Index = 0; Index < 3; ++Index)
        {
            FActorSpawnParameters Params;
            Params.Owner = this;
            Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
            const FVector Position = GetLaneCenter(SelectedEnemy) + FVector(-300., 850. + Index * 160., -100.);
            if (AActor* Pickup = GetWorld()->SpawnActor<AActor>(TestPickupClass, Position, FRotator::ZeroRotator, Params))
            {
                Pickup->Tags.Add(TEXT("EnemyTestOnly"));
                TestPickups.Add(Pickup);
            }
        }
    }
    for (AFishEnemyActor* Enemy : Enemies) { if (IsValid(Enemy)) { Enemy->SetAttacksEnabled(true); } }
}

void AFishEnemyTestArea::LeaveTest()
{
    if (!bTestActive) { return; }
    for (AFishEnemyActor* Enemy : Enemies) { if (IsValid(Enemy)) { Enemy->SetAttacksEnabled(false); Enemy->ResetEnemy(); } }
    bTestActive = false;
    PendingTestIndex = INDEX_NONE;
    for (AActor* Pickup : TestPickups) { if (IsValid(Pickup)) { Pickup->Destroy(); } }
    TestPickups.Reset();
    if (IsValid(Leader))
    {
        Leader->ClearEnemyEffects();
        Leader->SetActorTransform(SavedLeaderTransform, false, nullptr, ETeleportType::TeleportPhysics);
        Leader->CruiseSpeed = SavedCruiseSpeed;
        Leader->ActualVelocity = SavedVelocity;
        Leader->DesiredDirection = SavedDirection;
        Leader->PitchInput = SavedPitch;
        Leader->EffectiveCruiseSpeed = SavedEffectiveSpeed;
        Leader->RequestedFormationSpeedMultiplier = SavedSpeedMultiplier;
        Leader->RequestedFormationAccelerationMultiplier = SavedAccelerationMultiplier;
    }
    if (IsValid(School))
    {
        School->StrayDistance = SavedStrayDistance;
        School->RejoinDistance = SavedRejoinDistance;
        School->RestoreEnemyTestSnapshot(SavedSchool);
    }
}

void AFishEnemyTestArea::ToggleTest() { if (bTestActive) { LeaveTest(); } else { SelectEnemy(SelectedEnemy); } }
void AFishEnemyTestArea::BoostPressed() { if (bTestActive && IsValid(Leader)) { Leader->CruiseSpeed = SavedCruiseSpeed * TestBoostMultiplier; } }
void AFishEnemyTestArea::BoostReleased() { if (bTestActive && IsValid(Leader)) { Leader->CruiseSpeed = SavedCruiseSpeed; } }

void AFishEnemyTestArea::ShowControls() const
{
    if (!GEngine || !bEnableTestControls) { return; }
    FString Message = TEXT("Enemy test section: T enter / return");
    if (bTestActive)
    {
        Message = FString::Printf(TEXT("Enemy test | Fish: %d | Approach enemies to trigger attacks | T return | Y reset | Shift boost"),
            IsValid(School) ? School->GetFollowerCount() : 0);
    }
    GEngine->AddOnScreenDebugMessage(9820131, 0.2f, bTestActive ? FColor::Cyan : FColor::Silver, Message);
}

void AFishEnemyTestArea::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    EnsureTestInput();
    if (PendingTestIndex != INDEX_NONE && !bTestActive) { SelectEnemy(PendingTestIndex); }
    ShowControls();
}

void AFishEnemyTestArea::EndPlay(const EEndPlayReason::Type Reason)
{
    DisableInput(InputPlayer.Get());
    if (GEngine) { GEngine->RemoveOnScreenDebugMessage(9820131); }
    Super::EndPlay(Reason);
}
