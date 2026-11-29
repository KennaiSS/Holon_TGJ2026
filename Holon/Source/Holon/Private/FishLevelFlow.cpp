#include "FishLevelFlow.h"
#include "FishEnemyActors.h"
#include "Camera/PlayerCameraManager.h"
#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Components/ArrowComponent.h"
#include "Components/BoxComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/SpringArmComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/PackageName.h"
#include "UObject/UnrealType.h"
#include "Widgets/SViewport.h"

namespace
{
    bool Invoke(UObject* Object, FName Name)
    {
        UFunction* Function = IsValid(Object) ? Object->FindFunction(Name) : nullptr;
        if (!Function || Function->ParmsSize != 0) { return false; }
        Object->ProcessEvent(Function, nullptr);
        return true;
    }

    AActor* FindFunctionActor(UWorld* World, FName Function)
    {
        for (TActorIterator<AActor> It(World); It; ++It)
        {
            const auto* Found = It->FindFunction(Function);
            if (Found && Found->ParmsSize == 0) { return *It; }
        }
        return nullptr;
    }

    ABoids3DSchoolActor* FindSchool(UWorld* World)
    {
        for (TActorIterator<ABoids3DSchoolActor> It(World); It; ++It) { return *It; }
        return nullptr;
    }

    bool ValidStartPosition(const AFishLevelStart& Start, const ABoids3DLeaderPawn& Leader, const ABoids3DSchoolActor& School)
    {
        auto Environment = Leader.Environment;
        Environment.Radius = Leader.Body->GetScaledSphereRadius();
        return FishBoids3DEnvironment::CenterBounds(Environment).IsInsideOrOn(Start.GetActorLocation())
            && FishBoids3DEnvironment::CenterBounds(School.Environment).IsInsideOrOn(Start.GetActorLocation());
    }

    // 去除 PIE 的临时地图前缀，保存可供 OpenLevel 使用的正式包名。
    FName WorldPackageName(const UWorld* World)
    {
        if (!World) { return NAME_None; }
        const FString Directory = FPackageName::GetLongPackagePath(World->GetOutermost()->GetName());
        return FName(*(Directory / UGameplayStatics::GetCurrentLevelName(World, true)));
    }

    // 允许派生的小鱼蓝图继续使用同一套已收集状态，不依赖实例显示名称。
    bool IsRecruitableFish(const AActor* Actor)
    {
        if (!IsValid(Actor)) { return false; }
        for (const UClass* Class = Actor->GetClass(); Class; Class = Class->GetSuperClass())
        {
            if (Class->GetFName() == TEXT("BP_RecruitableFish_C")) { return true; }
        }
        return false;
    }

    // 检查复活点确实位于水域内；当前世界还会检查是否埋进阻挡物。
    bool ValidateRespawnPosition(UWorld* World, const FTransform& Transform,
        const ABoids3DLeaderPawn& Leader, const ABoids3DSchoolActor& School, FString& Error)
    {
        const FVector Position = Transform.GetLocation();
        if (Transform.ContainsNaN() || !Leader.Body)
        {
            Error = TEXT("The respawn transform or leader collision is invalid.");
            return false;
        }
        auto Environment = Leader.Environment;
        Environment.Radius = Leader.Body->GetScaledSphereRadius();
        if (!FishBoids3DEnvironment::CenterBounds(Environment).IsInsideOrOn(Position)
            || !FishBoids3DEnvironment::CenterBounds(School.Environment).IsInsideOrOn(Position))
        {
            Error = TEXT("The respawn point is outside the leader or school water bounds.");
            return false;
        }
        if (World && World->IsGameWorld())
        {
            FCollisionQueryParams Query(SCENE_QUERY_STAT(FishCheckpointRespawn), false, &Leader);
            Query.AddIgnoredActor(&School);
            if (World->OverlapBlockingTestByChannel(Position, FQuat::Identity, ECC_Pawn,
                FCollisionShape::MakeSphere(Leader.Body->GetScaledSphereRadius()), Query))
            {
                Error = TEXT("The respawn point overlaps a blocking object.");
                return false;
            }
        }
        return true;
    }
}

AFishLevelStart::AFishLevelStart()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;
    StartDirection = CreateDefaultSubobject<UArrowComponent>(TEXT("StartDirection"));
    SetRootComponent(StartDirection);
    StartDirection->ArrowColor = FColor::Green;
    StartDirection->ArrowSize = 2.f;
    StartDirection->SetHiddenInGame(true);
    StartDirection->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

