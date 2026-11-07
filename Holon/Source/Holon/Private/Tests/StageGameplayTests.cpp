#if WITH_DEV_AUTOMATION_TESTS

#include "Boids3DLabActors.h"
#include "FishEnemyActors.h"
#include "Components/InputComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerInput.h"
#include "Input/Events.h"
#include "InputKeyEventArgs.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"

namespace
{
    class FStageFormationInputCommand : public IAutomationLatentCommand
    {
    public:
        explicit FStageFormationInputCommand(FAutomationTestBase* InTest) : Test(InTest) {}
        bool Update() override
        {
            if (!World.IsValid())
            {
                for (const FWorldContext& Context : GEngine->GetWorldContexts())
                {
                    if (Context.World() && Context.World()->IsGameWorld() && Context.World()->GetAuthGameMode())
                    {
                        World = Context.World();
                        break;
                    }
                }
                if (!World.IsValid())
                {
                    if (FPlatformTime::Seconds() - Started > 20.) { Test->AddError(TEXT("No playable stage world")); return true; }
                    return false;
                }
                Player = Cast<ABoids3DPlayerController>(UGameplayStatics::GetPlayerController(World.Get(), 0));
                for (TActorIterator<ABoids3DSchoolActor> It(World.Get()); It; ++It) { School = *It; break; }
                if (!Test->TestNotNull(TEXT("Stage uses the fish controller"), Player.Get())
                    || !Test->TestNotNull(TEXT("Stage has a school"), School.Get())) { return true; }
                for (TActorIterator<AFishEnemyActor> It(World.Get()); It; ++It) { It->SetAttacksEnabled(false); }
                if (auto* Leader = Cast<ABoids3DLeaderPawn>(Player->GetPawn()))
                {
                    Leader->CruiseSpeed = 0.f;
                    School->SetEnemyTestFollowers(30, Leader->GetActorLocation());
                }
                ChangedAt = FPlatformTime::Seconds();
                return false;
            }
            if (FPlatformTime::Seconds() - ChangedAt < (Index < 0 ? 1. : 0.15)) { return false; }
            const FKey Keys[] = { EKeys::Two, EKeys::Three, EKeys::One };
            const EFishFormation Expected[] = { EFishFormation::Streamlined, EFishFormation::Defense, EFishFormation::Line };
            if (Index >= 0)
            {
                FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(Keys[Index], FModifierKeysState(), 0, false, 0, 0));
                Test->TestEqual(FString::Printf(TEXT("%s key %s selects formation through the game viewport"), *World->GetName(), *Keys[Index].ToString()), int32(School->CurrentFormation), int32(Expected[Index]));
                if (School->CurrentFormation != Expected[Index])
                {
                    auto* Input = Player->FindComponentByClass<UInputComponent>();
                    if (Input && Player->PlayerInput)
                    {
                        Player->PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(Keys[Index], IE_Pressed, 1.f));
                        Player->PlayerInput->ProcessInputStack({ Input }, 1.f / 60.f, false);
                        Player->PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(Keys[Index], IE_Released, 0.f));
                        Player->PlayerInput->ProcessInputStack({ Input }, 1.f / 60.f, false);
                        UE_LOG(LogTemp, Display, TEXT("STAGE_FORMATION_DIAG stage=%s direct=%d tick=%d ignored=%d bindings=%d"), *World->GetName(), int32(School->CurrentFormation), Player->IsActorTickEnabled(), Player->IsMoveInputIgnored(), Input->KeyBindings.Num());
                    }
                }
            }
            if (++Index >= 3) { return true; }
            if (!Test->TestTrue(TEXT("Slate input is available"), FSlateApplication::IsInitialized())) { return true; }
            FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(Keys[Index], FModifierKeysState(), 0, false, 0, 0));
            ChangedAt = FPlatformTime::Seconds();
            return false;
        }
    private:
        FAutomationTestBase* Test;
        TWeakObjectPtr<UWorld> World;
        TWeakObjectPtr<ABoids3DPlayerController> Player;
        TWeakObjectPtr<ABoids3DSchoolActor> School;
        double Started = FPlatformTime::Seconds();
        double ChangedAt = 0.;
        int32 Index = -1;
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStageFormationControlsTest, "Holon.Stages.FormationControls",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FStageFormationControlsTest::RunTest(const FString&)
{
    ADD_LATENT_AUTOMATION_COMMAND(FStageFormationInputCommand(this));
    return true;
}

#endif
