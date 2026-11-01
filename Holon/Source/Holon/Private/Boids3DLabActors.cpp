#include "Boids3DLabActors.h"
#include "Boids2DMath.h"
#include "Camera/CameraComponent.h"
#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Components/InputComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/SpringArmComponent.h"
#include "HAL/FileManager.h"
#include "InputCoreTypes.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"
#include "UObject/ConstructorHelpers.h"

DEFINE_LOG_CATEGORY_STATIC(LogFishBoids3D, Log, All);

namespace
{
    // [DEBUG] 只有明确指定开关的独立测试进程才自动控制、截图或退出。
    bool Is3DSmoke()
    {
        return FParse::Param(FCommandLine::Get(), TEXT("FishBoids3DSmoke"))
            || FParse::Param(FCommandLine::Get(), TEXT("FishBoids3DScreenshot"));
    }

    
}

ABoids3DLeaderPawn::ABoids3DLeaderPawn()
{
    PrimaryActorTick.bCanEverTick = true;
    AutoPossessAI = EAutoPossessAI::Disabled;
    AIControllerClass = nullptr;
    Body = CreateDefaultSubobject<USphereComponent>(TEXT("Body3D"));
    SetRootComponent(Body);
    Body->InitSphereRadius(50.f);
    Body->SetCollisionProfileName(TEXT("Pawn"));
    Body->SetCanEverAffectNavigation(false);
    VisualMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("LeaderCone3D"));
    VisualMesh->SetupAttachment(Body);
    VisualMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    VisualMesh->SetRelativeRotation(FRotator(-90.f, 0.f, 0.f));
    VisualMesh->SetRelativeScale3D(FVector(0.38, 0.38, 0.90));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cone(TEXT("/Engine/BasicShapes/Cone.Cone"));
    if (Cone.Succeeded()) { VisualMesh->SetStaticMesh(Cone.Object); }

   

}

void ABoids3DLeaderPawn::BeginPlay()
{
    Super::BeginPlay();
    InitialLocation = GetActorLocation();
    bInitialized = true;
    OrthoBoom = FindComponentByClass<USpringArmComponent>();
    OrthoCamera = FindComponentByClass<UCameraComponent>();

    if (IsValid(OrthoBoom))
    {
        const FRotator ViewRotation = OrthoBoom->GetComponentRotation();
        OrthoBoom->SetUsingAbsoluteRotation(true);
        OrthoBoom->SetWorldRotation(ViewRotation);
        OrthoBoom->bUsePawnControlRotation = false;
        OrthoBoom->bInheritPitch = false;
        OrthoBoom->bInheritYaw = false;
        OrthoBoom->bInheritRoll = false;
    }
    if (IsValid(OrthoCamera)) { OrthoCamera->bUsePawnControlRotation = false; }
    ResetLeader();

    if (!IsValid(OrthoBoom) || !IsValid(OrthoCamera))
    {
        UE_LOG(LogFishBoids3D, Warning,
            TEXT("Leader needs Blueprint SpringArm and Camera components. Use BP_FishLeader."));//蓝图名称
    }
}

void ABoids3DLeaderPawn::SetSteeringInput(const FVector& Direction, double ClimbInput)
{
    const FVector PlanarDirection(Direction.X, Direction.Y, 0.);
    if (!PlanarDirection.ContainsNaN() && !PlanarDirection.IsNearlyZero())
    {
        DesiredDirection = PlanarDirection.GetSafeNormal();
    }
    PitchInput = FMath::IsFinite(ClimbInput) ? FMath::Clamp(ClimbInput, -1., 1.) : 0.;
}

void ABoids3DLeaderPawn::ResetLeader()
{
    if (!bInitialized) { InitialLocation = GetActorLocation(); bInitialized = true; }
    SetActorLocation(InitialLocation);
    SetActorRotation(FRotator::ZeroRotator);
    DesiredDirection = FVector::ForwardVector;
    PitchInput = 0.;
    ActualVelocity = FVector(CruiseSpeed, 0., 0.);
    TravelledDistance = AccumulatedTurn = 0.;
}