void AFishLevelStart::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (auto* Flow = UFishLevelFlowSubsystem::Get(this))
    {
        Flow->UpdateDeath(this);
        Flow->UpdateArrival(this);
    }
}

float AFishLevelStart::GetCameraFadeAmount() const
{
    const auto* Camera = UGameplayStatics::GetPlayerCameraManager(this, 0);
    return IsValid(Camera) ? Camera->FadeAmount : 0.f;
}

// 创建仅接收玩家重叠的检查点检测区和独立复活方向箭头。
AFishCheckpoint::AFishCheckpoint()
{
    PrimaryActorTick.bCanEverTick = false;
    CheckpointTrigger = CreateDefaultSubobject<UBoxComponent>(TEXT("CheckpointTrigger"));
    SetRootComponent(CheckpointTrigger);
    CheckpointTrigger->InitBoxExtent(FVector(220., 600., 800.));
    CheckpointTrigger->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    CheckpointTrigger->SetCollisionObjectType(ECC_WorldDynamic);
    CheckpointTrigger->SetCollisionResponseToAllChannels(ECR_Ignore);
    CheckpointTrigger->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
    CheckpointTrigger->SetGenerateOverlapEvents(true);
    CheckpointTrigger->ShapeColor = FColor::Cyan;
    CheckpointTrigger->OnComponentBeginOverlap.AddDynamic(this, &AFishCheckpoint::HandleOverlap);
    RespawnPoint = CreateDefaultSubobject<UArrowComponent>(TEXT("RespawnPoint"));
    RespawnPoint->SetupAttachment(CheckpointTrigger);
    RespawnPoint->ArrowColor = FColor::Cyan;
    RespawnPoint->ArrowSize = 2.f;
    RespawnPoint->SetHiddenInGame(true);
    RespawnPoint->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

// 重叠和蓝图手动测试共用同一个激活入口。
void AFishCheckpoint::HandleOverlap(UPrimitiveComponent*, AActor* OtherActor, UPrimitiveComponent*, int32, bool, const FHitResult&)
{
    Activate(OtherActor);
}

// 仅让当前受玩家控制且活着的首领激活检查点。
bool AFishCheckpoint::Activate(AActor* EnteringActor)
{
    LastError.Reset();
    auto* Leader = Cast<ABoids3DLeaderPawn>(EnteringActor);
    if (!bEnabled || !Leader || Leader->IsDead()) { return false; }
    auto* Flow = UFishLevelFlowSubsystem::Get(this);
    if (!Flow) { LastError = TEXT("The checkpoint requires a game-instance level flow."); return false; }
    const bool bActivated = Flow->ActivateCheckpoint(this, Leader);
    if (!bActivated) { LastError = Flow->LastDeathError; }
    else { OnCheckpointActivated(); }
    return bActivated;
}

// 箭头的缩放仅用于编辑器显示，不改变复活鱼的缩放。
FTransform AFishCheckpoint::GetRespawnTransform() const
{
    return FTransform(RespawnPoint->GetComponentRotation(), RespawnPoint->GetComponentLocation(), FVector::OneVector);
}

AFishLevelEnd::AFishLevelEnd()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;
    EndTrigger = CreateDefaultSubobject<UBoxComponent>(TEXT("EndTrigger"));
    SetRootComponent(EndTrigger);
    EndTrigger->InitBoxExtent(FVector(300., 600., 800.));
    EndTrigger->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    EndTrigger->SetCollisionObjectType(ECC_WorldDynamic);
    EndTrigger->SetCollisionResponseToAllChannels(ECR_Ignore);
    EndTrigger->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
    EndTrigger->SetGenerateOverlapEvents(true);
    EndTrigger->ShapeColor = FColor::Orange;
    EndTrigger->OnComponentBeginOverlap.AddDynamic(this, &AFishLevelEnd::HandleOverlap);
}

