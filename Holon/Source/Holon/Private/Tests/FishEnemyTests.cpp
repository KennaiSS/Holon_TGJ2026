#if WITH_DEV_AUTOMATION_TESTS

#include "FishEnemyActors.h"
#include "Components/InputComponent.h"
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

#endif