void ABoids3DLeaderPawn::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (DeltaSeconds <= 0.f || !FMath::IsFinite(DeltaSeconds)) { return; }
    const float Step = FMath::Min(DeltaSeconds, 0.133333f);
    const FRotator Current = GetActorRotation();
    const double YawLimit = FMath::Max(0.f, TurnRate) * Step;
    const double PitchLimit = FMath::Max(0.f, PitchTurnRate) * Step;
    const double PitchMaximum = FMath::Clamp(MaxPitch, 0.f, 85.f);
    const double DeltaYaw = FMath::FindDeltaAngleDegrees(Current.Yaw, DesiredDirection.Rotation().Yaw);
    const double YawStep = FMath::Clamp(DeltaYaw, -YawLimit, YawLimit);
    const double TargetPitch = PitchInput * PitchMaximum;
    const double PitchStep = FMath::Clamp(TargetPitch - Current.Pitch, -PitchLimit, PitchLimit);
    SetActorRotation(FRotator(FMath::Clamp(Current.Pitch + PitchStep, -PitchMaximum, PitchMaximum),
        Current.Yaw + YawStep, 0.));
    AccumulatedTurn += FMath::Abs(YawStep) + FMath::Abs(PitchStep);
    const FVector Before = GetActorLocation();
    const FVector Velocity = GetActorForwardVector() * FMath::Max(0.f, CruiseSpeed);
    const FVector End = Before + Velocity * Step;
    FBoids3DEnvironmentSettings LeaderBounds = Environment;
    LeaderBounds.Radius = Body->GetScaledSphereRadius();
    FCollisionQueryParams Params(SCENE_QUERY_STAT(FishBoids3DLeader), false, this);
    const auto Move = FishBoids3DEnvironment::Move(*GetWorld(), Before, End, Velocity, LeaderBounds, Params);
    SetActorLocation(Move.Position, false);
    ActualVelocity = (GetActorLocation() - Before) / DeltaSeconds;
    TravelledDistance += FVector::Distance(Before, GetActorLocation());
}

// 实例只负责显示和投影；每条鱼的阻挡由三维查询球统一处理。
ABoids3DSchoolActor::ABoids3DSchoolActor()
{
    PrimaryActorTick.bCanEverTick = true;
    FishInstances = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("FollowerCones3D"));
    SetRootComponent(FishInstances);
    FishInstances->SetMobility(EComponentMobility::Movable);
    FishInstances->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    FishInstances->SetCanEverAffectNavigation(false);
    FishInstances->SetCastShadow(true);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cone(TEXT("/Engine/BasicShapes/Cone.Cone"));
    if (Cone.Succeeded()) { FishInstances->SetStaticMesh(Cone.Object); }
}

// [编辑器预览] 放置或调整参数时显示真实高度分布，便于布置障碍。
void ABoids3DSchoolActor::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    if (GetWorld() && !GetWorld()->IsGameWorld()) { ResetSchool(); }
}

// 找到唯一首领并规定更新顺序；命令行测试开关不会影响普通 Play。
void ABoids3DSchoolActor::BeginPlay()
{
    Super::BeginPlay();
    if (!IsValid(Leader))
    {
        for (TActorIterator<ABoids3DLeaderPawn> It(GetWorld()); It; ++It) { Leader = *It; break; }
    }
    if (IsValid(Leader)) { AddTickPrerequisiteActor(Leader); }
    bSmoke = Is3DSmoke();
    bScreenshot = FParse::Param(FCommandLine::Get(), TEXT("FishBoids3DScreenshot"));
    ResetSchool();
    if (Leader) { SmokePreviousRotation = Leader->GetActorRotation(); }
}

// 用固定随机种子在首领后方分层错开生成；高度参与算法而不是材质动画。
void ABoids3DSchoolActor::ResetSchool()
{
    Accumulator = SimulatedSeconds = 0.;
    ProbeQueries = 0;
    BlockedCount = 0;
    LeaderMinZ = BIG_NUMBER;
    LeaderMaxZ = -BIG_NUMBER;
    bSmokeLeaderValid = true;
    bSmokeClimbed = bSmokeDived = bSmokeLevelled = false;
    bHaveSmokeCameraRotation = false;
    bOrthoShot = bSteeringShot = bFinishedSmoke = false;
    if (Leader) { SmokePreviousRotation = Leader->GetActorRotation(); }
    States.Reset();
    FishInstances->ClearInstances();
    Directions = FishBoids3D::FibonacciDirections(Environment.DirectionCount);
    const int32 Count = FMath::Clamp(FishCount, 0, 512);//生成0条鱼
    NextFishId = Count;//第一条鱼编号为0
    Probes.SetNum(Count);
    NextProbeTime.SetNum(Count);
    AvoidanceSince.Init(-100., Count);
    CollisionFlags.Init(0, Count);
    VisualRotations.Init(FQuat::Identity, Count);
    FRandomStream Random(RandomSeed);
    const FVector Origin = Leader ? Leader->GetActorLocation() : FVector(0., 0., 350.);
    const FRotator Heading(0., Leader ? Leader->GetActorRotation().Yaw : 0., 0.);
    const FBox Bounds = FishBoids3DEnvironment::CenterBounds(Environment);
    for (int32 Index = 0; Index < Count; ++Index)
    {
        FBoid3DState State;
        State.Id = Index;
        const FVector Offset(-180. - (Index / 12) * 110. + Random.FRandRange(-18.f, 18.f),
            ((Index % 4) - 1.5) * 105. + Random.FRandRange(-15.f, 15.f),
            (((Index / 4) % 3) - 1.) * Settings.DepthSpread * 0.7 + Random.FRandRange(-20.f, 20.f));
        State.Position = Bounds.GetClosestPointTo(Origin + Heading.RotateVector(Offset));
        State.Forward = Heading.Vector();
        State.Velocity = State.Forward * 200.;
        States.Add(State);
        Probes[Index] = FBoids3DProbe();
        NextProbeTime[Index] = double(Index) / Count * Environment.ProbeInterval;
        FishInstances->AddInstance(FTransform(State.Position), true);
    }
    if (FollowerMaterial) { FishInstances->SetMaterial(0, FollowerMaterial); }
    UpdateInstances(1.f);
}