void AFishLevelEnd::BeginPlay()
{
    Super::BeginPlay();
    if (!IsValid(LegacyExit))
    {
        for (TActorIterator<AActor> It(GetWorld()); It; ++It)
        {
            if (It->GetClass()->GetName() == TEXT("BP_Stage01Exit_C")) { LegacyExit = *It; break; }
        }
    }
    if (IsValid(LegacyExit))
    {
        TInlineComponentArray<UBoxComponent*> Boxes(LegacyExit);
        for (auto* Box : Boxes) { Box->SetCollisionEnabled(ECollisionEnabled::NoCollision); }
        LegacyExit->SetActorTickEnabled(false);
    }
    if (bUseExistingEnding)
    {
        if (!IsValid(EndingFlow)) { EndingFlow = FindFunctionActor(GetWorld(), TEXT("StartEnding")); }
        if (IsValid(EndingFlow))
        {
            TInlineComponentArray<UBoxComponent*> Boxes(EndingFlow);
            for (auto* Box : Boxes)
            {
                if (Box->GetFName() == TEXT("EndingTrigger")) { Box->SetCollisionEnabled(ECollisionEnabled::NoCollision); }
            }
        }
    }
}

void AFishLevelEnd::HandleOverlap(UPrimitiveComponent*, AActor* OtherActor, UPrimitiveComponent*, int32, bool, const FHitResult&)
{
    RequestTransition(OtherActor);
}

bool AFishLevelEnd::RequestTransition(AActor* EnteringActor)
{
    auto* Leader = Cast<ABoids3DLeaderPawn>(EnteringActor);
    auto* Player = Leader ? Cast<APlayerController>(Leader->GetController()) : nullptr;
    if (!Leader || Leader->IsDead() || !Player || Player->GetPawn() != Leader || bTransitionStarted) { return false; }
    auto* Flow = UFishLevelFlowSubsystem::Get(this);
    return Flow && Flow->BeginTransition(this, Leader);
}

void AFishLevelEnd::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (auto* Flow = UFishLevelFlowSubsystem::Get(this)) { Flow->UpdateDeparture(this); }
}

UFishLevelFlowSubsystem* UFishLevelFlowSubsystem::Get(const UObject* Context)
{
    UWorld* World = Context ? Context->GetWorld() : nullptr;
    UGameInstance* Instance = World ? World->GetGameInstance() : nullptr;
    return Instance ? Instance->GetSubsystem<UFishLevelFlowSubsystem>() : nullptr;
}

bool UFishLevelFlowSubsystem::IsDestination(const UWorld* World) const
{
    return bPendingTravel && World && WorldPackageName(World) == FName(*DestinationPackage);
}

void UFishLevelFlowSubsystem::SetFade(UWorld* World, float Amount) const
{
    if (auto* Camera = UGameplayStatics::GetPlayerCameraManager(World, 0))
    {
        Camera->SetManualCameraFade(Amount, FLinearColor::Black, false);
    }
}

void UFishLevelFlowSubsystem::LockPlayer(APlayerController* Player)
{
    if (!IsValid(Player) || LockedPlayer == Player) { return; }
    LockedPlayer = Player;
    bSavedCursor = Player->bShowMouseCursor;
    Player->SetIgnoreMoveInput(true);
    Player->SetIgnoreLookInput(true);
    Player->SetInputMode(FInputModeUIOnly());
    Player->bShowMouseCursor = false;
}

void UFishLevelFlowSubsystem::PrepareArrival(APlayerController* Player)
{
    if (!Player || !IsDestination(Player->GetWorld())) { return; }
    FrozenActors.Reset();
    LockedPlayer.Reset();
    SetFade(Player->GetWorld(), 1.f);
    LockPlayer(Player);
}

void UFishLevelFlowSubsystem::FreezeGameplay(UWorld* World)
{
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        if (It->IsA<ABoids3DLeaderPawn>() || It->IsA<ABoids3DSchoolActor>() || It->IsA<AFishEnemyActor>() || It->IsA<AFishEnemyTestArea>())
        {
            FrozenActors.Emplace(*It, It->IsActorTickEnabled());
            It->SetActorTickEnabled(false);
        }
    }
    LockPlayer(UGameplayStatics::GetPlayerController(World, 0));
}

void UFishLevelFlowSubsystem::RestoreGameplay()
{
    for (const auto& State : FrozenActors)
    {
        if (State.Key.IsValid()) { State.Key->SetActorTickEnabled(State.Value); }
    }
    FrozenActors.Reset();
    if (auto* Player = LockedPlayer.Get())
    {
        Player->SetIgnoreMoveInput(false);
        Player->SetIgnoreLookInput(false);
        FInputModeGameAndUI Mode;
        if (auto* Viewport = Player->GetWorld()->GetGameViewport()) { Mode.SetWidgetToFocus(Viewport->GetGameViewportWidget()); }
        Mode.SetHideCursorDuringCapture(false);
        Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
        Player->SetInputMode(Mode);
        Player->bShowMouseCursor = bSavedCursor;
    }
    LockedPlayer.Reset();
}

