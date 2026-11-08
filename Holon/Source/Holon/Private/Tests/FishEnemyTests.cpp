#if WITH_DEV_AUTOMATION_TESTS

#include "FishEnemyActors.h"
#include "Components/InputComponent.h"
#include "Components/BoxComponent.h"
#include "Components/SphereComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerInput.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"

namespace
{
    struct FEnemyWorld
    {
        UWorld* World;
        ABoids3DLeaderPawn* Leader;
        ABoids3DSchoolActor* School;
        FEnemyWorld()
        {
            World = UWorld::CreateWorld(EWorldType::Game, false);
            Leader = World->SpawnActor<ABoids3DLeaderPawn>();
            Leader->SetActorLocation(FVector(500., 0., 1000.));
            Leader->ResetLeader();
            School = World->SpawnActor<ABoids3DSchoolActor>();
            School->Leader = Leader;
            School->Environment.bAvoidance = false;
        }
        ~FEnemyWorld() { World->DestroyWorld(false); }
        void Cluster(int32 Count, float Speed = 210.f, double StartX = 120.)
        {
            School->SetEnemyTestFollowers(Count, FVector(0., 0., 1000.));
            auto Snapshot = School->CaptureEnemyTestSnapshot();
            for (int32 Index = 0; Index < Snapshot.States.Num(); ++Index)
            {
                Snapshot.States[Index].Position = FVector(StartX + Index * 12., 0., 1000.);
                Snapshot.States[Index].Velocity = FVector(Speed, 0., 0.);
            }
            School->RestoreEnemyTestSnapshot(Snapshot);
        }
        template <typename T> T* Enemy()
        {
            T* Actor = World->SpawnActor<T>();
            Actor->SetActorLocation(FVector(0., 0., 1000.));
            Actor->School = School;
            Actor->bShowAttackTelegraphs = false;
            Actor->DispatchBeginPlay();
            return Actor;
        }
        void TickEnemy(AFishEnemyActor* Enemy, int32 Frames, float Rate = 60.f)
        {
            for (int32 Frame = 0; Frame < Frames; ++Frame) { Enemy->Tick(1.f / Rate); }
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFishCombatStorageTest, "Holon.Enemies.StorageAndForces",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFishCombatStorageTest::RunTest(const FString& Parameters)
{
    FEnemyWorld Scene;
    Scene.Cluster(12);
    const auto Saved = Scene.School->CaptureEnemyTestSnapshot();
    TestEqual(TEXT("Duplicate and unknown IDs are ignored"), Scene.School->ConsumeFish({ 2, 4, 2, 999 }, 3), 2);
    TestEqual(TEXT("Visible fish match survivors"), Scene.School->FishInstances->GetInstanceCount(), 10);
    TestEqual(TEXT("Zero limit removes nothing"), Scene.School->ConsumeFish({ 0 }, 0), 0);
    int32 NewId = INDEX_NONE;
    TestTrue(TEXT("Recruitment still works after losses"), Scene.School->AddFishToSchool(FVector(1000., 500., 1000.), FVector::ForwardVector, NewId));
    TestEqual(TEXT("Fish IDs remain monotonic"), NewId, 12);
    Scene.School->RestoreEnemyTestSnapshot(Saved);
    TestEqual(TEXT("Checkpoint restores followers"), Scene.School->GetFollowerCount(), 12);
    TestEqual(TEXT("Checkpoint restores instances"), Scene.School->FishInstances->GetInstanceCount(), 12);
    const FVector Near = ABoids3DSchoolActor::CalculateSuction(FVector(100., 0., 0.), FVector::ZeroVector, 1000.f, 100.f);
    const FVector Far = ABoids3DSchoolActor::CalculateSuction(FVector(800., 0., 0.), FVector::ZeroVector, 1000.f, 100.f);
    TestTrue(TEXT("Suction points toward the mouth"), Near.X < 0.);
    TestTrue(TEXT("Suction decreases with distance"), Near.Size() > Far.Size());
    TestTrue(TEXT("Suction is zero outside the radius"), ABoids3DSchoolActor::CalculateSuction(FVector(1001., 0., 0.), FVector::ZeroVector, 1000.f, 100.f).IsZero());
    Scene.School->ScatterFish(FVector(200., 0., 1000.), 1000.f, FVector::RightVector, 600.f, 1.5f);
    TestEqual(TEXT("Survivors are disrupted"), Scene.School->GetDisruptedFishCount(), 12);
    for (int32 Frame = 0; Frame < 91; ++Frame) { Scene.School->Tick(1.f / 60.f); }
    TestEqual(TEXT("Disruption ends after 1.5 seconds"), Scene.School->GetDisruptedFishCount(), 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFishEnemyAttackTest, "Holon.Enemies.AttackRules",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFishEnemyAttackTest::RunTest(const FString& Parameters)
{
    FEnemyWorld Scene;
    Scene.Cluster(12);
    auto* Small = Scene.Enemy<AFishSmallEnemy>();
    TestTrue(TEXT("Small attack starts with a warning"), Small->RequestAttack());
    Scene.TickEnemy(Small, 12);
    TestEqual(TEXT("Warning does not consume fish"), Scene.School->GetFollowerCount(), 12);
    Scene.TickEnemy(Small, 78);
    TestEqual(TEXT("Small captures exactly one"), Scene.School->GetFollowerCount(), 11);
    TestEqual(TEXT("Continuous contact does not repeat attacks"), Small->AttackCount, 1);
    Small->SetAttacksEnabled(false);
    Scene.Cluster(12, 500.f);
    Small->SetAttacksEnabled(true);
    Small->RequestAttack();
    Scene.TickEnemy(Small, 90);
    TestTrue(TEXT("Fast schools evade the lunge"), Small->bSpeedEvaded);
    TestEqual(TEXT("Speed escape prevents capture"), Scene.School->GetFollowerCount(), 12);
    Small->SetAttacksEnabled(false);

    Scene.Cluster(12);
    auto* Charge = Scene.Enemy<AFishChargeEnemy>();
    Charge->MinFishPerAttack = Charge->MaxFishPerAttack = 4;
    Charge->RequestAttack();
    Scene.TickEnemy(Charge, 150);
    TestEqual(TEXT("Charge consumes its budget once"), Scene.School->GetFollowerCount(), 8);
    TestEqual(TEXT("Charge has one attack during cooldown"), Charge->AttackCount, 1);
    TestTrue(TEXT("Charge scatters surviving fish"), Scene.School->GetDisruptedFishCount() > 0);
    Charge->SetAttacksEnabled(false);
    Scene.Cluster(12);
    Scene.School->SetFormation(EFishFormation::Defense);
    Charge->SetAttacksEnabled(true);
    Charge->RequestAttack();
    Scene.TickEnemy(Charge, 150);
    TestEqual(TEXT("Defense reduces charge losses"), Scene.School->GetFollowerCount(), 10);
    Charge->SetAttacksEnabled(false);

    Scene.Cluster(12, 210.f, 250.);
    auto* Whale = Scene.Enemy<AFishSuctionEnemy>();
    Whale->ApproachSpeed = 0.f;
    Whale->RequestAttack();
    Scene.TickEnemy(Whale, 100);
    TestEqual(TEXT("Whale captures at most nine per suction"), Scene.School->GetFollowerCount(), 3);
    Scene.TickEnemy(Whale, 180);
    TestEqual(TEXT("Whale cooldown prevents per-frame capture"), Scene.School->GetFollowerCount(), 3);
    TestEqual(TEXT("Whale stays on its first attack"), Whale->AttackCount, 1);
    return true;
}

// [回归测试] 模拟教学把伏击鱼带离出生点，确认冷却到时不会在半路再次追击。
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFishSmallEnemyReturnHomeTest, "Holon.Enemies.SmallReturnsHomeBeforeReattack",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFishSmallEnemyReturnHomeTest::RunTest(const FString& Parameters)
{
    FEnemyWorld Scene;
    Scene.Leader->SetActorLocation(FVector(-3500., 0., 1000.));
    Scene.Cluster(12, 210.f, -3880.);
    auto* Small = Scene.Enemy<AFishSmallEnemy>();
    const FVector Home = Small->GetActorLocation();
    Small->SetActorLocation(FVector(-4000., 0., 1000.));
    Small->WarningTime = 0.05f;
    Small->AttackDuration = 0.2f;
    Small->CooldownTime = 0.4f;
    TestTrue(TEXT("Displaced ambusher begins its first strike"), Small->RequestAttack());
    Scene.TickEnemy(Small, 78);
    TestEqual(TEXT("Cooldown expiry cannot start a second strike before returning"), Small->AttackCount, 1);
    TestEqual(TEXT("The displaced ambusher is still returning home"), Small->Phase, EFishEnemyPhase::Cooldown);
    TestFalse(TEXT("The player moving ahead cannot request a new strike during return"), Small->RequestAttack());
    Scene.Cluster(12, 210.f, 15000.);
    for (int32 Frame = 0; Frame < 600; ++Frame)
    {
        Scene.Leader->SetActorLocation(FVector(5000. + Frame * 350. / 60., 0., 1000.));
        Small->Tick(1.f / 60.f);
    }
    TestTrue(TEXT("The return destination stays at the original ambush point"), Small->GetActorLocation().Equals(Home, 1.));
    TestEqual(TEXT("The enemy rests after returning instead of drifting with the school"), Small->Phase, EFishEnemyPhase::Idle);
    TestEqual(TEXT("Moving the player does not cause another off-home attack"), Small->AttackCount, 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFishEnemyFrameRateTest, "Holon.Enemies.FrameRates",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFishEnemyFrameRateTest::RunTest(const FString& Parameters)
{
    for (float Rate : { 30.f, 60.f, 120.f })
    {
        FEnemyWorld Scene;
        Scene.Cluster(12);
        auto* Enemy = Scene.Enemy<AFishSmallEnemy>();
        Enemy->RequestAttack();
        Scene.TickEnemy(Enemy, int32(Rate * 1.5f), Rate);
        TestEqual(FString::Printf(TEXT("One capture at %.0f FPS"), Rate), Scene.School->GetFollowerCount(), 11);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFishEnemyTestInputTest, "Holon.Enemies.TestAreaInput",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFishEnemyTestInputTest::RunTest(const FString& Parameters)
{
    FEnemyWorld Scene;
    Scene.Cluster(12);
    auto* Small = Scene.Enemy<AFishSmallEnemy>();
    auto* Charge = Scene.Enemy<AFishChargeEnemy>();
    auto* Whale = Scene.Enemy<AFishSuctionEnemy>();
    auto* Area = Scene.World->SpawnActor<AFishEnemyTestArea>();
    Area->Enemies = { Small, Charge, Whale };
    Area->DispatchBeginPlay();
    TestNull(TEXT("Test area tolerates player not being ready"), Area->FindComponentByClass<UInputComponent>());
    auto* Player = Scene.World->SpawnActor<APlayerController>();
    Scene.World->AddController(Player);
    Player->PlayerInput = NewObject<UPlayerInput>(Player);
    Area->Tick(1.f / 60.f);
    TestNull(TEXT("Normal gameplay does not register enemy test controls"), Area->FindComponentByClass<UInputComponent>());
    Area->bEnableTestControls = true;
    Area->Tick(1.f / 60.f);
    auto* Input = Area->FindComponentByClass<UInputComponent>();
    if (!TestNotNull(TEXT("Controls bind when the player becomes ready"), Input)) { return false; }
    TestTrue(TEXT("Test controls are registered with the player"), Player->IsInputComponentInStack(Input));
    auto Press = [Player, Input](FKey Key)
    {
        Player->PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(Key, IE_Pressed, 1.f));
        Player->PlayerInput->ProcessInputStack({ Input }, 1.f / 60.f, false);
        Player->PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(Key, IE_Released, 0.f));
        Player->PlayerInput->ProcessInputStack({ Input }, 1.f / 60.f, false);
    };
    Press(EKeys::T);
    TestTrue(TEXT("T enters the test section"), Area->IsTestActive());
    TestTrue(TEXT("All enemies activate without selection keys"), Small->bAttacksEnabled && Charge->bAttacksEnabled && Whale->bAttacksEnabled);
    Scene.School->ConsumeFish(Scene.School->FindFishInSphere(Scene.Leader->GetActorLocation(), 10000.f), 9);
    Press(EKeys::Y);
    TestEqual(TEXT("Y restores thirty test followers"), Scene.School->GetFollowerCount(), 30);
    Player->PopInputComponent(Input);
    Area->Tick(1.f / 60.f);
    TestTrue(TEXT("Removed input registration recovers"), Player->IsInputComponentInStack(Input));
    TestEqual(TEXT("Recovering input does not duplicate bindings"), Input->KeyBindings.Num(), 4);
    Press(EKeys::T);
    TestFalse(TEXT("T returns to the main area"), Area->IsTestActive());
    TestEqual(TEXT("Returning restores the original followers"), Scene.School->GetFollowerCount(), 12);
    TestFalse(TEXT("Main area keeps enemies inactive"), Small->bAttacksEnabled || Charge->bAttacksEnabled || Whale->bAttacksEnabled);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFishEnemyColliderTest, "Holon.Enemies.ColliderContacts",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFishEnemyColliderTest::RunTest(const FString& Parameters)
{
    FEnemyWorld Scene;
    Scene.Cluster(1);
    auto Snapshot = Scene.School->CaptureEnemyTestSnapshot();
    const double CombinedRadius = 100. + Scene.School->GetFishCollisionRadius();
    Snapshot.States[0].Position = FVector(500., CombinedRadius - 1., 1000.);
    Snapshot.States[0].Velocity = FVector::ZeroVector;
    Scene.School->RestoreEnemyTestSnapshot(Snapshot);
    TestEqual(TEXT("A grazing body contact includes the fish radius"),
        Scene.School->FindFishAlongSegment(FVector(0., 0., 1000.), FVector(1000., 0., 1000.), 100.f).Num(), 1);
    Snapshot.States[0].Position.Y = CombinedRadius + 1.;
    Scene.School->RestoreEnemyTestSnapshot(Snapshot);
    TestEqual(TEXT("A miss outside the combined collider radii is ignored"),
        Scene.School->FindFishAlongSegment(FVector(0., 0., 1000.), FVector(1000., 0., 1000.), 100.f).Num(), 0);
    Snapshot.States[0].Position = FVector(500., 250., 1000.);
    Snapshot.States[0].Velocity = FVector(0., -500., 0.);
    Scene.School->RestoreEnemyTestSnapshot(Snapshot);
    TestEqual(TEXT("Relative sweeps catch a fish crossing between frames"),
        Scene.School->FindFishAlongSegment(FVector(0., 0., 1000.), FVector(1000., 0., 1000.), 100.f, 1.f).Num(), 1);

    Scene.Cluster(30);
    auto* Small = Scene.Enemy<AFishSmallEnemy>();
    Small->MinFishPerAttack = Small->MaxFishPerAttack = 5;
    Small->RequestAttack();
    Scene.TickEnemy(Small, 40);
    TestEqual(TEXT("Small enemy remains limited to one even in a dense school"), Scene.School->GetFollowerCount(), 29);
    TestEqual(TEXT("Small immediately cools down after capture"), Small->Phase, EFishEnemyPhase::Cooldown);
    Small->SetAttacksEnabled(false);
    Scene.Cluster(30);
    auto* Charge = Scene.Enemy<AFishChargeEnemy>();
    Charge->MinFishPerAttack = Charge->MaxFishPerAttack = 5;
    Charge->RequestAttack();
    Scene.TickEnemy(Charge, 150);
    TestEqual(TEXT("A direct charge takes five from the same school"), Scene.School->GetFollowerCount(), 25);
    TestEqual(TEXT("A charge cannot consume more on repeated contact"), Charge->CapturedThisAttack, 5);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFishEnemyScatterMotionTest, "Holon.Enemies.ScatterAndRegroup",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFishEnemyScatterMotionTest::RunTest(const FString& Parameters)
{
    FEnemyWorld Scene;
    Scene.Cluster(2);
    auto Snapshot = Scene.School->CaptureEnemyTestSnapshot();
    Snapshot.States[0].Position = FVector(200., -110., 1000.);
    Snapshot.States[1].Position = FVector(200., 110., 1000.);
    Scene.School->RestoreEnemyTestSnapshot(Snapshot);
    const FVector Start(0., 0., 1000.), End(400., 0., 1000.);
    const auto Hits = Scene.School->FindFishAlongSegment(Start, End, 360.f);
    Scene.School->ScatterFishAlongSegment(Start, End, Hits, FVector::ForwardVector, 1200.f, 1.5f);
    for (int32 Frame = 0; Frame < 24; ++Frame) { Scene.School->Tick(1.f / 60.f); }
    const auto& Pushed = Scene.School->GetStates();
    TestTrue(TEXT("Contact shoves survivors to opposite sides without the swim turn limit"),
        Pushed[0].Position.Y < -300. && Pushed[1].Position.Y > 300.);
    TestTrue(TEXT("The shove does not turn ordinary swimming into extra outward movement"),
        FMath::Abs((Pushed[0].Velocity - Pushed[0].EnemyVelocity).Y) < 40.
        && FMath::Abs((Pushed[1].Velocity - Pushed[1].EnemyVelocity).Y) < 40.);
    const double PeakWidth = FMath::Abs(Pushed[0].Position.Y) + FMath::Abs(Pushed[1].Position.Y);
    for (int32 Frame = 24; Frame < 92; ++Frame) { Scene.School->Tick(1.f / 60.f); }
    TestEqual(TEXT("The disruption ends after 1.5 seconds"), Scene.School->GetDisruptedFishCount(), 0);
    for (int32 Frame = 92; Frame < 480; ++Frame) { Scene.School->Tick(1.f / 60.f); }
    const auto& Rejoined = Scene.School->GetStates();
    const double RejoinedWidth = FMath::Abs(Rejoined[0].Position.Y) + FMath::Abs(Rejoined[1].Position.Y);
    TestTrue(TEXT("Survivors regroup automatically"), RejoinedWidth < PeakWidth * 0.5);
    TestTrue(TEXT("Survivors remain members of the school"),
        Rejoined[0].FollowState == EFishFollowState::Following && Rejoined[1].FollowState == EFishFollowState::Following);

    Scene.Cluster(2);
    Snapshot = Scene.School->CaptureEnemyTestSnapshot();
    Snapshot.States[1].Position = Snapshot.States[0].Position;
    Scene.School->RestoreEnemyTestSnapshot(Snapshot);
    Scene.School->ScatterFish(FVector(150., 0., 1000.), 500.f, FVector::ForwardVector, 1200.f, 1.5f);
    Scene.School->Tick(1.f / 60.f);
    TestTrue(TEXT("Overlapping fish colliders separate during impact"),
        FVector::Distance(Scene.School->GetStates()[0].Position, Scene.School->GetStates()[1].Position)
            >= Scene.School->GetFishCollisionRadius() * 1.9);

    AActor* Rock = Scene.World->SpawnActor<AActor>();
    auto* Box = NewObject<UBoxComponent>(Rock);
    Rock->SetRootComponent(Box);
    Box->SetBoxExtent(FVector(100., 30., 100.));
    Box->SetCollisionProfileName(TEXT("BlockAll"));
    Box->RegisterComponent();
    Rock->SetActorLocation(FVector(200., 250., 1000.));
    Scene.Cluster(1);
    Snapshot = Scene.School->CaptureEnemyTestSnapshot();
    Snapshot.States[0].Position = FVector(200., 110., 1000.);
    Scene.School->RestoreEnemyTestSnapshot(Snapshot);
    Scene.School->ScatterFishAlongSegment(Start, End, { Snapshot.States[0].Id }, FVector::ForwardVector, 1200.f, 1.5f);
    for (int32 Frame = 0; Frame < 30; ++Frame) { Scene.School->Tick(1.f / 60.f); }
    TestTrue(TEXT("Fish colliders stop knockback from crossing a rock"),
        Scene.School->GetStates()[0].Position.Y <= 250. - 30. - Scene.School->GetFishCollisionRadius() + 1.);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFishWhalePullMotionTest, "Holon.Enemies.WhalePullMotion",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFishWhalePullMotionTest::RunTest(const FString& Parameters)
{
    const FVector Mid = ABoids3DSchoolActor::CalculateSuction(FVector(700., 0., 0.), FVector::ZeroVector, 1400.f, 1100.f);
    TestTrue(TEXT("Mid-range suction retains half of the pull"), FMath::IsNearlyEqual(Mid.Size(), 550., 0.01));
    for (float Rate : { 30.f, 60.f, 120.f })
    {
        FEnemyWorld Scene;
        Scene.Cluster(1);
        auto Snapshot = Scene.School->CaptureEnemyTestSnapshot();
        Snapshot.States[0].Position = FVector(200., 0., 1000.);
        Scene.School->RestoreEnemyTestSnapshot(Snapshot);
        const FVector Mouth(200., 700., 1000.);
        auto* Source = Scene.World->SpawnActor<AActor>();
        const double InitialDistance = FVector::Distance(Scene.School->GetStates()[0].Position, Mouth);
        for (int32 Frame = 0; Frame < int32(Rate * 1.25f); ++Frame)
        {
            Scene.School->SetSuctionSource(Source, Mouth, 1400.f, 1100.f);
            Scene.School->Tick(1.f / Rate);
        }
        TestTrue(FString::Printf(TEXT("Suction visibly moves fish against normal following at %.0f FPS"), Rate),
            FVector::Distance(Scene.School->GetStates()[0].Position, Mouth) < InitialDistance - 120.);
    }
    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFishWhaleDefenseMotionTest, "Holon.Enemies.DefenseResistsWhale",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFishWhaleDefenseMotionTest::RunTest(const FString& Parameters)
{
    auto MeasurePull = [this](EFishFormation Formation)
    {
        FEnemyWorld Scene;
        Scene.Cluster(12, 0.f, 1000.);
        Scene.Leader->CruiseSpeed = 0.f;
        Scene.Leader->ResetLeader();
        Scene.School->SetFormation(Formation);
        auto* Whale = Scene.Enemy<AFishSuctionEnemy>();
        Whale->ApproachSpeed = 0.f;
        Whale->WarningTime = 0.05f;
        Whale->AttackDuration = 3.f;
        const FVector Mouth = Whale->GetMouthPosition();
        const double InitialDistance = FVector::Distance(Scene.Leader->GetActorLocation(), Mouth);
        TestTrue(TEXT("Whale begins the suction encounter"), Whale->RequestAttack());
        for (int32 Frame = 0; Frame < 60; ++Frame)
        {
            Whale->Tick(1.f / 120.f);
            Scene.Leader->Tick(1.f / 120.f);
            Scene.School->Tick(1.f / 120.f);
        }
        TestEqual(TEXT("The comparison retains the same follower count"), Scene.School->GetFollowerCount(), 12);
        return InitialDistance - FVector::Distance(Scene.Leader->GetActorLocation(), Mouth);
    };
    const double LinePull = MeasurePull(EFishFormation::Line);
    const double DefensePull = MeasurePull(EFishFormation::Defense);
    TestTrue(TEXT("Normal formation is pulled toward the whale"), LinePull > 5.);
    TestTrue(TEXT("Defense still allows some suction"), DefensePull > 0.);
    TestTrue(TEXT("Defense visibly reduces actual leader displacement"), DefensePull < LinePull * 0.75);
    return true;
}

// [队形回归测试] 验证目标围绕首领留空、奇偶人数居中，以及人数变化时只调整队尾。
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFishDefenseLeaderCenteredTest, "Holon.Formations.DefenseLeaderCentered",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFishDefenseLeaderCenteredTest::RunTest(const FString& Parameters)
{
    FEnemyWorld Scene;
    constexpr double Tolerance = 0.0001;
    const double SafeSpacing = FMath::Max3(
        double(FMath::Max(1.f, Scene.School->FormationSpacing)),
        double(FMath::Max(1.f, Scene.School->Settings.SeparationRadius)) * 1.1,
        double(Scene.School->GetFishCollisionRadius()) * 2.
            + double(FMath::Max(0.1f, Scene.School->Environment.SkinWidth)) * 2.);
    const double Gap = FMath::Max(double(Scene.School->FormationLeaderGap),
        double(Scene.School->Settings.SeparationRadius) * 1.4 + 20.);
    const double PhysicalClearance = double(Scene.Leader->Body->GetScaledSphereRadius())
        + double(Scene.School->GetFishCollisionRadius());
    const double RequiredSpacing = FMath::Max3(SafeSpacing, Gap, PhysicalClearance);
    TArray<FVector> PreviousSlots;

    // 全人数覆盖保证格点缓存足够大；奇数尾部锚点也不得占据首领的位置。
    for (int32 Count = 0; Count <= 512; ++Count)
    {
        Scene.School->SetEnemyTestFollowers(Count, Scene.Leader->GetActorLocation());
        Scene.School->SetFormation(EFishFormation::Defense);
        const TArray<FVector>& Slots = Scene.School->GetFormationLocalSlots();
        TestEqual(FString::Printf(TEXT("Defense has exactly %d follower slots"), Count), Slots.Num(), Count);
        TestEqual(TEXT("Rebuilding defense does not remove followers"), Scene.School->GetFollowerCount(), Count);
        if (Slots.Num() != Count) { return false; }

        FVector Sum = FVector::ZeroVector;
        FBox Bounds(EForceInit::ForceInit);
        TSet<FIntVector> Occupied;
        bool bFiniteAndSafe = true;
        bool bUnique = true;
        for (const FVector& Slot : Slots)
        {
            bFiniteAndSafe &= !Slot.ContainsNaN() && Slot.Size() + Tolerance >= RequiredSpacing;
            Sum += Slot;
            Bounds += Slot;
            const FIntVector Key(
                FMath::RoundToInt(Slot.X / RequiredSpacing),
                FMath::RoundToInt(Slot.Y / RequiredSpacing),
                FMath::RoundToInt(Slot.Z / RequiredSpacing));
            bUnique &= !Occupied.Contains(Key);
            Occupied.Add(Key);
        }
        TestTrue(FString::Printf(TEXT("%d slots leave the leader and collider clearance empty"), Count), bFiniteAndSafe);
        TestTrue(FString::Printf(TEXT("%d slots have no duplicate positions"), Count), bUnique);
        if (Count >= 2)
        {
            TestTrue(FString::Printf(TEXT("%d-slot centroid is the leader origin"), Count),
                (Sum / double(Count)).IsNearlyZero(Tolerance));
            TestTrue(FString::Printf(TEXT("%d-slot bounding-box center is the leader origin"), Count),
                Bounds.GetCenter().IsNearlyZero(Tolerance));
        }
        else if (Count == 1)
        {
            TestTrue(TEXT("One follower uses a safe rear slot instead of overlapping the leader"),
                Slots[0].X < 0. && FMath::Abs(Slots[0].Y) <= Tolerance && FMath::Abs(Slots[0].Z) <= Tolerance);
        }

        bool bStablePrefix = true;
        const int32 StableCount = FMath::Max(0, FMath::Min(PreviousSlots.Num(), Slots.Num()) - 3);
        for (int32 Index = 0; Index < StableCount; ++Index)
        {
            bStablePrefix &= Slots[Index].Equals(PreviousSlots[Index], Tolerance);
        }
        TestTrue(FString::Printf(TEXT("Recruiting to %d keeps all but the last three existing slots"), Count), bStablePrefix);
        PreviousSlots = Slots;

        const bool bCheckPairs = Count <= 16 || Count == 27 || Count == 48 || Count == 64
            || Count == 125 || Count == 256 || Count == 511 || Count == 512;
        if (bCheckPairs)
        {
            bool bSeparated = true;
            for (int32 A = 0; A < Slots.Num(); ++A)
            {
                for (int32 B = A + 1; B < Slots.Num(); ++B)
                {
                    bSeparated &= FVector::Distance(Slots[A], Slots[B]) + Tolerance >= RequiredSpacing;
                }
            }
            TestTrue(FString::Printf(TEXT("%d-slot formation preserves fish-to-fish safe spacing"), Count), bSeparated);
        }
        TestTrue(TEXT("Defense retains its configured predation protection"),
            FMath::IsNearlyEqual(Scene.School->GetPredationLossMultiplier(),
                Count > 0 ? Scene.School->DefensePredationLossMultiplier : 1.f));
        TestTrue(TEXT("Defense retains its configured scatter protection"),
            FMath::IsNearlyEqual(Scene.School->GetScatterMultiplier(),
                Count > 0 ? Scene.School->DefenseScatterMultiplier : 1.f));
    }

    // 减员也不重新分配整个队伍，只允许末尾的奇偶过渡锚点变动。
    for (int32 Count = 511; Count >= 0; --Count)
    {
        Scene.School->SetEnemyTestFollowers(Count, Scene.Leader->GetActorLocation());
        Scene.School->SetFormation(EFishFormation::Defense);
        const TArray<FVector>& Slots = Scene.School->GetFormationLocalSlots();
        bool bStablePrefix = Slots.Num() == Count;
        const int32 StableCount = FMath::Max(0, FMath::Min(PreviousSlots.Num(), Slots.Num()) - 3);
        for (int32 Index = 0; Index < StableCount; ++Index)
        {
            bStablePrefix &= Slots[Index].Equals(PreviousSlots[Index], Tolerance);
        }
        TestTrue(FString::Printf(TEXT("Losing down to %d keeps the stable formation prefix"), Count), bStablePrefix);
        PreviousSlots = Slots;
    }

    // 放大首领时也要为其真实碰撞体留空，不能只按小鱼尺寸决定防御间距。
    {
        FEnemyWorld LargeLeaderScene;
        LargeLeaderScene.Leader->Body->SetSphereRadius(260.f, false);
        LargeLeaderScene.School->SetEnemyTestFollowers(16, LargeLeaderScene.Leader->GetActorLocation());
        LargeLeaderScene.School->SetFormation(EFishFormation::Defense);
        const double LargeClearance = double(LargeLeaderScene.Leader->Body->GetScaledSphereRadius())
            + double(LargeLeaderScene.School->GetFishCollisionRadius());
        bool bLeaderHasRoom = true;
        for (const FVector& Slot : LargeLeaderScene.School->GetFormationLocalSlots())
        {
            bLeaderHasRoom &= Slot.Size() + Tolerance >= LargeClearance;
        }
        TestTrue(TEXT("A larger leader retains collider clearance inside defense"), bLeaderHasRoom);
    }

    // 正常水域中实际游动归位，检查首领居中而不只是目标点数学上对称。
    {
        FEnemyWorld MovingScene;
        MovingScene.School->bDrawFollowState = false;
        MovingScene.School->bDrawFormationTrail = false;
        MovingScene.School->SetEnemyTestFollowers(16, MovingScene.Leader->GetActorLocation());
        MovingScene.School->SetFormation(EFishFormation::Defense);
        for (int32 Frame = 0; Frame < 900; ++Frame)
        {
            MovingScene.Leader->Tick(1.f / 60.f);
            MovingScene.School->Tick(1.f / 60.f);
        }
        FVector Center = FVector::ZeroVector;
        FBox Bounds(EForceInit::ForceInit);
        for (const FBoid3DState& State : MovingScene.School->GetStates())
        {
            Center += State.Position;
            Bounds += State.Position;
        }
        Center /= double(MovingScene.School->GetFollowerCount());
        TestEqual(TEXT("All sixteen fish remain following after settling"), MovingScene.School->GetActiveFollowerCount(), 16);
        TestTrue(TEXT("Actual swimming followers center around the moving leader"),
            FVector::Distance(Center, MovingScene.Leader->GetActorLocation()) < RequiredSpacing * 0.3);
        TestTrue(TEXT("Actual swimming bounds center around the moving leader"),
            FVector::Distance(Bounds.GetCenter(), MovingScene.Leader->GetActorLocation()) < RequiredSpacing * 0.3);
    }

    // 流线体继续排在首领后方；防御的居中修复不得改变其头部间隔或保护倍率。
    for (int32 Count : { 1, 2, 3, 16, 48, 512 })
    {
        Scene.School->SetEnemyTestFollowers(Count, Scene.Leader->GetActorLocation());
        Scene.School->SetFormation(EFishFormation::Streamlined);
        const auto& Slots = Scene.School->GetFormationLocalSlots();
        TestEqual(TEXT("Streamlined retains all follower slots"), Slots.Num(), Count);
        bool bBehindLeader = true;
        for (const FVector& Slot : Slots) { bBehindLeader &= Slot.X <= -Gap + Tolerance; }
        TestTrue(FString::Printf(TEXT("%d streamlined slots remain behind the leader gap"), Count), bBehindLeader);
        TestTrue(TEXT("Streamlined does not gain defense predation protection"),
            FMath::IsNearlyEqual(Scene.School->GetPredationLossMultiplier(), 1.f));
        TestTrue(TEXT("Streamlined does not gain defense scatter protection"),
            FMath::IsNearlyEqual(Scene.School->GetScatterMultiplier(), 1.f));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFishLeaderDeathCoreTest, "Holon.Enemies.LeaderDeathCore",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// [回归测试] 死亡停止游动但保留 Pawn；重复命中幂等，重置可以恢复。
bool FFishLeaderDeathCoreTest::RunTest(const FString& Parameters)
{
    FEnemyWorld Scene;
    const FVector Before = Scene.Leader->GetActorLocation();
    TestTrue(TEXT("First lethal hit marks the leader dead"), Scene.Leader->KillByEnemy(nullptr));
    TestTrue(TEXT("Leader exposes its dead state"), Scene.Leader->IsDead());
    TestTrue(TEXT("Death retains the actor for camera and school references"), IsValid(Scene.Leader));
    TestTrue(TEXT("Dead leader reports zero actual velocity"), Scene.Leader->GetVelocity().IsZero());
    TestFalse(TEXT("Repeated hits cannot fire death twice"), Scene.Leader->KillByEnemy(nullptr));
    Scene.Leader->SetSteeringInput(FVector::RightVector, 1.);
    Scene.Leader->Tick(0.1f);
    TestTrue(TEXT("Dead leader stays at the hit position"), Scene.Leader->GetActorLocation().Equals(Before));
    TestEqual(TEXT("Dead leader ignores steering"), Scene.Leader->GetPitchInput(), 0.);
    int32 Id = INDEX_NONE;
    TestFalse(TEXT("A delayed recruitment cannot resurrect the dead school"),
        Scene.School->AddFishToSchool(Before, FVector::ForwardVector, Id));
    Scene.Leader->ResetLeader();
    TestFalse(TEXT("Reset clears the dead state"), Scene.Leader->IsDead());
    TestTrue(TEXT("Reset restores original actor collision"), Scene.Leader->GetActorEnableCollision());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFishLeaderPredationTest, "Holon.Enemies.UnprotectedLeader",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// [回归测试] 空鱼群仍能被追击；只有真实捕食命中致死，吸力范围不等于嘴部。
bool FFishLeaderPredationTest::RunTest(const FString& Parameters)
{
    {
        FEnemyWorld Scene;
        Scene.Cluster(0);
        auto* Enemy = Scene.Enemy<AFishSmallEnemy>();
        TestTrue(TEXT("Small enemy targets an unprotected leader"), Enemy->RequestAttack());
        Scene.TickEnemy(Enemy, 70);
        TestTrue(TEXT("Small capture sweep kills an unprotected leader"), Scene.Leader->IsDead());
        const int32 Attacks = Enemy->AttackCount;
        Scene.TickEnemy(Enemy, 240);
        TestEqual(TEXT("Enemies stop attacking after death"), Enemy->AttackCount, Attacks);
    }
    {
        FEnemyWorld Scene;
        Scene.Cluster(0);
        auto* Enemy = Scene.Enemy<AFishSmallEnemy>();
        Enemy->AttackSpeed = 100000.f;
        Enemy->RequestAttack();
        Scene.TickEnemy(Enemy, 24);
        TestTrue(TEXT("A fast attack cannot tunnel through the leader between frames"), Scene.Leader->IsDead());
    }
    {
        FEnemyWorld Scene;
        Scene.Cluster(0);
        auto* Enemy = Scene.Enemy<AFishChargeEnemy>();
        TestTrue(TEXT("Charge targets an empty school leader"), Enemy->RequestAttack());
        Scene.TickEnemy(Enemy, 100);
        TestTrue(TEXT("Charge capture sweep kills on direct contact"), Scene.Leader->IsDead());
    }
    {
        FEnemyWorld Scene;
        Scene.Cluster(0);
        Scene.Leader->SetActorLocation(FVector(1000., 0., 1000.));
        auto* Enemy = Scene.Enemy<AFishSuctionEnemy>();
        TestTrue(TEXT("Whale targets an unprotected leader"), Enemy->RequestAttack());
        Scene.TickEnemy(Enemy, 95);
        TestFalse(TEXT("Suction influence alone is not a lethal hit"), Scene.Leader->IsDead());
        Scene.Leader->SetActorLocation(Enemy->GetMouthPosition() + FVector(50., 0., 0.));
        Scene.TickEnemy(Enemy, 5);
        TestTrue(TEXT("Whale mouth contact is lethal"), Scene.Leader->IsDead());
    }
    {
        FEnemyWorld Scene;
        Scene.Cluster(0);
        auto* Enemy = Scene.Enemy<AFishSmallEnemy>();
        Enemy->RequestAttack();
        Scene.TickEnemy(Enemy, 22);
        Scene.Leader->SetActorLocation(FVector(500., 2000., 1000.));
        Scene.TickEnemy(Enemy, 50);
        TestFalse(TEXT("A missed attack never kills by proximity or lock-on alone"), Scene.Leader->IsDead());
    }
    {
        FEnemyWorld Scene;
        Scene.Cluster(0);
        Scene.Leader->CruiseSpeed = 800.f;
        Scene.Leader->ResetLeader();
        auto* Enemy = Scene.Enemy<AFishSmallEnemy>();
        Enemy->RequestAttack();
        Scene.TickEnemy(Enemy, 80);
        TestFalse(TEXT("An empty school cannot grant group speed protection"), Enemy->bSpeedEvaded);
        TestTrue(TEXT("Speed alone cannot negate a real hit on the lone leader"), Scene.Leader->IsDead());
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFishLeaderLastFollowerGraceTest, "Holon.Enemies.LastFollowerGrace",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// [回归测试] 吃掉最后一鱼不连杀；重新招到鱼后，本次攻击也不能重复结算首领。
bool FFishLeaderLastFollowerGraceTest::RunTest(const FString& Parameters)
{
    {
        FEnemyWorld Scene;
        Scene.Cluster(1);
        auto* Enemy = Scene.Enemy<AFishSmallEnemy>();
        Enemy->RequestAttack();
        Scene.TickEnemy(Enemy, 70);
        TestEqual(TEXT("The last follower is eaten"), Scene.School->GetFollowerCount(), 0);
        TestFalse(TEXT("Losing the last follower does not kill on the same strike"), Scene.Leader->IsDead());
        Enemy->ResetEnemy();
        TestTrue(TEXT("A new attack can target the now-unprotected leader"), Enemy->RequestAttack());
        Scene.TickEnemy(Enemy, 70);
        TestTrue(TEXT("The next successful strike is lethal"), Scene.Leader->IsDead());
    }
    {
        FEnemyWorld Scene;
        Scene.Cluster(1);
        auto* Enemy = Scene.Enemy<AFishChargeEnemy>();
        Enemy->RequestAttack();
        Scene.TickEnemy(Enemy, 110);
        TestEqual(TEXT("Charge can eat the final follower"), Scene.School->GetFollowerCount(), 0);
        TestFalse(TEXT("The continuing charge does not also kill the leader"), Scene.Leader->IsDead());
    }
    {
        FEnemyWorld Scene;
        Scene.Cluster(1, 210.f, 350.);
        Scene.Leader->SetActorLocation(FVector(350., 0., 1000.));
        auto* Enemy = Scene.Enemy<AFishSuctionEnemy>();
        Enemy->RequestAttack();
        Scene.TickEnemy(Enemy, 110);
        TestEqual(TEXT("Whale eats the final follower"), Scene.School->GetFollowerCount(), 0);
        TestFalse(TEXT("The same suction does not also swallow the leader"), Scene.Leader->IsDead());
    }
    {
        FEnemyWorld Scene;
        Scene.Cluster(0);
        auto* Enemy = Scene.Enemy<AFishSmallEnemy>();
        Enemy->RequestAttack();
        Scene.Cluster(1);
        Scene.TickEnemy(Enemy, 70);
        TestEqual(TEXT("A fish recruited during the warning can be consumed"), Scene.School->GetFollowerCount(), 0);
        TestFalse(TEXT("Recruitment cancels leader lethality for the entire attack"), Scene.Leader->IsDead());
    }
    return true;
}

#endif