// [核心 BOIDS 调用] 共享快照先算全体的力；随后统一积分，并用世界碰撞约束真实位置。
void ABoids3DSchoolActor::SimulateStep(double Step)
{
    if (!Leader) { return; }
    FCollisionQueryParams Params(SCENE_QUERY_STAT(FishBoids3DFollowers), false, this);
    Params.AddIgnoredActor(Leader);
    Params.bFindInitialOverlaps = true;
    if (Directions.Num() != FMath::Clamp(Environment.DirectionCount, 8, 128))
    {
        Directions = FishBoids3D::FibonacciDirections(Environment.DirectionCount);
    }
    TArray<FVector, TInlineAllocator<128>> Forces;
    Forces.SetNum(States.Num());
    for (int32 Index = 0; Index < States.Num(); ++Index)
    {
        const auto& State = States[Index];
        if (Environment.bAvoidance && SimulatedSeconds >= NextProbeTime[Index])
        {
            const FVector Previous = Probes[Index].bThreat && SimulatedSeconds - AvoidanceSince[Index] < 0.35
                ? Probes[Index].Direction : FVector::ZeroVector;
            const bool bWasThreat = Probes[Index].bThreat;
            Probes[Index] = FishBoids3DEnvironment::Probe(*GetWorld(), State.Position, State.Forward,
                Directions, Previous, Environment, Params);
            ProbeQueries += Probes[Index].Queries;
            if (Probes[Index].bThreat && !bWasThreat) { AvoidanceSince[Index] = SimulatedSeconds; }
            NextProbeTime[Index] = SimulatedSeconds + FMath::Max(0.016f, Environment.ProbeInterval);
        }
        if (!Environment.bAvoidance) { Probes[Index] = FBoids3DProbe(); }
        FVector Force = FishBoids3D::ComputeAcceleration(Index, States, Leader->GetActorLocation(),
            Leader->GetVelocity(), Settings, SimulatedSeconds);
        if (Probes[Index].bThreat)
        {
            // [避障优先] 迫近障碍时降低群体/首领力，避免它们把避障方向抵消。
            const double Speed = Probes[Index].bHasClearDirection ? Settings.MaxSpeed
                : Settings.MaxSpeed * FMath::Clamp(Probes[Index].Clearance / Environment.LookAhead, 0., 0.5);
            Force = Force * 0.15 + (Probes[Index].Direction * Speed - State.Velocity) * 3.;
        }
        Forces[Index] = Force + FishBoids3DEnvironment::BoundaryForce(State.Position, State.Velocity, Environment);
    }
    BlockedCount = 0;
    for (int32 Index = 0; Index < States.Num(); ++Index)
    {
        FBoid3DState& State = States[Index];
        const FVector Start = State.Position;
        FishBoids3D::Integrate(State, Forces[Index], Settings, Step, Probes[Index].bThreat);
        const auto Move = FishBoids3DEnvironment::Move(*GetWorld(), Start, State.Position, State.Velocity, Environment, Params);
        State.Position = Move.Position;
        State.Velocity = Move.Velocity;
        if (!State.Velocity.IsNearlyZero()) { State.Forward = State.Velocity.GetSafeNormal(); }
        CollisionFlags[Index] = Move.bUnresolved ? 2 : (Move.BlockingHits > 0 ? 1 : 0);
        BlockedCount += CollisionFlags[Index] != 0 ? 1 : 0;
    }
    SimulatedSeconds += Step;
}

// 将真实 XYZ 状态写入网格，沿速度方向平滑俯仰；停止时保留原朝向。
void ABoids3DSchoolActor::UpdateInstances(float DeltaSeconds)
{
    if (States.IsEmpty()) {
        return;
    }
    TArray<FTransform> Transforms;
    Transforms.Reserve(States.Num());
    const FQuat ConeCorrection = FRotator(-90.f, 0.f, 0.f).Quaternion();
    for (int32 Index = 0; Index < States.Num(); ++Index)
    {
        const FQuat Target = FishBoids3D::FacingRotation(States[Index].Forward, VisualRotations[Index]);
        VisualRotations[Index] = FQuat::Slerp(VisualRotations[Index], Target, FMath::Clamp(DeltaSeconds * 10.f, 0.f, 1.f)).GetNormalized();
        Transforms.Emplace(VisualRotations[Index] * ConeCorrection, States[Index].Position, FVector(0.25, 0.25, 0.62));
    }
    FishInstances->BatchUpdateInstancesTransforms(0, Transforms, true, true, true);
}