void UFishLevelFlowSubsystem::InitializeLevel(UWorld* World)
{
    if (!World || InitializedWorld == World) { return; }
    InitializedWorld = World;
    bSpecialArrivalPresentationAvailable = false;
    const bool bArriving = IsDestination(World);
    const bool bRespawning = bArriving && bPendingCheckpointRespawn;
    if (!bArriving && TransitionWorld != World)
    {
        bPendingTravel = bTransitioning = bArrivalActive = false;
        bDeathDepartureActive = bPendingCheckpointRespawn = bPendingSpecialDeath = false;
        DeathDriver.Reset();
        CurrentStart.Reset();
        FrozenActors.Reset();
        LockedPlayer.Reset();
    }
    AFishLevelStart* Start = nullptr;
    const FName WantedID = bArriving ? ArrivalStartID : FName(TEXT("Main"));
    for (TActorIterator<AFishLevelStart> It(World); It; ++It)
    {
        if (It->bEnabled && It->StartID == WantedID) { Start = *It; break; }
    }
    if (!Start)
    {
        if (bArriving) { AbortArrival(World, nullptr, TEXT("The destination level has no enabled start with the requested Start ID.")); }
        return;
    }
    CurrentStart = Start;
    if (!bArriving && Start->bResetDeathProgressOnEntry)
    {
        bSpecialDeathUsed = false;
        bHasCheckpoint = false;
        Checkpoint = FFishCheckpointSave();
    }
    auto* Player = UGameplayStatics::GetPlayerController(World, 0);
    auto* Leader = Player ? Cast<ABoids3DLeaderPawn>(Player->GetPawn()) : nullptr;
    auto* School = FindSchool(World);
    if (!Leader || !School)
    {
        Start->LastError = TEXT("Level start requires a controlled fish leader and school, inside both water bounds.");
        if (bArriving) { AbortArrival(World, Start, Start->LastError); }
        return;
    }
    if (bRespawning && (!bHasCheckpoint || Checkpoint.LevelPackage != WorldPackageName(World)))
    {
        AbortArrival(World, Start, TEXT("The saved checkpoint no longer belongs to this level."));
        return;
    }
    const FTransform SpawnTransform = bRespawning ? Checkpoint.RespawnTransform : Start->GetActorTransform();
    FString SpawnError;
    if (!ValidateRespawnPosition(World, SpawnTransform, *Leader, *School, SpawnError))
    {
        Start->LastError = SpawnError;
        if (bArriving) { AbortArrival(World, Start, SpawnError); }
        return;
    }
    CaptureOriginalRecruitables(World);
    if (bRespawning) { RemoveCheckpointCollectedRecruitables(World); }
    if (bArriving) { FreezeGameplay(World); SetFade(World, 1.f); }
    Leader->SetLevelStart(SpawnTransform);
    School->Leader = Leader;
    if (bArriving) { School->FishCount = CarriedCount; }
    School->ResetSchool();
    if (bArriving) { School->SetFormation(CarriedFormation); }
    if (!bRespawning) { CaptureCheckpoint(World, SpawnTransform, Start->StartID, *School); }
    Start->bSpawnInitialized = true;
    Start->LastError.Reset();
    LastDeathError.Reset();
    if (bArriving)
    {
        if (bPendingSpecialDeath)
        {
            bSpecialDeathUsed = true;
            bSpecialArrivalPresentationAvailable = true;
        }
        bPendingSpecialDeath = false;
        bDeathDepartureActive = false;
        DeathDriver.Reset();
        TransitionWorld = World;
        bArrivalActive = true;
        bArrivalBlackFrame = true;
        Start->SetActorTickEnabled(true);
    }
}

// Hand this arrival to the destination's Blueprint once; restore the native lock
// first so the Blueprint saves normal gameplay state before taking its own lock.
bool UFishLevelFlowSubsystem::ConsumeSpecialDeathArrival(const UObject* Context)
{
    UWorld* World = Context ? Context->GetWorld() : nullptr;
    if (!World || InitializedWorld != World || !bSpecialArrivalPresentationAvailable
        || !CurrentStart.IsValid() || !CurrentStart->bSpawnInitialized) { return false; }
    bSpecialArrivalPresentationAvailable = false;
    if (bArrivalActive && TransitionWorld == World)
    {
        RestoreGameplay();
        SetFade(World, 0.f);
        bArrivalActive = bPendingTravel = bTransitioning = false;
        bPendingCheckpointRespawn = bPendingSpecialDeath = false;
        CurrentStart->SetActorTickEnabled(false);
    }
    return true;
}

