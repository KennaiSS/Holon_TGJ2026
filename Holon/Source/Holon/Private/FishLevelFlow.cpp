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
    if (auto* Flow = UFishLevelFlowSubsystem::Get(this)) { Flow->UpdateArrival(this); }
}

float AFishLevelStart::GetCameraFadeAmount() const
{
    const auto* Camera = UGameplayStatics::GetPlayerCameraManager(this, 0);
    return IsValid(Camera) ? Camera->FadeAmount : 0.f;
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
    if (!Leader || !Player || Player->GetPawn() != Leader || bTransitionStarted) { return false; }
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
    return bPendingTravel && World && UGameplayStatics::GetCurrentLevelName(World, true) == FPackageName::GetShortName(DestinationPackage);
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
    const bool bArriving = IsDestination(World);
    if (!bArriving && TransitionWorld != World)
    {
        bPendingTravel = bTransitioning = bArrivalActive = false;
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
        if (bArriving) { SetFade(World, 0.f); RestoreGameplay(); bPendingTravel = bTransitioning = false; }
        return;
    }
    auto* Player = UGameplayStatics::GetPlayerController(World, 0);
    auto* Leader = Player ? Cast<ABoids3DLeaderPawn>(Player->GetPawn()) : nullptr;
    auto* School = FindSchool(World);
    if (!Leader || !School || !ValidStartPosition(*Start, *Leader, *School))
    {
        Start->LastError = TEXT("Level start requires a controlled fish leader and school, inside both water bounds.");
        if (bArriving) { SetFade(World, 0.f); RestoreGameplay(); bPendingTravel = bTransitioning = false; }
        return;
    }
    FCollisionQueryParams Query(SCENE_QUERY_STAT(FishLevelStart), false, Leader);
    Query.AddIgnoredActor(School);
    if (World->OverlapBlockingTestByChannel(Start->GetActorLocation(), FQuat::Identity, ECC_Pawn,
        FCollisionShape::MakeSphere(Leader->Body->GetScaledSphereRadius()), Query))
    {
        Start->LastError = TEXT("Level start overlaps a blocking object.");
        if (bArriving) { SetFade(World, 0.f); RestoreGameplay(); bPendingTravel = bTransitioning = false; }
        return;
    }
    if (bArriving) { FreezeGameplay(World); SetFade(World, 1.f); }
    Leader->SetLevelStart(Start->GetActorTransform());
    School->Leader = Leader;
    if (bArriving) { School->FishCount = CarriedCount; }
    School->ResetSchool();
    if (bArriving) { School->SetFormation(CarriedFormation); }
    Start->bSpawnInitialized = true;
    if (bArriving)
    {
        TransitionWorld = World;
        bArrivalActive = true;
        bArrivalBlackFrame = true;
        Start->SetActorTickEnabled(true);
    }
}

bool UFishLevelFlowSubsystem::BeginTransition(AFishLevelEnd* Exit, ABoids3DLeaderPawn* Leader)
{
    if (!Exit || !Leader || bTransitioning) { return false; }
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
    if (!Exit || !bPendingTravel || bArrivalActive || TransitionWorld != Exit->GetWorld()) { return; }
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
        Start->SetActorTickEnabled(false);
    }
}