// [DEBUG] 统计真实的 Z 范围，而不是从模型外观推测鱼群是否有厚度。
float ABoids3DSchoolActor::GetDepthSpan() const
{
    double Minimum = BIG_NUMBER, Maximum = -BIG_NUMBER;
    for (const auto& State : States) { Minimum = FMath::Min(Minimum, State.Position.Z); Maximum = FMath::Max(Maximum, State.Position.Z); }
    return States.IsEmpty() ? 0.f : float(Maximum - Minimum);
}

// [DEBUG] 计算三维跟随距离，帮助识别鱼群是否因避障永久散失。
float ABoids3DSchoolActor::GetMeanLeaderDistance() const
{
    if (!Leader || States.IsEmpty()) { return 0.f; }
    double Total = 0.;
    for (const auto& State : States) { Total += FVector::Distance(State.Position, Leader->GetActorLocation()); }
    return Total / States.Num();
}

// [DEBUG] C 显示全部碰撞球；V 仅显示前三条鱼的球面方向和选中的探路方向。
void ABoids3DSchoolActor::DrawDebug() const
{
    if (bDrawAvoidance)
    {
        const FBox Bounds(Environment.WaterMin, Environment.WaterMax);
        DrawDebugBox(GetWorld(), Bounds.GetCenter(), Bounds.GetExtent(), FColor::Cyan, false, 0.f);
    }
    for (int32 Index = 0; Index < States.Num(); ++Index)
    {
        const auto& State = States[Index];
        if (bDrawCollision)
        {
            const FColor Color = CollisionFlags[Index] == 2 ? FColor::Red : (CollisionFlags[Index] ? FColor::Orange : FColor::Green);
            DrawDebugSphere(GetWorld(), State.Position, Environment.Radius, 12, Color, false, 0.f, 0, 1.f);
        }
        if (bDrawAvoidance && Index < 3)
        {
            const FQuat Rotation = FishBoids3D::FacingRotation(State.Forward, VisualRotations[Index]);
            for (const FVector& Direction : Directions)
            {
                DrawDebugLine(GetWorld(), State.Position, State.Position + Rotation.RotateVector(Direction) * Environment.LookAhead,
                    FColor(30, 70, 85), false, 0.f, 0, 0.5f);
            }
            DrawDebugDirectionalArrow(GetWorld(), State.Position, State.Position + Probes[Index].Direction * Environment.LookAhead,
                20.f, Probes[Index].bThreat ? FColor::Yellow : FColor::Green, false, 0.f, 0, 2.f);
        }
    }
}

// 固定 60 Hz 模拟，单帧最多补八步；模型显示和调试每帧只更新一次。
void ABoids3DSchoolActor::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!Leader || DeltaSeconds <= 0.f) { return; }
    Accumulator = FMath::Min(Accumulator + DeltaSeconds, 8. / 60.);
    while (Accumulator >= 1. / 60. - 1.e-9) { SimulateStep(1. / 60.); Accumulator -= 1. / 60.; }
    UpdateInstances(DeltaSeconds);
    DrawDebug();
    if (bSmoke) { UpdateSmokeTest(); }
}