// 记录本次地图原有的小鱼名称，运行中掉队生成的新鱼不会被误记为原始拾取物。
void UFishLevelFlowSubsystem::CaptureOriginalRecruitables(UWorld* World)
{
    OriginalRecruitableNames.Reset();
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        if (IsRecruitableFish(*It)) { OriginalRecruitableNames.Add(It->GetFName()); }
    }
}

// 保存检查点的出生姿态、队伍，以及此前已从原地图中收走的小鱼。
void UFishLevelFlowSubsystem::CaptureCheckpoint(UWorld* World, const FTransform& Transform,
    FName ID, const ABoids3DSchoolActor& School)
{
    Checkpoint.LevelPackage = WorldPackageName(World);
    Checkpoint.CheckpointID = ID;
    Checkpoint.RespawnTransform = Transform;
    Checkpoint.FollowerCount = School.GetFollowerCount();
    Checkpoint.Formation = School.CurrentFormation;
    Checkpoint.CollectedRecruitableNames = OriginalRecruitableNames;
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        if (IsRecruitableFish(*It)) { Checkpoint.CollectedRecruitableNames.Remove(It->GetFName()); }
    }
    bHasCheckpoint = true;
}

// 地图重载后移除检查点之前已收走的小鱼，避免恢复队伍后又重复招募同一批。
void UFishLevelFlowSubsystem::RemoveCheckpointCollectedRecruitables(UWorld* World) const
{
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        if (IsRecruitableFish(*It) && Checkpoint.CollectedRecruitableNames.Contains(It->GetFName()))
        {
            It->Destroy();
        }
    }
}

// 验证受控首领和箭头位置后，更新当前关卡唯一的最近检查点。
bool UFishLevelFlowSubsystem::ActivateCheckpoint(AFishCheckpoint* CheckpointActor, ABoids3DLeaderPawn* Leader)
{
    LastDeathError.Reset();
    auto* Player = IsValid(Leader) ? Cast<APlayerController>(Leader->GetController()) : nullptr;
    if (!IsValid(CheckpointActor) || !CheckpointActor->bEnabled || !Leader || Leader->IsDead()
        || !Player || Player->GetPawn() != Leader || bTransitioning
        || CheckpointActor->GetWorld() != Leader->GetWorld())
    {
        return false;
    }
    UWorld* World = Leader->GetWorld();
    // BeginPlay 的重叠可能早于入口初始化；此时不覆盖上一关/复活中的快照。
    if (InitializedWorld != World || !CurrentStart.IsValid() || !CurrentStart->bSpawnInitialized) { return false; }
    auto* School = FindSchool(World);
    if (!School || School->Leader != Leader)
    {
        LastDeathError = TEXT("The checkpoint requires the controlled leader's school.");
        return false;
    }
    const FTransform Transform = CheckpointActor->GetRespawnTransform();
    if (!ValidateRespawnPosition(World, Transform, *Leader, *School, LastDeathError)) { return false; }
    const FName ID = CheckpointActor->CheckpointID.IsNone() ? CheckpointActor->GetFName() : CheckpointActor->CheckpointID;
    CaptureCheckpoint(World, Transform, ID, *School);
    return true;
}

// 只读取当前保存点，不触发再次保存，也不会播放激活反馈。
bool UFishLevelFlowSubsystem::IsCurrentCheckpoint(const AFishCheckpoint* CheckpointActor) const
{
    if (!bHasCheckpoint || !IsValid(CheckpointActor)
        || Checkpoint.LevelPackage != WorldPackageName(CheckpointActor->GetWorld())) { return false; }
    const FName ID = CheckpointActor->CheckpointID.IsNone() ? CheckpointActor->GetFName() : CheckpointActor->CheckpointID;
    return Checkpoint.CheckpointID == ID;
}

