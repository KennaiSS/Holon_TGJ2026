#if WITH_DEV_AUTOMATION_TESTS

#include "Boids3DLabActors.h"
#include "Camera/CameraComponent.h"
#include "Components/BoxComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/World.h"
#include "GameFramework/SpringArmComponent.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLeaderMouseTest, "Holon.Leader3D.MouseSteering",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLeaderMouseTest::RunTest(const FString& Parameters)
{
    const FVector2D Centre(640., 360.);
    const auto Input = [&Centre](const FVector2D& Offset)
    {
        return ABoids3DPlayerController::ComputePitchInput(Centre + Offset, Centre,
            FVector2D(1280., 720.), 24., 0.35, 1.);
    };
    TestTrue(TEXT("Centre is neutral"), FMath::IsNearlyZero(Input(FVector2D::ZeroVector)));
    TestTrue(TEXT("Dead zone is neutral"), FMath::IsNearlyZero(Input(FVector2D(23., -23.))));
    TestTrue(TEXT("Horizontal cursor movement does not change pitch"),
        FMath::IsNearlyZero(Input(FVector2D(100., 0.))) && FMath::IsNearlyZero(Input(FVector2D(-100., 0.))));
    TestTrue(TEXT("Above climbs"), Input(FVector2D(0., -100.)) > 0.);
    TestTrue(TEXT("Below dives"), Input(FVector2D(0., 100.)) < 0.);
    TestTrue(TEXT("Further vertical offset gives more pitch"), Input(FVector2D(0., -150.)) > Input(FVector2D(0., -75.)));
    TestTrue(TEXT("Pitch input saturates"), FMath::IsNearlyEqual(Input(FVector2D(0., -10000.)), 1.)
        && FMath::IsNearlyEqual(Input(FVector2D(0., 10000.)), -1.));
    TestTrue(TEXT("Horizontal aim does not affect climb input"), FMath::IsNearlyEqual(Input(FVector2D(100., -100.)),
        Input(FVector2D(-100., -100.))));
    TestTrue(TEXT("Invalid viewport is neutral"), FMath::IsNearlyZero(ABoids3DPlayerController::ComputePitchInput(
        Centre, Centre, FVector2D::ZeroVector, 24., 0.35, 1.)));
    const double LowResolution = ABoids3DPlayerController::ComputePitchInput(
        FVector2D(400., 135.), FVector2D(320., 180.), FVector2D(640., 360.), 0., 0.35, 1.);
    const double HighResolution = ABoids3DPlayerController::ComputePitchInput(
        FVector2D(800., 270.), Centre, FVector2D(1280., 720.), 0., 0.35, 1.);
    TestTrue(TEXT("Screen scaling preserves input"), FMath::IsNearlyEqual(LowResolution, HighResolution));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLeaderMovementTest, "Holon.Leader3D.MovementCollisionAndReset",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLeaderMovementTest::RunTest(const FString& Parameters)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    if (!TestNotNull(TEXT("Test world"), World)) { return false; }
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    const FVector Start(0., 0., 600.);
    auto* Leader = World->SpawnActor<ABoids3DLeaderPawn>(Start, FRotator::ZeroRotator, Spawn);
    if (!TestNotNull(TEXT("Leader"), Leader)) { World->DestroyWorld(false); return false; }

    auto* Boom = NewObject<USpringArmComponent>(Leader);
    Boom->SetupAttachment(Leader->GetRootComponent());
    Boom->SetRelativeRotation(FRotator(-55., 0., 0.));
    Leader->AddInstanceComponent(Boom);
    Boom->RegisterComponent();
    auto* Camera = NewObject<UCameraComponent>(Leader);
    Camera->SetupAttachment(Boom, USpringArmComponent::SocketName);
    Camera->SetProjectionMode(ECameraProjectionMode::Orthographic);
    Leader->AddInstanceComponent(Camera);
    Camera->RegisterComponent();
    Leader->DispatchBeginPlay();
    const FRotator CameraRotation = Camera->GetComponentRotation();

    const float Step = 1.f / 60.f;
    const auto Tick = [Leader, Step](int32 Count)
    {
        for (int32 Index = 0; Index < Count; ++Index) { Leader->Tick(Step); }
    };
    Leader->SetSteeringInput(FVector::RightVector, 1.);
    Tick(1);
    TestTrue(TEXT("Yaw rate is limited"), FMath::IsNearlyEqual(Leader->GetActorRotation().Yaw, double(Leader->TurnRate * Step), 0.001));
    TestTrue(TEXT("Pitch rate is limited"), FMath::IsNearlyEqual(Leader->GetActorRotation().Pitch, double(Leader->PitchTurnRate * Step), 0.001));
    Tick(90);
    TestTrue(TEXT("Horizontal aim reaches its target"), FMath::IsNearlyEqual(Leader->GetActorRotation().Yaw, 90., 0.001));
    Tick(30);
    TestTrue(TEXT("Fish stops turning after facing the target"), FMath::IsNearlyEqual(Leader->GetActorRotation().Yaw, 90., 0.001));
    TestTrue(TEXT("Leader actually climbs"), Leader->GetActorLocation().Z > Start.Z + 100. && Leader->GetVelocity().Z > 20.);
    TestTrue(TEXT("Pitch is capped"), FMath::IsNearlyEqual(Leader->GetActorRotation().Pitch, double(Leader->MaxPitch), 0.001));
    TestTrue(TEXT("Cruise speed is preserved"), FMath::IsNearlyEqual(Leader->GetVelocity().Size(), double(Leader->CruiseSpeed), 0.01));
    TestTrue(TEXT("Camera stays steady"), Camera->GetComponentRotation().Equals(CameraRotation, 0.01));

    Leader->SetSteeringInput(FVector::RightVector, -1.);
    Tick(120);
    TestTrue(TEXT("Leader actually dives"), Leader->GetVelocity().Z < -20.);
    TestTrue(TEXT("Diving preserves horizontal aim"), FMath::IsNearlyEqual(Leader->GetActorRotation().Yaw, 90., 0.001));
    Leader->SetSteeringInput(FVector::ZeroVector, 0.);
    Tick(60);
    TestTrue(TEXT("Neutral levels the fish"), FMath::Abs(Leader->GetActorRotation().Pitch) < 0.001);
    TestTrue(TEXT("Neutral keeps forward swimming"), Leader->GetVelocity().Size() > 200. && FMath::Abs(Leader->GetVelocity().Z) < 0.001);

    Leader->SetSteeringInput(FVector::LeftVector, 0.);
    Tick(1);
    Leader->ResetLeader();
    TestTrue(TEXT("Reset restores position"), Leader->GetActorLocation().Equals(Start));
    TestTrue(TEXT("Reset restores level heading"), Leader->GetActorRotation().IsNearlyZero());
    TestTrue(TEXT("Reset clears pitch input"), FMath::IsNearlyZero(Leader->GetPitchInput()));
    TestTrue(TEXT("Reset clears distance"), Leader->GetTravelledDistance() == 0.);
    Tick(1);
    TestTrue(TEXT("Reset clears the previous heading target"), FMath::Abs(Leader->GetActorRotation().Yaw) < 0.001);

    Leader->SetActorRotation(FRotator(0., 179., 0.));
    Leader->SetSteeringInput(FRotator(0., -179., 0.).Vector(), 0.);
    Tick(1);
    TestTrue(TEXT("Heading takes the shortest turn across 180 degrees"),
        FMath::Abs(FMath::FindDeltaAngleDegrees(Leader->GetActorRotation().Yaw, -179.)) < 0.001);
    Leader->ResetLeader();
    Leader->SetSteeringInput(FVector(10., 10., 0.), 0.);
    Tick(1);
    const double NearTargetYaw = Leader->GetActorRotation().Yaw;
    Leader->ResetLeader();
    Leader->SetSteeringInput(FVector(1000., 1000., 0.), 0.);
    Tick(1);
    TestTrue(TEXT("Target distance does not change turning speed"),
        FMath::IsNearlyEqual(Leader->GetActorRotation().Yaw, NearTargetYaw, 0.001));

    Leader->ResetLeader();
    Leader->SetActorLocation(FVector(0., 0., 1500.));
    Leader->SetSteeringInput(FVector::ForwardVector, 1.);
    Tick(120);
    TestTrue(TEXT("Upper water boundary blocks climbing"), Leader->GetActorLocation().Z <= 1549.01);
    Leader->ResetLeader();
    Leader->SetActorLocation(FVector(0., 0., 100.));
    Leader->SetSteeringInput(FVector::ForwardVector, -1.);
    Tick(120);
    TestTrue(TEXT("Lower water boundary blocks diving"), Leader->GetActorLocation().Z >= 50.99);

    Leader->ResetLeader();
    AActor* Wall = World->SpawnActor<AActor>();
    auto* Box = NewObject<UBoxComponent>(Wall);
    Wall->SetRootComponent(Box);
    Box->SetBoxExtent(FVector(20., 400., 600.));
    Box->SetCollisionProfileName(TEXT("BlockAll"));
    Box->RegisterComponent();
    Wall->SetActorLocation(FVector(300., 0., 600.));
    Leader->SetSteeringInput(FVector::ForwardVector, 0.75);
    Tick(120);
    TestTrue(TEXT("Wall blocks forward movement"), Leader->GetActorLocation().X < 230.01);
    TestTrue(TEXT("Fish can slide upward along the wall"), Leader->GetActorLocation().Z > Start.Z + 150.);
    TestTrue(TEXT("Camera is steady after reset and collisions"), Camera->GetComponentRotation().Equals(CameraRotation, 0.01));
    World->DestroyWorld(false);
    return true;
}

#endif