void ABoids3DSchoolActor::UpdateSmokeTest() 
{
    LeaderMinZ = FMath::Min(LeaderMinZ, Leader->GetActorLocation().Z);
    LeaderMaxZ = FMath::Max(LeaderMaxZ, Leader->GetActorLocation().Z);
    const FRotator Rotation = Leader->GetActorRotation();
    const double Step = FMath::Min(GetWorld()->GetDeltaSeconds(), 0.133333f);
    FBoids3DEnvironmentSettings LeaderEnvironment = Leader->Environment;
    LeaderEnvironment.Radius = Leader->Body->GetScaledSphereRadius();
    FCollisionQueryParams LeaderParams(SCENE_QUERY_STAT(FishBoids3DLeaderSmoke), false, Leader);
    bSmokeLeaderValid &= !Leader->GetActorLocation().ContainsNaN() && !Leader->GetVelocity().ContainsNaN()
        && FishBoids3DEnvironment::CenterBounds(LeaderEnvironment).IsInsideOrOn(Leader->GetActorLocation())
        && Leader->GetVelocity().Size() <= Leader->CruiseSpeed + 0.5
        && FMath::Abs(Rotation.Pitch) <= Leader->MaxPitch + 0.01
        && FMath::Abs(Rotation.Roll) < 0.01
        && FMath::Abs(FMath::FindDeltaAngleDegrees(SmokePreviousRotation.Yaw, Rotation.Yaw)) <= Leader->TurnRate * Step + 0.01
        && FMath::Abs(Rotation.Pitch - SmokePreviousRotation.Pitch) <= Leader->PitchTurnRate * Step + 0.01
        && !GetWorld()->OverlapBlockingTestByChannel(Leader->GetActorLocation(), FQuat::Identity, ECC_Pawn,
            FCollisionShape::MakeSphere(LeaderEnvironment.Radius), LeaderParams);
    SmokePreviousRotation = Rotation;
    bSmokeClimbed |= Leader->GetVelocity().Z > 20.;
    bSmokeDived |= Leader->GetVelocity().Z < -20.;
    bSmokeLevelled |= SimulatedSeconds > 5.5 && SimulatedSeconds < 6.7
        && FMath::Abs(Leader->GetPitchInput()) < 0.001 && FMath::Abs(Rotation.Pitch) < 0.1;
    if (IsValid(Leader->OrthoCamera))
    {
        if (!bHaveSmokeCameraRotation)
        {
            SmokeCameraRotation = Leader->OrthoCamera->GetComponentRotation();
            bHaveSmokeCameraRotation = true;
        }
        bSmokeLeaderValid &= Leader->OrthoCamera->GetComponentRotation().Equals(SmokeCameraRotation, 0.01);
    }
    if (bScreenshot)
    {
        const FString Directory = FPaths::ProjectSavedDir() / TEXT("Screenshots");
        IFileManager::Get().MakeDirectory(*Directory, true);
        if (!bOrthoShot && SimulatedSeconds > 2.)
        {
            FScreenshotRequest::RequestScreenshot(Directory / TEXT("Boids3D_Ortho.png"), false, false);
            bOrthoShot = true;
        }
        if (!bSteeringShot && SimulatedSeconds > 3.5)
        {
            FScreenshotRequest::RequestScreenshot(Directory / TEXT("Boids3D_MouseSteering.png"), false, false);
            bSteeringShot = true;
        }
    }
    if (SimulatedSeconds < 9. || bFinishedSmoke) { return; }
    bFinishedSmoke = true;
    int32 Leaders = 0;
    for (TActorIterator<ABoids3DLeaderPawn> It(GetWorld()); It; ++It) { ++Leaders; }
    const auto* Player = Cast<ABoids3DPlayerController>(Leader->GetController());
    TArray<UCameraComponent*> Cameras;
    Leader->GetComponents(Cameras);
    bool bValid = States.Num() == FishCount && Leaders == 1 && Player && Player->GetPawn() == Leader
        && bSmokeLeaderValid && bSmokeClimbed && bSmokeDived && bSmokeLevelled && LeaderMaxZ - LeaderMinZ > 80.
        && GetDepthSpan() > 70. && ProbeQueries > 0 && GetMeanLeaderDistance() < 1200.
        && Leader->GetTravelledDistance() > 500. && Leader->GetAccumulatedTurn() > 20.
        && Cameras.Num() == 1
        && IsValid(Leader->OrthoCamera)
        && Leader->OrthoCamera->IsActive()
        && Leader->OrthoCamera->ProjectionMode == ECameraProjectionMode::Orthographic;
    FCollisionQueryParams Params;
    Params.AddIgnoredActor(this);
    Params.AddIgnoredActor(Leader);
    for (int32 Index = 0; Index < States.Num(); ++Index)
    {
        const auto& State = States[Index];
        bValid &= !State.Position.ContainsNaN() && !State.Velocity.ContainsNaN()
            && State.Velocity.Size() <= Settings.MaxSpeed + 0.1 && CollisionFlags[Index] != 2
            && FishBoids3DEnvironment::CenterBounds(Environment).IsInsideOrOn(State.Position)
            && !GetWorld()->OverlapBlockingTestByChannel(State.Position, FQuat::Identity, ECC_Pawn,
                FCollisionShape::MakeSphere(Environment.Radius), Params);
    }
    if (bScreenshot)
    {
        bValid &= bOrthoShot && bSteeringShot && Player && Player->GetSuccessfulSteeringCount() > 300
            && IFileManager::Get().FileExists(*(FPaths::ProjectSavedDir() / TEXT("Screenshots/Boids3D_Ortho.png")))
            && IFileManager::Get().FileExists(*(FPaths::ProjectSavedDir() / TEXT("Screenshots/Boids3D_MouseSteering.png")));
    }
    UE_LOG(LogFishBoids3D, Display, TEXT("FISH_BOIDS_3D_%s count=%d leaders=%d depth=%.2f leader_z_span=%.2f leader_valid=%d climb=%d dive=%d level=%d cameras=%d orthographic=%d mouse_inputs=%d travel=%.2f turn=%.2f probes=%lld mean_distance=%.2f"),
        bValid ? TEXT("PASS") : TEXT("FAIL"), States.Num(), Leaders, GetDepthSpan(), LeaderMaxZ - LeaderMinZ,
        bSmokeLeaderValid, bSmokeClimbed, bSmokeDived, bSmokeLevelled, Cameras.Num(),
        IsValid(Leader->OrthoCamera)
        && Leader->OrthoCamera->ProjectionMode == ECameraProjectionMode::Orthographic,
        Player ? Player->GetSuccessfulSteeringCount() : 0, Leader->GetTravelledDistance(), Leader->GetAccumulatedTurn(),
        ProbeQueries, GetMeanLeaderDistance());
    if (bValid) { FPlatformMisc::RequestExit(false); }
    else { FPlatformMisc::RequestExitWithStatus(false, 1); }
}