// 死亡前构造完整转场计划；特殊死亡只在尚未用过时去指定关卡。
bool UFishLevelFlowSubsystem::BuildDeathTravelPlan(const ABoids3DLeaderPawn* Leader,
    FFishDeathTravelPlan& Plan, FString& Error) const
{
    Plan = FFishDeathTravelPlan();
    Error.Reset();
    UWorld* World = IsValid(Leader) ? Leader->GetWorld() : nullptr;
    AFishLevelStart* Start = CurrentStart.Get();
    if (!World || !IsValid(Start) || Start->GetWorld() != World || !Start->bEnabled)
    {
        Error = TEXT("The current level needs an initialized, enabled BP_LevelStart.");
        return false;
    }
    if (Start->DeathRule == EFishLeaderDeathRule::Disabled)
    {
        Error = TEXT("Leader death is disabled at this level start.");
        return false;
    }
    auto* School = FindSchool(World);
    if (!School || School->Leader != Leader)
    {
        Error = TEXT("Leader death requires the current school and its leader.");
        return false;
    }
    Plan.Driver = Start;
    Plan.StartID = Start->StartID;
    if (Start->DeathRule == EFishLeaderDeathRule::SpecialDeathToLevel && !bSpecialDeathUsed)
    {
        UWorld* Destination = Start->SpecialDeathLevel.IsNull() ? nullptr : Start->SpecialDeathLevel.LoadSynchronous();
        AFishLevelStart* DestinationStart = nullptr;
        ABoids3DLeaderPawn* DestinationLeader = nullptr;
        ABoids3DSchoolActor* DestinationSchool = nullptr;
        if (Destination && Destination->PersistentLevel)
        {
            for (AActor* Actor : Destination->PersistentLevel->Actors)
            {
                if (IsValid(Actor) && Actor->GetRootComponent()) { Actor->GetRootComponent()->UpdateComponentToWorld(); }
                if (auto* Candidate = Cast<AFishLevelStart>(Actor))
                {
                    if (Candidate->bEnabled && Candidate->StartID == Start->SpecialDeathStartID) { DestinationStart = Candidate; }
                }
                if (auto* Candidate = Cast<ABoids3DLeaderPawn>(Actor)) { DestinationLeader = Candidate; }
                if (auto* Candidate = Cast<ABoids3DSchoolActor>(Actor)) { DestinationSchool = Candidate; }
            }
        }
        if (!DestinationStart || !DestinationLeader || !DestinationSchool)
        {
            Error = TEXT("Special death needs a valid destination level, enabled Start ID, leader and school.");
            return false;
        }
        if (!ValidateRespawnPosition(Destination, DestinationStart->GetActorTransform(),
            *DestinationLeader, *DestinationSchool, Error)) { return false; }
        Plan.LevelPackage = Destination->GetOutermost()->GetName();
        Plan.StartID = Start->SpecialDeathStartID;
        Plan.FollowerCount = 0;
        Plan.Formation = EFishFormation::Line;
        Plan.bSpecialDeath = true;
        return true;
    }
    if (!bHasCheckpoint || Checkpoint.LevelPackage != WorldPackageName(World))
    {
        Error = TEXT("The current level has no saved checkpoint. Check its level start initialization.");
        return false;
    }
    if (!ValidateRespawnPosition(World, Checkpoint.RespawnTransform, *Leader, *School, Error)) { return false; }
    Plan.LevelPackage = Checkpoint.LevelPackage.ToString();
    Plan.FollowerCount = FMath::Clamp(Checkpoint.FollowerCount, 0, 512);
    Plan.Formation = Checkpoint.Formation;
    Plan.bCheckpointRespawn = true;
    return true;
}

// 只更新诊断文本；通过完整校验后，首领才可以提交死亡状态。
bool UFishLevelFlowSubsystem::CanLeaderDie(const ABoids3DLeaderPawn* Leader) const
{
    if (!IsValid(Leader) || Leader->IsDead() || bTransitioning) { return false; }
    FFishDeathTravelPlan Plan;
    FString Error;
    const bool bAllowed = BuildDeathTravelPlan(Leader, Plan, Error);
    const_cast<UFishLevelFlowSubsystem*>(this)->LastDeathError = Error;
    return bAllowed;
}

// 保留死亡 Pawn 和相机，由同一套输入锁与黑场开始剧情跳转或检查点重载。
void UFishLevelFlowSubsystem::HandleLeaderDeath(ABoids3DLeaderPawn* Leader)
{
    if (!IsValid(Leader) || !Leader->IsDead() || bTransitioning) { return; }
    FFishDeathTravelPlan Plan;
    if (!BuildDeathTravelPlan(Leader, Plan, LastDeathError)) { return; }
    DestinationPackage = Plan.LevelPackage;
    ArrivalStartID = Plan.StartID;
    CarriedCount = Plan.FollowerCount;
    CarriedFormation = Plan.Formation;
    ArrivalFadeDuration = FMath::Max(0.f, Plan.Driver->DeathFadeInDuration);
    DeathFadeOutDuration = FMath::Max(0.f, Plan.Driver->DeathFadeOutDuration);
    bPendingCheckpointRespawn = Plan.bCheckpointRespawn;
    bPendingSpecialDeath = Plan.bSpecialDeath;
    bPendingTravel = bTransitioning = bDeathDepartureActive = true;
    bArrivalActive = bDepartureBlackFrame = false;
    DeathDriver = Plan.Driver;
    TransitionWorld = Leader->GetWorld();
    FreezeGameplay(Leader->GetWorld());
    if (auto* School = FindSchool(Leader->GetWorld())) { School->ClearEnemyEffects(); }
    for (TActorIterator<AFishEnemyActor> It(Leader->GetWorld()); It; ++It) { It->ResetPresentation(); }
    FadeStartedAt = Leader->GetWorld()->GetRealTimeSeconds();
    SetFade(Leader->GetWorld(), 0.f);
    Plan.Driver->SetActorTickEnabled(true);
}

// 使用真实时间推进死亡黑场；入口 Actor 是唯一驱动，避免与出口转场同时运行。
void UFishLevelFlowSubsystem::UpdateDeath(AFishLevelStart* Start)
{
    if (!Start || !bDeathDepartureActive || !bPendingTravel || bArrivalActive
        || DeathDriver != Start || TransitionWorld != Start->GetWorld()) { return; }
    if (bDepartureBlackFrame)
    {
        Start->SetActorTickEnabled(false);
        bDeathDepartureActive = false;
        UGameplayStatics::OpenLevel(Start, FName(*DestinationPackage));
        return;
    }
    const float Alpha = DeathFadeOutDuration <= 0.f ? 1.f
        : FMath::Clamp(float(Start->GetWorld()->GetRealTimeSeconds() - FadeStartedAt) / DeathFadeOutDuration, 0.f, 1.f);
    SetFade(Start->GetWorld(), Alpha);
    bDepartureBlackFrame = Alpha >= 1.f;
}

// 目标配置出错时解除黑场和输入锁，避免把新关卡留在不可操作状态。
void UFishLevelFlowSubsystem::AbortArrival(UWorld* World, AFishLevelStart* Start, const FString& Error)
{
    LastDeathError = Error;
    if (IsValid(Start)) { Start->LastError = Error; Start->SetActorTickEnabled(false); }
    SetFade(World, 0.f);
    RestoreGameplay();
    bPendingTravel = bTransitioning = bArrivalActive = false;
    bDeathDepartureActive = bPendingCheckpointRespawn = bPendingSpecialDeath = false;
    DeathDriver.Reset();
}