// 与 TEST1 相同：显示鼠标，点击或移动鼠标均不需要按住某个操控键。
void ABoids3DPlayerController::BeginPlay()
{
    Super::BeginPlay();
    bShowMouseCursor = true;
    FInputModeGameAndUI Mode;
    Mode.SetHideCursorDuringCapture(false);
    Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
    SetInputMode(Mode);
}

void ABoids3DPlayerController::PlayerTick(float DeltaSeconds)
{
    Super::PlayerTick(DeltaSeconds);
    auto* Leader = Cast<ABoids3DLeaderPawn>(GetPawn());
    if (!Leader) { return; }
    FVector2D ScreenPosition;
    bool bHasScreenPosition = GetMousePosition(ScreenPosition.X, ScreenPosition.Y);
    if (Is3DSmoke())
    {
        SmokeTime += DeltaSeconds;
        int32 Width = 0, Height = 0;
        GetViewportSize(Width, Height);
        const FVector2D Targets[] = {{0.35, 0.70}, {-0.35, -0.70}, {0., 0.}, {0.25, 0.45}};
        const int32 Phase = FMath::Min(FMath::FloorToInt(SmokeTime / 2.25), 3);
        FVector2D Anchor;
        bHasScreenPosition = Width > 0 && Height > 0
            && ProjectWorldLocationToScreen(Leader->GetActorLocation(), Anchor);
        if (bHasScreenPosition)
        {
            const double Radius = FMath::Min(Width, Height) * SteeringRangeFraction;
            ScreenPosition = Anchor + FVector2D(Targets[Phase].X, -Targets[Phase].Y) * Radius;
        }
        if (!bHasScreenPosition)
        {
            Leader->SetSteeringInput(FVector(1., Targets[Phase].X, 0.), Targets[Phase].Y);
            return;
        }
    }
    if (!bHasScreenPosition || !SteerFromScreenPosition(ScreenPosition, Leader))
    {
        Leader->SetSteeringInput(FVector::ZeroVector, 0.);
    }
}

double ABoids3DPlayerController::ComputePitchInput(const FVector2D& ScreenPosition,
    const FVector2D& LeaderScreenPosition, const FVector2D& ViewportSize,
    double DeadZonePixels, double RangeFraction, double Sensitivity)
{
    if (ScreenPosition.ContainsNaN() || LeaderScreenPosition.ContainsNaN() || ViewportSize.ContainsNaN()
        || ViewportSize.X <= 0. || ViewportSize.Y <= 0. || !FMath::IsFinite(DeadZonePixels)
        || !FMath::IsFinite(RangeFraction) || !FMath::IsFinite(Sensitivity))
    {
        return 0.;
    }
    const double Radius = FMath::Max(1., FMath::Min(ViewportSize.X, ViewportSize.Y) * FMath::Clamp(RangeFraction, 0.01, 1.));
    const double DeadZone = FMath::Clamp(DeadZonePixels, 0., Radius - 1.);
    const double Offset = LeaderScreenPosition.Y - ScreenPosition.Y;
    return FMath::Sign(Offset) * FMath::Clamp((FMath::Abs(Offset) - DeadZone)
        / (Radius - DeadZone) * FMath::Max(0., Sensitivity), 0., 1.);
}

bool ABoids3DPlayerController::SteerFromScreenPosition(const FVector2D& ScreenPosition, ABoids3DLeaderPawn* Leader)
{
    if (!IsValid(Leader)) { return false; }
    int32 Width = 0, Height = 0;
    GetViewportSize(Width, Height);
    FVector2D Anchor;
    FVector Origin, Ray, CursorTarget;
    if (ScreenPosition.ContainsNaN() || Width <= 0 || Height <= 0
        || !ProjectWorldLocationToScreen(Leader->GetActorLocation(), Anchor)
        || !DeprojectScreenPositionToWorld(ScreenPosition.X, ScreenPosition.Y, Origin, Ray)
        || !FishBoids2D::ProjectRayToPlane(Origin, Ray, Leader->GetActorLocation().Z, CursorTarget))
    {
        return false;
    }
    FVector Heading = CursorTarget - Leader->GetActorLocation();
    if (Heading.SizeSquared2D() <= FMath::Square(HeadingDeadZone)) { Heading = FVector::ZeroVector; }
    Leader->SetSteeringInput(Heading, ComputePitchInput(ScreenPosition, Anchor, FVector2D(Width, Height),
        CursorDeadZone, SteeringRangeFraction, SteeringSensitivity));
    ++SuccessfulSteeringCount;
    return true;
}

// 只保留实验重置、碰撞观察及 Boids 规则开关；不再绑定相机切换或键盘游动。
void ABoids3DPlayerController::SetupInputComponent()
{
    Super::SetupInputComponent();
    InputComponent->BindKey(EKeys::R, IE_Pressed, this, &ABoids3DPlayerController::ResetExperiment);
    InputComponent->BindKey(EKeys::C, IE_Pressed, this, &ABoids3DPlayerController::ToggleCollision);
    InputComponent->BindKey(EKeys::V, IE_Pressed, this, &ABoids3DPlayerController::ToggleAvoidance);
    InputComponent->BindKey(EKeys::One, IE_Pressed, this, &ABoids3DPlayerController::ToggleSeparation);
    InputComponent->BindKey(EKeys::Two, IE_Pressed, this, &ABoids3DPlayerController::ToggleAlignment);
    InputComponent->BindKey(EKeys::Three, IE_Pressed, this, &ABoids3DPlayerController::ToggleCohesion);
    InputComponent->BindKey(EKeys::Four, IE_Pressed, this, &ABoids3DPlayerController::ToggleLeader);
}

// 找到当前世界里的三维鱼群，不会访问 TEST1 的二维类。
ABoids3DSchoolActor* ABoids3DPlayerController::FindSchool() const
{
    for (TActorIterator<ABoids3DSchoolActor> It(GetWorld()); It; ++It) { return *It; }
    return nullptr;
}

// [DEBUG] 重置首领后再生成跟随鱼，使两者回到同一个起点。
void ABoids3DPlayerController::ResetExperiment()
{
    SmokeTime = 0.;
    SuccessfulSteeringCount = 0;
    if (auto* Leader = Cast<ABoids3DLeaderPawn>(GetPawn())) { Leader->ResetLeader(); }
    if (auto* School = FindSchool()) { School->ResetSchool(); }
}

// [DEBUG] 切换检测球显示，不关闭碰撞。
void ABoids3DPlayerController::ToggleCollision()
{
    if (auto* School = FindSchool()) { School->bDrawCollision = !School->bDrawCollision; }
}

// [DEBUG] 切换前三条鱼的探路方向显示，不改变模拟。
void ABoids3DPlayerController::ToggleAvoidance()
{
    if (auto* School = FindSchool()) { School->bDrawAvoidance = !School->bDrawAvoidance; }
}

// [DEBUG] 1 键切换分离规则。
void ABoids3DPlayerController::ToggleSeparation()
{
    if (auto* School = FindSchool()) { School->Settings.bSeparation = !School->Settings.bSeparation; }
}

// [DEBUG] 2 键切换对齐规则。
void ABoids3DPlayerController::ToggleAlignment()
{
    if (auto* School = FindSchool()) { School->Settings.bAlignment = !School->Settings.bAlignment; }
}

// [DEBUG] 3 键切换聚合规则。
void ABoids3DPlayerController::ToggleCohesion()
{
    if (auto* School = FindSchool()) { School->Settings.bCohesion = !School->Settings.bCohesion; }
}

// [DEBUG] 4 键切换首领吸引，检查鱼群是否仍然跟随。
void ABoids3DPlayerController::ToggleLeader()
{
    if (auto* School = FindSchool()) { School->Settings.bLeaderAttraction = !School->Settings.bLeaderAttraction; }
}

void ABoids3DHUD::DrawHUD()
{
    Super::DrawHUD();
    if (!Canvas || !GEngine) { return; }
    ABoids3DSchoolActor* School = nullptr;
    for (TActorIterator<ABoids3DSchoolActor> It(GetWorld()); It; ++It) { School = *It; break; }
    if (!School || !School->Leader) { return; }
    const FLinearColor Color(0.85f, 0.94f, 1.f);
    DrawRect(FLinearColor(0.005f, 0.015f, 0.03f, 0.88f), 16, 16, 440, 226);
    DrawText(TEXT("HOLON / TEST 2 - C++ BOIDS 3D"), FLinearColor(1.f, 0.72f, 0.25f), 28, 26, GEngine->GetSmallFont(), 1.1f);
    const FString Lines[] = {
        TEXT("Camera: ORTHOGRAPHIC | lag follow"),
        TEXT("Aim toward mouse | above/below fish: climb/dive"),
        TEXT("Mouse near fish: level out and cruise"),
        TEXT("Auto cruise | R: reset | C: collision | V: rays"),
        FString::Printf(TEXT("Leader height: %.0f cm | pitch: %.0f deg"),
            School->Leader->GetActorLocation().Z, School->Leader->GetActorRotation().Pitch),
        FString::Printf(TEXT("Fish: %d | depth span: %.0f cm | touching: %d"), School->GetStates().Num(), School->GetDepthSpan(), School->GetBlockedCount()),
        FString::Printf(TEXT("1-4: rules | Fibonacci rays: %d"), School->Environment.DirectionCount),
        FString::Printf(TEXT("Probe queries: %lld | mean distance: %.0f"), School->GetProbeQueries(), School->GetMeanLeaderDistance())
    };
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(Lines); ++Index)
    {
        DrawText(Lines[Index], Color, 28, 54 + Index * 22, GEngine->GetSmallFont(), 0.95f);
    }
    FVector2D Anchor;
    if (PlayerOwner && PlayerOwner->ProjectWorldLocationToScreen(School->Leader->GetActorLocation(), Anchor))
    {
        DrawLine(Anchor.X - 8.f, Anchor.Y, Anchor.X + 8.f, Anchor.Y, FLinearColor(1.f, 0.8f, 0.3f), 1.f);
        DrawLine(Anchor.X, Anchor.Y - 8.f, Anchor.X, Anchor.Y + 8.f, FLinearColor(1.f, 0.8f, 0.3f), 1.f);
    }
}