bool UFishLevelFlowSubsystem::BeginTransition(AFishLevelEnd* Exit, ABoids3DLeaderPawn* Leader)
{
    if (!Exit || !Leader || Leader->IsDead() || bTransitioning) { return false; }
    Exit->LastError.Reset();
    auto* School = FindSchool(Exit->GetWorld());
    if (!School) { Exit->LastError = TEXT("The current level has no fish school."); return false; }
    if (Exit->bUseExistingEnding)
    {
        AActor* Ending = IsValid(Exit->EndingFlow) ? Exit->EndingFlow.Get() : FindFunctionActor(Exit->GetWorld(), TEXT("StartEnding"));
        const auto* Function = Ending ? Ending->FindFunction(TEXT("StartEnding")) : nullptr;
        if (!Function || Function->ParmsSize != 0)
        {
            Exit->LastError = TEXT("Assign an ending flow with a StartEnding function.");
            return false;
        }
        Invoke(Ending, TEXT("StartEnding"));
        const auto* Started = FindFProperty<FBoolProperty>(Ending->GetClass(), TEXT("EndingStarted"));
        if (Started && !Started->GetPropertyValue_InContainer(Ending))
        {
            Exit->LastError = TEXT("The ending flow is not ready. Check its leader, school and sequence references.");
            return false;
        }
        bTransitioning = Exit->bTransitionStarted = true;
        TransitionWorld = Exit->GetWorld();
        return true;
    }
    UWorld* Destination = Exit->NextLevel.IsNull() ? nullptr : Exit->NextLevel.LoadSynchronous();
    AFishLevelStart* Start = nullptr;
    ABoids3DLeaderPawn* NextLeader = nullptr;
    ABoids3DSchoolActor* NextSchool = nullptr;
    if (Destination && Destination->PersistentLevel)
    {
        for (AActor* Actor : Destination->PersistentLevel->Actors)
        {
            if (IsValid(Actor) && Actor->GetRootComponent()) { Actor->GetRootComponent()->UpdateComponentToWorld(); }
            if (auto* Candidate = Cast<AFishLevelStart>(Actor))
            {
                if (Candidate->bEnabled && Candidate->StartID == Exit->DestinationStartID) { Start = Candidate; }
            }
            if (auto* Candidate = Cast<ABoids3DLeaderPawn>(Actor)) { NextLeader = Candidate; }
            if (auto* Candidate = Cast<ABoids3DSchoolActor>(Actor)) { NextSchool = Candidate; }
        }
    }
    if (!Start || !NextLeader || !NextSchool || !ValidStartPosition(*Start, *NextLeader, *NextSchool))
    {
        if (!Destination) { Exit->LastError = TEXT("Select a valid next level."); }
        else if (!Start) { Exit->LastError = FString::Printf(TEXT("Next level has no enabled BP_LevelStart with Start ID '%s'."), *Exit->DestinationStartID.ToString()); }
        else if (!NextLeader || !NextSchool) { Exit->LastError = TEXT("Next level needs a placed fish leader and school."); }
        else { Exit->LastError = TEXT("The destination start is outside the leader or school water bounds."); }
        return false;
    }
    DestinationPackage = Destination->GetOutermost()->GetName();
    ArrivalStartID = Exit->DestinationStartID;
    CarriedCount = School->GetFollowerCount();
    CarriedFormation = School->CurrentFormation;
    ArrivalFadeDuration = FMath::Max(0.f, Exit->FadeInDuration);
    bPendingTravel = bTransitioning = Exit->bTransitionStarted = true;
    bDeathDepartureActive = bPendingCheckpointRespawn = bPendingSpecialDeath = false;
    DeathDriver.Reset();
    TransitionWorld = Exit->GetWorld();
    FreezeGameplay(Exit->GetWorld());
    Invoke(Exit->LegacyExit, TEXT("StopStageGameplay"));
    FadeStartedAt = Exit->GetWorld()->GetRealTimeSeconds();
    bDepartureBlackFrame = false;
    SetFade(Exit->GetWorld(), 0.f);
    Exit->SetActorTickEnabled(true);
    return true;
}

void UFishLevelFlowSubsystem::UpdateDeparture(AFishLevelEnd* Exit)
{
    if (!Exit || !bPendingTravel || bArrivalActive || bDeathDepartureActive || TransitionWorld != Exit->GetWorld()) { return; }
    if (bDepartureBlackFrame)
    {
        Exit->SetActorTickEnabled(false);
        UGameplayStatics::OpenLevel(Exit, FName(*DestinationPackage));
        return;
    }
    const float Alpha = Exit->FadeOutDuration <= 0.f ? 1.f
        : FMath::Clamp(float(Exit->GetWorld()->GetRealTimeSeconds() - FadeStartedAt) / Exit->FadeOutDuration, 0.f, 1.f);
    SetFade(Exit->GetWorld(), Alpha);
    bDepartureBlackFrame = Alpha >= 1.f;
}

void UFishLevelFlowSubsystem::UpdateArrival(AFishLevelStart* Start)
{
    if (!Start || !bArrivalActive || TransitionWorld != Start->GetWorld()) { return; }
    if (bArrivalBlackFrame)
    {
        SetFade(Start->GetWorld(), 1.f);
        FadeStartedAt = Start->GetWorld()->GetRealTimeSeconds();
        bArrivalBlackFrame = false;
        return;
    }
    const float Alpha = ArrivalFadeDuration <= 0.f ? 1.f
        : FMath::Clamp(float(Start->GetWorld()->GetRealTimeSeconds() - FadeStartedAt) / ArrivalFadeDuration, 0.f, 1.f);
    SetFade(Start->GetWorld(), 1.f - Alpha);
    if (Alpha >= 1.f)
    {
        RestoreGameplay();
        bArrivalActive = bPendingTravel = bTransitioning = false;
        bPendingCheckpointRespawn = bPendingSpecialDeath = false;
        Start->SetActorTickEnabled(false);
    }
}