// TEST2 独立规则，不修改 TEST1 的默认类。
ABoids3DGameMode::ABoids3DGameMode()
{
    DefaultPawnClass = ABoids3DLeaderPawn::StaticClass();
    PlayerControllerClass = ABoids3DPlayerController::StaticClass();
    HUDClass = ABoids3DHUD::StaticClass();
}

// [DEBUG] 仅自动测试进程固定帧时间，普通游玩保持正常时间推进。
void ABoids3DGameMode::StartPlay()
{
    if (Is3DSmoke()) { FApp::SetUseFixedTimeStep(true); FApp::SetFixedDeltaTime(1. / 60.); }
    Super::StartPlay();
}

// 优先使用地图里的首领，避免默认 AI 或二次生成造成重叠卡住。
APawn* ABoids3DGameMode::SpawnDefaultPawnFor_Implementation(AController* NewPlayer, AActor* StartSpot)
{
    for (TActorIterator<ABoids3DLeaderPawn> It(GetWorld()); It; ++It)
    {
        if (!It->GetController() || It->GetController() == NewPlayer) { return *It; }
    }
    return Super::SpawnDefaultPawnFor_Implementation(NewPlayer, StartSpot);
}

// 在原位置加入一个新成员，同时登记模拟数据和显示实例。
bool ABoids3DSchoolActor::AddFishToSchool(
    FVector WorldPosition,
    FVector WorldDirection,
    int32& NewFishId)
{
    NewFishId = INDEX_NONE;

    UWorld* World = GetWorld();

    // 检查运行环境、输入和容量。
    if (!World || !World->IsGameWorld() ||
        !IsValid(Leader) || !IsValid(FishInstances) ||
        !FishInstances->GetStaticMesh() ||
        States.Num() >= 512 ||
        WorldPosition.ContainsNaN() ||
        WorldDirection.ContainsNaN())
    {
        return false;
    }

    // 显示数量必须与模拟成员数量一致。
    if (FishInstances->GetInstanceCount() != States.Num())
    {
        return false;
    }

    // 新成员需要处于允许活动的水域内。
    const FBox Bounds =
        FishBoids3DEnvironment::CenterBounds(Environment);

    if (!Bounds.IsInsideOrOn(WorldPosition))
    {
        return false;
    }

    // 避免把新鱼放进阻挡物内部。
    FCollisionQueryParams Params(
        SCENE_QUERY_STAT(FishRecruitment), false, this);
    Params.AddIgnoredActor(Leader);

    const float Radius = FMath::Clamp(Environment.Radius, 1.f, 500.f);

    if (World->OverlapBlockingTestByChannel(
        WorldPosition,
        FQuat::Identity,
        ECC_Pawn,
        FCollisionShape::MakeSphere(Radius),
        Params))
    {
        return false;
    }

    // 准备新鱼的位置、朝向和初速度。
    FBoid3DState State;
    State.Id = NextFishId;
    State.Position = WorldPosition;
    State.Forward = WorldDirection.GetSafeNormal();

    if (State.Forward.IsNearlyZero())
    {
        State.Forward = Leader->GetActorForwardVector();
    }

    const double MaxSpeed = FMath::Max(1.0, double(Settings.MaxSpeed));
    const double MinSpeed =
        FMath::Clamp(double(Settings.MinSpeed), 0.0, MaxSpeed);
    const double Speed =
        FMath::Clamp(Leader->GetVelocity().Size(), MinSpeed, MaxSpeed);

    State.Velocity = State.Forward * Speed;

    // 使用与现有鱼群相同的模型朝向修正和缩放。
    const FQuat Rotation =
        FishBoids3D::FacingRotation(State.Forward, FQuat::Identity);
    const FQuat MeshCorrection =
        FRotator(-90.f, 0.f, 0.f).Quaternion();

    const FTransform Transform(
        Rotation * MeshCorrection,
        State.Position,
        FVector(0.25, 0.25, 0.62));

    const int32 InstanceIndex =
        FishInstances->AddInstance(Transform, true);

    if (InstanceIndex == INDEX_NONE)
    {
        return false;
    }

    // 同步追加算法与避障记录，保留已有成员的状态。
    States.Add(State);
    Probes.Add(FBoids3DProbe());
    NextProbeTime.Add(SimulatedSeconds);
    AvoidanceSince.Add(SimulatedSeconds - 1.0);
    CollisionFlags.Add(0);
    VisualRotations.Add(Rotation);

    NewFishId = NextFishId;
    ++NextFishId;
    return true;
}

// 读取真实成员数量；FishCount 继续只表示初始生成数量。
int32 ABoids3DSchoolActor::GetFollowerCount() const
{
    return States.Num();
}
