#include "Boids3DLabActors.h"
#include "FishNavigationHUD.h"
#include "FishLevelFlow.h"
#include "FishThreatEffects.h"
#include "Boids2DMath.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Components/InputComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/SpringArmComponent.h"
#include "HAL/FileManager.h"
#include "InputCoreTypes.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"
#include "UObject/ConstructorHelpers.h"
#include "Widgets/SViewport.h"

DEFINE_LOG_CATEGORY_STATIC(LogFishBoids3D, Log, All);

namespace
{
    void UpdateCameraReveal(ABoids3DLeaderPawn& Leader)
    {
        const auto* Player = Cast<APlayerController>(Leader.GetController());
        if (!IsValid(Player) || !Player->IsLocalPlayerController() || !IsValid(Player->PlayerCameraManager)) { return; }
        static TWeakObjectPtr<UMaterialParameterCollection> Parameters;
        if (!Parameters.IsValid())
        {
            Parameters = LoadObject<UMaterialParameterCollection>(nullptr,
                TEXT("/Game/Art/Environment/Materials/MPC_CameraReveal.MPC_CameraReveal"));
        }
        if (!Parameters.IsValid()) { return; }

        const FVector Camera = Player->PlayerCameraManager->GetCameraLocation();
        const FVector ViewDirection = Player->PlayerCameraManager->GetCameraRotation().Vector();
        const FVector Center = IsValid(Leader.VisualMesh) ? Leader.VisualMesh->Bounds.Origin : Leader.GetActorLocation();
        const FVector Forward = Leader.GetActorForwardVector();
        const FVector Extent = IsValid(Leader.VisualMesh) ? Leader.VisualMesh->Bounds.BoxExtent : FVector(50.);
        const double Length = FVector::DotProduct(Forward.GetAbs(), Extent) * 0.65;
        FCollisionQueryParams Query(SCENE_QUERY_STAT(FishCameraReveal), false, &Leader);
        bool bBlocked = false;
        for (double Offset : { 0., Length, -Length })
        {
            const FVector Target = Center + Forward * Offset;
            const FVector Start = Player->PlayerCameraManager->GetCameraCacheView().ProjectionMode == ECameraProjectionMode::Orthographic
                ? Target + ViewDirection * FVector::DotProduct(Camera - Target, ViewDirection) : Camera;
            FHitResult Hit;
            if (Leader.GetWorld()->LineTraceSingleByChannel(Hit, Start, Target, ECC_Visibility, Query))
            {
                bBlocked = true;
                break;
            }
        }
        auto* Collection = Parameters.Get();
        UKismetMaterialLibrary::SetScalarParameterValue(&Leader, Collection, TEXT("RevealAmount"), bBlocked ? 1.f : 0.f);
        UKismetMaterialLibrary::SetVectorParameterValue(&Leader, Collection, TEXT("LeaderPosition"), FLinearColor(Center));
        UKismetMaterialLibrary::SetVectorParameterValue(&Leader, Collection, TEXT("CameraForward"), FLinearColor(ViewDirection));
    }

    // [DEBUG] 只有明确指定开关的独立测试进程才自动控制、截图或退出。
    bool Is3DSmoke()
    {
        return FParse::Param(FCommandLine::Get(), TEXT("FishBoids3DSmoke"))
            || FParse::Param(FCommandLine::Get(), TEXT("FishBoids3DScreenshot"));
    }

    // 排序只保存整数键；昂贵的水滴分数在生成候选时计算一次。
    struct FScoredFormationCell
    {
        FIntVector Cell;
        int64 SortKey = 0;
    };

    /* [DEBUG] 随测试面板一起停用；返回 HUD 显示的队形名称。
    const TCHAR* FormationLabel(EFishFormation Formation)
    {
        switch (Formation)
        {
        case EFishFormation::Streamlined:
            return TEXT("Streamlined");
        case EFishFormation::Defense:
            return TEXT("Defense");
        default:
            return TEXT("Line");
        }
    }

    */

    // [核心水滴轮廓] 返回刚好容纳这个格点所需的最小水滴半径。
    // 局部 +X 是圆头，-X 是尖尾；截面满足：
    // rho^2 <= (x + 2R)^2 * (1 - x/R) / 4，x 属于 [-2R, R]。
    double TeardropCellScore(const FIntVector& Cell)
    {
        const double X = double(Cell.X);
        const double RhoSquared = double(Cell.Y) * Cell.Y + double(Cell.Z) * Cell.Z;

        // 轴上使用精确表达式，避免明显边界因三角函数误差改变平局顺序。
        if (RhoSquared == 0.) { return X >= 0. ? X : -X * 0.5; }
        if (Cell.X == 0) { return FMath::Sqrt(RhoSquared); }

        // 解 4R^3 - (3x^2 + 4rho^2)R - x^3 = 0 的最大正根。
        const double A = FMath::Sqrt(X * X + (4. / 3.) * RhoSquared);
        const double S = X / A;
        const double Angle = FMath::Acos(FMath::Clamp(S * S * S, -1., 1.)) / 3.;
        return FMath::Max(0., A * FMath::Cos(Angle));
    }

    // [核心队形布局] 固定候选及固定总序，人数变化只扩展所选前缀。
    TArray<FIntVector> MakeFormationCells(bool bCube)
    {
        // 水滴尾部长度约为头部的两倍，向 -X 多留空间，避免大队伍被削平尾尖。
        const int32 MinimumX = bCube ? -8 : -16;
        constexpr int32 MaximumX = 8;
        constexpr int32 CrossRadius = 8;
        constexpr double ScorePrecision = 1000000.;

        TArray<FScoredFormationCell> Candidates;
        Candidates.Reserve((MaximumX - MinimumX + 1) * 17 * 17);
        for (int32 X = MinimumX; X <= MaximumX; ++X)
        {
            for (int32 Y = -CrossRadius; Y <= CrossRadius; ++Y)
            {
                for (int32 Z = -CrossRadius; Z <= CrossRadius; ++Z)
                {
                    const FIntVector Cell(X, Y, Z);
                    const double Score = bCube
                        ? double(FMath::Max3(FMath::Abs(X), FMath::Abs(Y), FMath::Abs(Z)))
                        : TeardropCellScore(Cell);
                    Candidates.Add({ Cell, FMath::RoundToInt64(Score * ScorePrecision) });
                }
            }
        }

        // 量化成整数键后精确比较，避免 epsilon 比较破坏排序的严格弱序。
        Candidates.Sort([bCube](const FScoredFormationCell& ScoredA, const FScoredFormationCell& ScoredB)
            {
                if (ScoredA.SortKey != ScoredB.SortKey) { return ScoredA.SortKey < ScoredB.SortKey; }
                const FIntVector& A = ScoredA.Cell;
                const FIntVector& B = ScoredB.Cell;
                const int32 RadiusA = A.X * A.X + A.Y * A.Y + A.Z * A.Z;
                const int32 RadiusB = B.X * B.X + B.Y * B.Y + B.Z * B.Z;
                if (bCube)
                {
                    // 防御方阵保持原顺序：同一方壳内角点优先。
                    if (RadiusA != RadiusB) { return RadiusA > RadiusB; }
                }
                else
                {
                    if (FMath::Abs(A.X) != FMath::Abs(B.X)) { return FMath::Abs(A.X) > FMath::Abs(B.X); }
                    if (FMath::Abs(A.Y) != FMath::Abs(B.Y)) { return FMath::Abs(A.Y) > FMath::Abs(B.Y); }
                }

                static constexpr int32 OctantRank[8] = { 0, 6, 4, 2, 3, 5, 7, 1 };
                const int32 RankA = OctantRank[(A.X > 0 ? 4 : 0) | (A.Y > 0 ? 2 : 0) | (A.Z > 0 ? 1 : 0)];
                const int32 RankB = OctantRank[(B.X > 0 ? 4 : 0) | (B.Y > 0 ? 2 : 0) | (B.Z > 0 ? 1 : 0)];
                if (RankA != RankB) { return RankA < RankB; }
                if (A.X != B.X) { return A.X < B.X; }
                if (A.Y != B.Y) { return A.Y < B.Y; }
                return A.Z < B.Z;
            });

        TArray<FIntVector> Cells;
        Cells.Reserve(Candidates.Num());
        for (const FScoredFormationCell& Candidate : Candidates)
        {
            Cells.Add(Candidate.Cell);
        }
        return Cells;
    }

    // 按首次使用分别建立缓存；每帧重建槽位不会重新排序或求三角函数。
    const TArray<FIntVector>& FormationCells(bool bCube)
    {
        if (bCube)
        {
            static const TArray<FIntVector> CubeCells = MakeFormationCells(true);
            return CubeCells;
        }
        static const TArray<FIntVector> TeardropCells = MakeFormationCells(false);
        return TeardropCells;
    }

    // [核心防御布局] 镜像格点成对扩展，避开首领和奇数队伍使用的三角空位。
    const TArray<FIntVector>& DefenseFormationCells()
    {
        static const TArray<FIntVector> Cells = []
        {
            TArray<FIntVector> Result;
            const TArray<FIntVector>& Cube = FormationCells(true);
            Result.Reserve(Cube.Num());
            for (const FIntVector& Cell : Cube)
            {
                if (Cell == FIntVector::ZeroValue) { continue; }
                // 三角锚点及其镜像始终保留，避免与成对格点重复。
                const bool bTriangleCell = Cell.Z == 0
                    && ((FMath::Abs(Cell.X) == 1 && Cell.Y == 0)
                        || (Cell.X == 0 && FMath::Abs(Cell.Y) == 1)
                        || (Cell.X == Cell.Y && FMath::Abs(Cell.X) == 1));
                if (bTriangleCell) { continue; }
                // 每对仅处理一次；相反格点紧跟在后，前缀按偶数始终对称。
                if (Cell.X < 0 || (Cell.X == 0 && Cell.Y < 0)
                    || (Cell.X == 0 && Cell.Y == 0 && Cell.Z < 0)) { continue; }
                Result.Add(Cell);
                Result.Add(FIntVector(-Cell.X, -Cell.Y, -Cell.Z));
            }
            return Result;
        }();
        return Cells;
    }
}

ABoids3DLeaderPawn::ABoids3DLeaderPawn()
{
    ThreatEffects = CreateDefaultSubobject<UFishThreatEffectsComponent>(TEXT("ThreatEffects"));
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
    // [全局模型默认值] 新放置的首领直接使用鲫鱼及现有 WPO 游动材质。
    VisualMesh->SetRelativeLocation(FVector(10., 0., 0.));
    VisualMesh->SetRelativeRotation(FRotator(0.f, -90.f, 0.f));
    VisualMesh->SetRelativeScale3D(FVector(0.25));
    VisualMesh->SetLightingChannels(true, true, false);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Fish(TEXT("/Game/Art/Characters/Fish/Crucian/Meshes/SM_FishCrucian.SM_FishCrucian"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> SwimMaterial(TEXT("/Game/Art/Characters/Fish/Crucian/Materials/M_fish_Inst.M_fish_Inst"));
    if (Fish.Succeeded()) { VisualMesh->SetStaticMesh(Fish.Object); }
    if (SwimMaterial.Succeeded()) { VisualMesh->SetMaterial(0, SwimMaterial.Object); }



}

// 记录关卡初始位置和朝向，并使用蓝图中的相机组件。
void ABoids3DLeaderPawn::BeginPlay()
{
    if (!bInitialized)
    {
        InitialLocation = GetActorLocation();
        InitialYaw = GetActorRotation().Yaw;
        bInitialized = true;
    }
    Super::BeginPlay();
    OrthoBoom = FindComponentByClass<USpringArmComponent>();
    OrthoCamera = FindComponentByClass<UCameraComponent>();

    if (IsValid(OrthoBoom))
    {
        const FRotator ViewRotation = OrthoBoom->GetComponentRotation();
        // 切换绝对旋转时同步刷新组件变换，再恢复关卡中的镜头角度。
        OrthoBoom->SetAbsolute(OrthoBoom->IsUsingAbsoluteLocation(), true, OrthoBoom->IsUsingAbsoluteScale());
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
    if (bIsDead) { return; }
    const FVector PlanarDirection(Direction.X, Direction.Y, 0.);
    if (!PlanarDirection.ContainsNaN() && !PlanarDirection.IsNearlyZero())
    {
        DesiredDirection = PlanarDirection.GetSafeNormal();
    }
    PitchInput = FMath::IsFinite(ClimbInput) ? FMath::Clamp(ClimbInput, -1., 1.) : 0.;
}

// 恢复关卡初始位置和水平朝向，同时清除转向与队形加速状态。
void ABoids3DLeaderPawn::ResetLeader()
{
    if (bIsDead)
    {
        bIsDead = false;
        SetActorEnableCollision(bCollisionEnabledBeforeDeath);
    }
    if (ThreatEffects) { ThreatEffects->ResetEffects(); }
    ClearEnemyEffects();
    if (!bInitialized)
    {
        InitialLocation = GetActorLocation();
        InitialYaw = GetActorRotation().Yaw;
        bInitialized = true;
    }
    SetActorLocation(InitialLocation);
    const FRotator InitialHeading(0., InitialYaw, 0.);
    SetActorRotation(InitialHeading);
    DesiredDirection = InitialHeading.Vector();
    PitchInput = 0.;
    RequestedFormationSpeedMultiplier = 1.f;
    RequestedFormationAccelerationMultiplier = 1.f;
    EffectiveCruiseSpeed = FMath::Max(0.f, CruiseSpeed);
    ActualVelocity = DesiredDirection * EffectiveCruiseSpeed;
    TravelledDistance = AccumulatedTurn = 0.;
}

// [死亡核心] 停止首领移动并交给关卡流程；保留 Pawn，避免相机失去目标。
bool ABoids3DLeaderPawn::KillByEnemy(AActor* Killer)
{
    if (bIsDead) { return false; }
    UFishLevelFlowSubsystem* Flow = UFishLevelFlowSubsystem::Get(this);
    if (Flow && !Flow->CanLeaderDie(this)) { return false; }
    bIsDead = true;
    bCollisionEnabledBeforeDeath = GetActorEnableCollision();
    SetActorEnableCollision(false);
    ActualVelocity = FVector::ZeroVector;
    EffectiveCruiseSpeed = 0.f;
    PitchInput = 0.;
    ClearEnemyEffects();
    if (ThreatEffects) { ThreatEffects->ResetEffects(); }
    // Actor Tick 保持原设置；死状态使移动早退，输入锁由 Flow 统一管理。
    if (Flow) { Flow->HandleLeaderDeath(this); }
    OnLeaderDied(Killer);
    return true;
}

void ABoids3DLeaderPawn::SetLevelStart(const FTransform& Start)
{
    InitialLocation = Start.GetLocation();
    InitialYaw = Start.Rotator().Yaw;
    bInitialized = true;
    ResetLeader();
    if (IsValid(OrthoBoom))
    {
        const bool bLocationLag = OrthoBoom->bEnableCameraLag;
        const bool bRotationLag = OrthoBoom->bEnableCameraRotationLag;
        OrthoBoom->bEnableCameraLag = OrthoBoom->bEnableCameraRotationLag = false;
        OrthoBoom->TickComponent(0.f, LEVELTICK_All, nullptr);
        OrthoBoom->bEnableCameraLag = bLocationLag;
        OrthoBoom->bEnableCameraRotationLag = bRotationLag;
    }
}

void ABoids3DLeaderPawn::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (bIsDead) { return; }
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
    // 基础 CruiseSpeed 保持不变；运行时速度有限加速、平滑回到默认速度。
    const float TargetSpeed = FMath::Max(0.f, CruiseSpeed) * RequestedFormationSpeedMultiplier;
    float MaxSpeedChange = FMath::Max(1.f, CruiseAcceleration)
        * RequestedFormationAccelerationMultiplier * Step;
    // [SPRINT] Spend about four seconds building the existing formation bonus.
    // Limit acceleration only: retain the original braking and speed ceiling.
    const float SprintTargetGain = FMath::Max(0.f, TargetSpeed - FMath::Max(0.f, CruiseSpeed));
    if (TargetSpeed > EffectiveCruiseSpeed && SprintTargetGain > KINDA_SMALL_NUMBER)
    {
        constexpr float SprintBuildUpSeconds = 2.f;
        const float SprintAcceleration = FMath::Max(0.25f, SprintTargetGain / SprintBuildUpSeconds);
        MaxSpeedChange = FMath::Min(MaxSpeedChange, SprintAcceleration * Step);
    }
    EffectiveCruiseSpeed += FMath::Clamp(
        TargetSpeed - EffectiveCruiseSpeed, -MaxSpeedChange, MaxSpeedChange);
    FVector EnemyAcceleration = FVector::ZeroVector;
    const double Now = GetWorld()->GetTimeSeconds();
    for (auto It = EnemyAccelerations.CreateIterator(); It; ++It)
    {
        if (!It.Key().IsValid() || It.Value().Value < Now) { It.RemoveCurrent(); }
        else { EnemyAcceleration += It.Value().Key; }
    }
    if (EnemyAcceleration.IsNearlyZero())
    {
        EnemyVelocity = FMath::VInterpTo(EnemyVelocity, FVector::ZeroVector, Step, 6.f);
    }
    else
    {
        EnemyVelocity = (EnemyVelocity + EnemyAcceleration * Step).GetClampedToMaxSize(500.);
    }
    const FVector Velocity = GetActorForwardVector() * EffectiveCruiseSpeed + EnemyVelocity;
    const FVector End = Before + Velocity * Step;
    FBoids3DEnvironmentSettings LeaderBounds = Environment;
    LeaderBounds.Radius = Body->GetScaledSphereRadius();
    FCollisionQueryParams Params(SCENE_QUERY_STAT(FishBoids3DLeader), false, this);
    const auto Move = FishBoids3DEnvironment::Move(*GetWorld(), Before, End, Velocity, LeaderBounds, Params);
    SetActorLocation(Move.Position, false);
    ActualVelocity = (GetActorLocation() - Before) / DeltaSeconds;
    TravelledDistance += FVector::Distance(Before, GetActorLocation());
    UpdateCameraReveal(*this);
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
    // [全局模型默认值] 已加入队伍的小鱼共享网格和游动材质，仍由 ISM 批量显示。
    FishInstances->SetLightingChannels(true, true, false);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Fish(TEXT("/Game/Art/Characters/Fish/Crucian/Meshes/SM_FishCrucian.SM_FishCrucian"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> SwimMaterial(TEXT("/Game/Art/Characters/Fish/Crucian/Materials/M_fish_Inst.M_fish_Inst"));
    if (Fish.Succeeded()) { FishInstances->SetStaticMesh(Fish.Object); }
    if (SwimMaterial.Succeeded())
    {
        FollowerMaterial = SwimMaterial.Object;
        FishInstances->SetMaterial(0, SwimMaterial.Object);
    }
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
    ClearEnemyEffects();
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

    // 重置实验时，重新开始记录首领路线。
    LeaderTrail.Reset();
    LeaderTrailDistance = 0.;
    RecordLeaderTrail();

    States.Reset();
    CurrentFormation = EFishFormation::Line;
    CompactLocalSlots.Reset();
    CurrentLocalSlots.Reset();
    CompactWorldGoals.Reset();
    CompactGoalVelocities.Reset();
    bCompactTargetsInitialized = false;
    if (IsValid(Leader)) { Leader->SetFormationMotion(1.f, 1.f); }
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
    UpdateFollowStates(Step);
    const FBoids3DSettings RuntimeSettings = GetRuntimeSettings();
    FCollisionQueryParams Params(SCENE_QUERY_STAT(FishBoids3DFollowers), false, this);
    Params.AddIgnoredActor(Leader);
    Params.bFindInitialOverlaps = true;
    if (Directions.Num() != FMath::Clamp(Environment.DirectionCount, 8, 128))
    {
        Directions = FishBoids3D::FibonacciDirections(Environment.DirectionCount);
    }
    TArray<FVector, TInlineAllocator<128>> Forces;
    Forces.SetNum(States.Num());
    TArray<FVector, TInlineAllocator<128>> SuctionForces;
    SuctionForces.SetNum(States.Num());
    TArray<FBoid3DState> SwimmingStates;
    const bool bExternalMotion = !SuctionSources.IsEmpty() || States.ContainsByPredicate(
        [](const FBoid3DState& State) { return !State.EnemyVelocity.IsNearlyZero(); });
    if (bExternalMotion)
    {
        SwimmingStates = States;
        for (auto& State : SwimmingStates)
        {
            if (!State.EnemyVelocity.IsNearlyZero()) { State.Forward = State.SwimForward; }
            State.Velocity -= State.EnemyVelocity;
        }
    }
    // 每个固定步重新准备目标，默认都是无效目标。
    TArray<FBoids3DFormationTarget, TInlineAllocator<128>> Targets;
    Targets.SetNum(States.Num());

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
        FBoids3DFormationTarget& Target = Targets[Index];

        if (State.FollowState == EFishFollowState::Following
            && CurrentFormation == EFishFormation::Line)
        {
            FVector PathDirection;

            // 按加入顺序分配位置，新加入的鱼排在队尾。
            const double DistanceBehindLeader =
                FMath::Max(FormationLeaderGap, Settings.SeparationRadius * 1.4f + 20.f)
                + double(Index) * GetSafeFormationSpacing();

            Target.bValid = SampleLeaderTrail(
                DistanceBehindLeader,
                Target.Position,
                PathDirection);

            if (Target.bValid)
            {
                Target.Velocity =
                    PathDirection * Leader->GetVelocity().Size();
            }
        }
        else if (State.FollowState == EFishFollowState::Following
            && CurrentFormation != EFishFormation::Line
            && CompactWorldGoals.IsValidIndex(Index)
            && CompactGoalVelocities.IsValidIndex(Index))
        {
            Target.bValid = true;
            Target.Position = CompactWorldGoals[Index];
            Target.Velocity = CompactGoalVelocities[Index];
        }

        FVector Force;

        if (State.FollowState == EFishFollowState::Straying)
        {
            // [迷离运动] 空旷处沿进入迷离时的方向游动。
            const FVector DesiredVelocity =
                State.StrayDirection * State.StraySpeed;

            Force = (DesiredVelocity - State.Velocity) * 4.;
        }
        else
        {
            // [正常运动] 继续使用队形目标及 Boids 规则。
            Force = FishBoids3D::ComputeAcceleration(
                Index,
                bExternalMotion ? SwimmingStates : States,
                Leader->GetActorLocation(),
                Leader->GetVelocity(),
                RuntimeSettings,
                SimulatedSeconds,
                Target);
        }
        if (Probes[Index].bThreat)
        {
            // 迷离鱼避障时使用自己的减速上限。
            const double BaseSpeedLimit =
                State.FollowState == EFishFollowState::Straying
                ? State.StraySpeed
                : double(RuntimeSettings.MaxSpeed);

            const double SpeedLimit = BaseSpeedLimit
                * FishBoids3D::TurnSpeedScale(
                    State.Forward, Probes[Index].Direction);
            const double Speed = Probes[Index].bHasClearDirection
                ? SpeedLimit
                : SpeedLimit * FMath::Clamp(
                    Probes[Index].Clearance / Environment.LookAhead,
                    0., 0.5);
            Force = Force * 0.15 + (Probes[Index].Direction * Speed - State.Velocity) * 3.;
        }
        if (State.EnemyDisruptionTime > 0.)
        {
            const double Hold = FMath::Min(0.4, State.EnemyDisruptionDuration * 0.45);
            const double Elapsed = State.EnemyDisruptionDuration - State.EnemyDisruptionTime;
            const double Progress = FMath::Clamp((Elapsed - Hold) / FMath::Max(0.001, State.EnemyDisruptionDuration - Hold), 0., 1.);
            Force *= Progress * Progress * (3. - 2. * Progress);
        }
        FVector Suction = FVector::ZeroVector;
        double SuctionInfluence = 0.;
        const double Now = GetWorld()->GetTimeSeconds();
        for (const auto& Source : SuctionSources)
        {
            if (Source.Key.IsValid() && Source.Value.ExpiresAt >= Now)
            {
                Suction += CalculateSuction(State.Position, Source.Value.Origin, Source.Value.Radius,
                    Source.Value.Acceleration * GetScatterMultiplier());
                SuctionInfluence = FMath::Max(SuctionInfluence,
                    FMath::Clamp(1. - FVector::Distance(State.Position, Source.Value.Origin) / Source.Value.Radius, 0., 1.));
            }
        }
        SuctionForces[Index] = Suction;
        Forces[Index] = Force * (1. - SuctionInfluence * 0.85)
            + FishBoids3DEnvironment::BoundaryForce(State.Position, State.Velocity, Environment);
    }
    BlockedCount = 0;
    for (int32 Index = 0; Index < States.Num(); ++Index)
    {
        FBoid3DState& State = States[Index];
        const FVector Start = State.Position;
        const bool bIsStraying =
            State.FollowState == EFishFollowState::Straying;

        FBoids3DSettings MovementSettings = RuntimeSettings;
        if (State.EnemyDisruptionTime > 0.)
        {
            MovementSettings.MinSpeed = 0.f;
        }

        if (bIsStraying)
        {
            MovementSettings.MinSpeed = 0.f;
            MovementSettings.MaxSpeed = FMath::Max(
                1.f,
                FMath::Min(RuntimeSettings.MaxSpeed, float(State.StraySpeed)));
        }

        if (State.EnemyVelocity.IsNearlyZero()) { State.SwimForward = State.Forward; }
        State.Velocity -= State.EnemyVelocity;
        State.Forward = State.SwimForward;
        FishBoids3D::Integrate(
            State,
            Forces[Index],
            MovementSettings,
            Step,
            bIsStraying || Probes[Index].bThreat || Targets[Index].bValid);
        State.SwimForward = State.Forward;
        if (!SuctionForces[Index].IsNearlyZero())
        {
            State.EnemyVelocity = (State.EnemyVelocity + SuctionForces[Index] * Step).GetClampedToMaxSize(800.);
            State.bEnemyRejoining = true;
        }
        else
        {
            const double Elapsed = State.EnemyDisruptionDuration - State.EnemyDisruptionTime;
            const double Hold = FMath::Min(0.4, State.EnemyDisruptionDuration * 0.45);
            const double Damping = State.EnemyDisruptionTime > 0. ? (Elapsed < Hold ? 0. : 4.) : 6.;
            State.EnemyVelocity *= FMath::Exp(-Damping * Step);
            if (State.EnemyVelocity.SizeSquared() < 0.25) { State.EnemyVelocity = FVector::ZeroVector; }
        }
        State.Position += State.EnemyVelocity * Step;
        State.Velocity += State.EnemyVelocity;
        const FVector RequestedVelocity = State.Velocity;
        const auto Move = FishBoids3DEnvironment::Move(*GetWorld(), Start, State.Position, State.Velocity, Environment, Params);
        State.Position = Move.Position;
        State.Velocity = Move.Velocity;
        if (Move.bUnresolved) { State.EnemyVelocity = FVector::ZeroVector; }
        else if (Move.BlockingHits > 0)
        {
            const FVector Normal = (RequestedVelocity - Move.Velocity).GetSafeNormal();
            State.EnemyVelocity = FVector::VectorPlaneProject(State.EnemyVelocity, Normal);
        }
        if (!State.Velocity.IsNearlyZero()) { State.Forward = State.Velocity.GetSafeNormal(); }
        CollisionFlags[Index] = Move.bUnresolved ? 2 : (Move.BlockingHits > 0 ? 1 : 0);
        State.EnemyDisruptionTime = FMath::Max(0., State.EnemyDisruptionTime - Step);
        if (State.bEnemyRejoining && State.EnemyDisruptionTime <= 0. && SuctionForces[Index].IsNearlyZero())
        {
            const double Distance = Targets[Index].bValid ? FVector::Distance(State.Position, Targets[Index].Position)
                : FVector::Distance(State.Position, Leader->GetActorLocation());
            if (Distance < FMath::Max(double(GetSafeFormationSpacing()) * 1.5, double(GetFishCollisionRadius()) * 3.))
            {
                State.bEnemyRejoining = false;
            }
        }
        BlockedCount += CollisionFlags[Index] != 0 ? 1 : 0;
    }
    ResolveEnemyContacts();
    SimulatedSeconds += Step;
}

// [模型显示] 将美术模型的局部设置合成世界变换，不修改鱼的算法位置或碰撞半径。
FTransform ABoids3DSchoolActor::MakeFollowerMeshTransform(const FVector& Position, const FQuat& Facing) const
{
    return FTransform(
        Facing * FollowerMeshRotation.Quaternion(),
        Position + Facing.RotateVector(FollowerMeshOffset),
        FollowerMeshScale);
}

// 将真实 XYZ 状态写入网格，沿速度方向平滑俯仰；停止时保留原朝向。
void ABoids3DSchoolActor::UpdateInstances(float DeltaSeconds)
{
    if (States.IsEmpty()) {
        return;
    }
    TArray<FTransform> Transforms;
    Transforms.Reserve(States.Num());
    for (int32 Index = 0; Index < States.Num(); ++Index)
    {
        const FQuat Target = FishBoids3D::FacingRotation(States[Index].Forward, VisualRotations[Index]);
        VisualRotations[Index] = FQuat::Slerp(VisualRotations[Index], Target, FMath::Clamp(DeltaSeconds * 10.f, 0.f, 1.f)).GetNormalized();
        Transforms.Add(MakeFollowerMeshTransform(States[Index].Position, VisualRotations[Index]));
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
    // [DEBUG] 绘制最近的路线，放在逐鱼循环外，0 条鱼也能显示。
    if (bDrawFormationTrail)
    {
        const int32 FirstIndex =
            FMath::Max(1, LeaderTrail.Num() - 512);

        for (int32 Index = FirstIndex;
            Index < LeaderTrail.Num(); ++Index)
        {
            DrawDebugLine(
                GetWorld(),
                LeaderTrail[Index - 1].Position,
                LeaderTrail[Index].Position,
                FColor::Yellow,
                false, 0.f, 0, 2.f);
        }
    }

    if (bDrawAvoidance)
    {
        const FBox Bounds(Environment.WaterMin, Environment.WaterMax);
        DrawDebugBox(GetWorld(), Bounds.GetCenter(), Bounds.GetExtent(), FColor::Cyan, false, 0.f);
    }
    for (int32 Index = 0; Index < States.Num(); ++Index)
    {
        const auto& State = States[Index];

        // [DEBUG] 只在迷离鱼上方显示小标记。
        if (bDrawFollowState
            && State.FollowState == EFishFollowState::Straying)
        {
            DrawDebugString(
                GetWorld(),
                State.Position + FVector(0., 0., 80.),
                FString::Printf(TEXT("! %.1fs"), State.StrayTime),
                nullptr,
                FColor::Orange,
                0.f,
                true,
                0.8f);
        }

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
    for (auto It = SuctionSources.CreateIterator(); It; ++It)
    {
        if (!It.Key().IsValid() || It.Value().ExpiresAt < GetWorld()->GetTimeSeconds()) { It.RemoveCurrent(); }
    }
    UpdateFormationRuntime(DeltaSeconds);
    RecordLeaderTrail();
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
        && Leader->GetVelocity().Size() <= Leader->GetEffectiveCruiseSpeed() + 0.5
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
            && State.Velocity.Size() <= GetRuntimeSettings().MaxSpeed + 0.1 && CollisionFlags[Index] != 2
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
    if (GEngine) { GEngine->Exec(GetWorld(), TEXT("DisableAllScreenMessages")); }
    bShowMouseCursor = true;
    FInputModeGameAndUI Mode;
    Mode.SetHideCursorDuringCapture(false);
    Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
    SetInputMode(Mode);
    if (auto* Flow = UFishLevelFlowSubsystem::Get(this)) { Flow->PrepareArrival(this); }
}

void ABoids3DPlayerController::PlayerTick(float DeltaSeconds)
{
    Super::PlayerTick(DeltaSeconds);
    if (auto* Flow = UFishLevelFlowSubsystem::Get(this); Flow && Flow->IsTransitioning()) { return; }
    auto* Leader = Cast<ABoids3DLeaderPawn>(GetPawn());
    if (!Leader || Leader->IsDead()) { return; }
    if (IsLocalController() && !IsMoveInputIgnored() && GetViewTarget() == Leader)
    {
        if (auto* Viewport = GetWorld()->GetGameViewport())
        {
            if (const TSharedPtr<SViewport> Widget = Viewport->GetGameViewportWidget(); Widget
                && (!bGameViewportFocused || (Widget->IsHovered() && !Widget->HasKeyboardFocus() && !Widget->HasFocusedDescendants())))
            {
                FInputModeGameAndUI Mode;
                Mode.SetWidgetToFocus(Widget);
                Mode.SetHideCursorDuringCapture(false);
                Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
                SetInputMode(Mode);
                bGameViewportFocused = true;
            }
        }
    }
    FVector2D ScreenPosition;
    bool bHasScreenPosition = GetMousePosition(ScreenPosition.X, ScreenPosition.Y);
    if (Is3DSmoke())
    {
        SmokeTime += DeltaSeconds;
        int32 Width = 0, Height = 0;
        GetViewportSize(Width, Height);
        const FVector2D Targets[] = { {0.35, 0.70}, {-0.35, -0.70}, {0., 0.}, {0.25, 0.45} };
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

// 正式队形按键：1 一字、2 流线、3 防御；没有 Hold 或 4 键行为。
void ABoids3DPlayerController::SetupInputComponent()
{
    Super::SetupInputComponent();
    InputComponent->BindKey(EKeys::R, IE_Pressed, this, &ABoids3DPlayerController::ResetExperiment);
    InputComponent->BindKey(EKeys::C, IE_Pressed, this, &ABoids3DPlayerController::ToggleCollision);
    InputComponent->BindKey(EKeys::V, IE_Pressed, this, &ABoids3DPlayerController::ToggleAvoidance);
    InputComponent->BindKey(EKeys::One, IE_Pressed, this, &ABoids3DPlayerController::SelectLineFormation);
    InputComponent->BindKey(EKeys::Two, IE_Pressed, this, &ABoids3DPlayerController::SelectStreamlinedFormation);
    InputComponent->BindKey(EKeys::Three, IE_Pressed, this, &ABoids3DPlayerController::SelectDefenseFormation);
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

// [DEBUG] 测试数字面板和十字标记已注释，正式游玩不绘制。
// Hidden cinematics retain discovery but must not reveal their offscreen travel path.
void ABoids3DHUD::PostRender()
{
    if (!bShowHUD && NavigationRenderer) { NavigationRenderer->SuspendExploration(GetWorld()); }
    Super::PostRender();
}

void ABoids3DHUD::DrawHUD()
{
    Super::DrawHUD();
    if (!NavigationRenderer) { NavigationRenderer = NewObject<UFishNavigationHUDRenderer>(this); }
    NavigationRenderer->Draw(*this, Canvas);
    /* [DEBUG] 测试面板：需要时恢复此段绘制代码。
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
        FString::Printf(TEXT("1 Line | 2 Stream | 3 Defense: %s"), FormationLabel(School->CurrentFormation)),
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
    */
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
    if (auto* Flow = UFishLevelFlowSubsystem::Get(this)) { Flow->InitializeLevel(GetWorld()); }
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
        !IsValid(Leader) || Leader->IsDead() || !IsValid(FishInstances) ||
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

    const FBoids3DSettings RuntimeSettings = GetRuntimeSettings();
    const double MaxSpeed = FMath::Max(1.0, double(RuntimeSettings.MaxSpeed));
    const double MinSpeed =
        FMath::Clamp(double(RuntimeSettings.MinSpeed), 0.0, MaxSpeed);
    const double Speed =
        FMath::Clamp(Leader->GetVelocity().Size(), MinSpeed, MaxSpeed);

    State.Velocity = State.Forward * Speed;

    // [模型显示] 新加入的小鱼立即使用与现有成员相同的模型朝向和尺寸。
    const FQuat Rotation =
        FishBoids3D::FacingRotation(State.Forward, FQuat::Identity);
    const FTransform Transform = MakeFollowerMeshTransform(State.Position, Rotation);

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


// [队形基础] 记录首领路线，并裁剪过旧的记录。
void ABoids3DSchoolActor::RecordLeaderTrail()
{
    if (!IsValid(Leader) || !GetWorld()) { return; }

    const FVector Position = Leader->GetActorLocation();
    if (Position.ContainsNaN()) { return; }

    // 第一次记录时，只放下起点。
    if (LeaderTrail.IsEmpty())
    {
        LeaderTrail.Add({ Position, LeaderTrailDistance });
        return;
    }

    const FVector PreviousPosition = LeaderTrail.Last().Position;
    const double SegmentLength =
        FVector::Distance(PreviousPosition, Position);

    // 和最后一个保存点比较，移动不足 1 cm 时暂不记录。
    if (SegmentLength < 1.) { return; }

    // 验证两个采样点之间的连线是否被障碍挡住。
    FCollisionQueryParams Params(
        SCENE_QUERY_STAT(FishFormationTrail), false, this);
    Params.AddIgnoredActor(Leader);

    FHitResult Hit;
    const bool bBlocked = GetWorld()->SweepSingleByChannel(
        Hit,
        PreviousPosition,
        Position,
        FQuat::Identity,
        ECC_Pawn,
        FCollisionShape::MakeSphere(
            FMath::Clamp(Environment.Radius, 1.f, 500.f)),
        Params);

    if (bBlocked)
    {
        // 这段连线不能使用，从当前位置重新开始记录。
        LeaderTrail.Reset();
        LeaderTrailDistance = 0.;
        LeaderTrail.Add({ Position, 0. });

        // [DEBUG] 红点表示路线在这里重新开始。
        if (bDrawFormationTrail)
        {
            DrawDebugPoint(
                GetWorld(), Position, 14.f,
                FColor::Red, false, 1.f);
        }
        return;
    }

    LeaderTrailDistance += SegmentLength;
    LeaderTrail.Add({ Position, LeaderTrailDistance });

    // 为最长队伍保留路程余量，避免记录无限增长。
    const double KeepLength = FMath::Max(
        10000., double(GetSafeFormationSpacing()) * 513.
        + FMath::Max(FormationLeaderGap, Settings.SeparationRadius * 1.4f + 20.f) + 1000.);
    const double Cutoff = LeaderTrailDistance - KeepLength;

    int32 RemoveCount = 0;
    while (RemoveCount + 2 < LeaderTrail.Num()
        && LeaderTrail[RemoveCount + 1].Distance < Cutoff)
    {
        ++RemoveCount;
    }

    // 另设点数上限，保护内存。
    RemoveCount = FMath::Max(
        RemoveCount, LeaderTrail.Num() - 65536);

    if (RemoveCount > 0)
    {
        LeaderTrail.RemoveAt(
            0, RemoveCount, EAllowShrinking::No);
    }
}

// [核心队形] 按累计路程寻找目标，不受记录帧数多少的影响。
bool ABoids3DSchoolActor::SampleLeaderTrail(
    double DistanceBehindLeader,
    FVector& OutPosition,
    FVector& OutDirection) const
{
    OutPosition = FVector::ZeroVector;
    OutDirection = FVector::ForwardVector;

    if (LeaderTrail.Num() < 2
        || !FMath::IsFinite(DistanceBehindLeader)
        || DistanceBehindLeader < 0.)
    {
        return false;
    }

    const double TargetDistance =
        LeaderTrail.Last().Distance - DistanceBehindLeader;

    // 只使用真正记录过的路线，不向后编造位置。
    if (TargetDistance < LeaderTrail[0].Distance
        || TargetDistance > LeaderTrail.Last().Distance)
    {
        return false;
    }

    // 二分寻找目标所在的两个路线点。
    int32 Low = 0;
    int32 High = LeaderTrail.Num() - 1;

    while (High - Low > 1)
    {
        const int32 Middle = Low + (High - Low) / 2;

        if (LeaderTrail[Middle].Distance < TargetDistance)
        {
            Low = Middle;
        }
        else
        {
            High = Middle;
        }
    }

    const FLeaderTrailPoint& A = LeaderTrail[Low];
    const FLeaderTrailPoint& B = LeaderTrail[High];
    const double SegmentLength = B.Distance - A.Distance;

    if (SegmentLength <= SMALL_NUMBER) { return false; }

    const double Alpha = FMath::Clamp(
        (TargetDistance - A.Distance) / SegmentLength,
        0., 1.);

    OutPosition = FMath::Lerp(A.Position, B.Position, Alpha);
    OutDirection = (B.Position - A.Position).GetSafeNormal();

    return !OutDirection.IsNearlyZero();
}// [跟随状态] 超距进入迷离，回到较小范围后恢复，迷离期间逐步减速。


void ABoids3DSchoolActor::UpdateFollowStates(double Step)
{
    if (!IsValid(Leader) || Step <= 0.) { return; }

    const FVector LeaderPosition = Leader->GetActorLocation();
    const double EnterDistance =
        FMath::Max(10., double(StrayDistance));
    const double ReturnDistance = FMath::Clamp(
        double(RejoinDistance), 0., EnterDistance - 1.);
    const double SpeedMultiplier =
        FMath::Clamp(double(StraySpeedMultiplier), 0., 1.);

    for (int32 Index = 0; Index < States.Num(); ++Index)
    {
        FBoid3DState& State = States[Index];
        const double DistanceSquared =
            FVector::DistSquared(State.Position, LeaderPosition);

        if (State.EnemyDisruptionTime > 0. || State.bEnemyRejoining)
        {
            State.FollowState = EFishFollowState::Following;
            State.OutOfRangeTime = 0.;
            continue;
        }

        if (State.FollowState == EFishFollowState::Following)
        {
            if (DistanceSquared <= FMath::Square(EnterDistance))
            {
                State.OutOfRangeTime = 0.;
                continue;
            }

            State.OutOfRangeTime += Step;

            if (State.OutOfRangeTime < FMath::Max(0.f, StrayEnterDelay))
            {
                continue;
            }

            State.OutOfRangeTime = 0.;
            // 只在刚进入迷离时记录一次方向和初速度。
            State.FollowState = EFishFollowState::Straying;
            State.StrayTime = 0.;
            State.StrayDirection = State.Velocity.GetSafeNormal();

            if (State.StrayDirection.IsNearlyZero())
            {
                State.StrayDirection = State.Forward.GetSafeNormal(
                    SMALL_NUMBER, FVector::ForwardVector);
            }

            State.StrayStartSpeed = State.Velocity.Size();
            State.StraySpeed = State.StrayStartSpeed;

            Probes[Index] = FBoids3DProbe();
            NextProbeTime[Index] = SimulatedSeconds;
        }

        if (DistanceSquared <= FMath::Square(ReturnDistance))
        {
            State.FollowState = EFishFollowState::Following;
            State.StrayTime = 0.;

            Probes[Index] = FBoids3DProbe();
            NextProbeTime[Index] = SimulatedSeconds;
            continue;
        }

        State.StrayTime += Step;

        const double MinimumStraySpeed =
            State.StrayStartSpeed * SpeedMultiplier;

        State.StraySpeed = FMath::Max(
            MinimumStraySpeed,
            State.StraySpeed
            - double(FMath::Max(0.f, StrayDeceleration)) * Step);
    }
}

// 从基础巡航速度计算运行时奖励，不把奖励写回 CruiseSpeed。
void ABoids3DLeaderPawn::SetFormationMotion(float SpeedMultiplier, float AccelerationMultiplier)
{
    RequestedFormationSpeedMultiplier = FMath::IsFinite(SpeedMultiplier)
        ? FMath::Clamp(SpeedMultiplier, 1.f, 4.f) : 1.f;
    RequestedFormationAccelerationMultiplier = FMath::IsFinite(AccelerationMultiplier)
        ? FMath::Clamp(AccelerationMultiplier, 1.f, 8.f) : 1.f;
}

// 正式切换只改变目标布局与速度需求，绝不重置鱼或迷离状态。
void ABoids3DSchoolActor::SetFormation(EFishFormation NewFormation)
{
    if (NewFormation != EFishFormation::Line
        && NewFormation != EFishFormation::Streamlined
        && NewFormation != EFishFormation::Defense) {
        return;
    }
    if (CurrentFormation == NewFormation) { return; }
    CurrentFormation = NewFormation;
    bCompactTargetsInitialized = false;
    if (IsValid(Leader))
    {
        FormationFrame = Leader->GetActorQuat();
        Leader->SetFormationMotion(GetDesiredSpeedMultiplier(), GetDesiredAccelerationMultiplier());
    }
    RebuildCompactSlots();
}

// 迷离成员暂时保留座位，但不再提供流线体加速奖励。
int32 ABoids3DSchoolActor::GetActiveFollowerCount() const
{
    int32 Count = 0;
    for (const FBoid3DState& State : States)
    {
        Count += State.FollowState == EFishFollowState::Following ? 1 : 0;
    }
    return Count;
}

// 捕食结算接口；攻击方需要读取并应用到真正命中的鱼。
float ABoids3DSchoolActor::GetPredationLossMultiplier() const
{
    return CurrentFormation == EFishFormation::Defense && GetActiveFollowerCount() > 0
        ? FMath::Clamp(DefensePredationLossMultiplier, 0.f, 1.f) : 1.f;
}

// 击散或冲击结算接口，不直接移动任何鱼。
float ABoids3DSchoolActor::GetScatterMultiplier() const
{
    return CurrentFormation == EFishFormation::Defense && GetActiveFollowerCount() > 0
        ? FMath::Clamp(DefenseScatterMultiplier, 0.f, 1.f) : 1.f;
}

// 流线体人数越多，目标巡航速度越高；其他队形恢复基础速度。
float ABoids3DSchoolActor::GetDesiredSpeedMultiplier() const
{
    if (CurrentFormation != EFishFormation::Streamlined) { return 1.f; }
    return FMath::Clamp(
        1.f + GetActiveFollowerCount() * FMath::Max(0.f, StreamSpeedBonusPerFish),
        1.f, FMath::Clamp(StreamMaxSpeedMultiplier, 1.f, 4.f));
}

// 独立控制加速能力，和最高速度奖励分开。
float ABoids3DSchoolActor::GetDesiredAccelerationMultiplier() const
{
    if (CurrentFormation != EFishFormation::Streamlined) { return 1.f; }
    return FMath::Clamp(
        1.f + GetActiveFollowerCount() * FMath::Max(0.f, StreamAccelerationBonusPerFish),
        1.f, FMath::Clamp(StreamMaxAccelerationMultiplier, 1.f, 8.f));
}

// 增加追赶余量，离开流线体减速期间也覆盖首领尚未降下来的速度。
FBoids3DSettings ABoids3DSchoolActor::GetRuntimeSettings() const
{
    FBoids3DSettings Result = Settings;
    float SpeedMultiplier = GetDesiredSpeedMultiplier();
    if (IsValid(Leader))
    {
        // 退出流线体时，跟随鱼速度上限随首领实际减速渐变，不突然截低。
        SpeedMultiplier = FMath::Max(SpeedMultiplier,
            Leader->GetEffectiveCruiseSpeed() / FMath::Max(1.f, Leader->CruiseSpeed));
    }
    const float AccelerationMultiplier = GetDesiredAccelerationMultiplier();
    Result.MaxSpeed = FMath::Max(1.f, Settings.MaxSpeed) * SpeedMultiplier;
    if (IsValid(Leader))
    {
        Result.MaxSpeed = FMath::Max(Result.MaxSpeed,
            Leader->GetEffectiveCruiseSpeed() * FMath::Max(1.15f, FollowerCatchupRatio));
    }
    Result.MaxAcceleration = FMath::Max(
        FMath::Max(1.f, Settings.MaxAcceleration), FMath::Max(1.f, FormationMinAcceleration))
        * AccelerationMultiplier;
    Result.MaxTurnRate = FMath::Max(
        FMath::Max(1.f, Settings.MaxTurnRate), FMath::Max(1.f, FormationMinTurnRate));
    return Result;
}

// 固定基础间距，不靠把更多鱼压进同一体积来容纳新成员。
float ABoids3DSchoolActor::GetSafeFormationSpacing() const
{
    return FMath::Max3(
        FMath::Max(1.f, FormationSpacing),
        FMath::Max(1.f, Settings.SeparationRadius) * 1.1f,
        FMath::Clamp(Environment.Radius, 1.f, 500.f) * 2.f + FMath::Max(0.1f, Environment.SkinWidth) * 2.f);
}

// [核心队形布局] 防御围绕首领对称排列；流线体仍在首领后方形成水滴。
void ABoids3DSchoolActor::RebuildCompactSlots()
{
    CompactLocalSlots.Reset();
    if (CurrentFormation == EFishFormation::Line || States.IsEmpty()) { return; }
    const double Spacing = GetSafeFormationSpacing();
    const double Gap = FMath::Max(FormationLeaderGap, Settings.SeparationRadius * 1.4f + 20.f);
    if (CurrentFormation == EFishFormation::Defense)
    {
        const TArray<FIntVector>& Cells = DefenseFormationCells();
        const int32 Count = FMath::Min(States.Num(), Cells.Num());
        double LeaderClearance = Gap;
        if (IsValid(Leader) && Leader->Body)
        {
            LeaderClearance = Leader->Body->GetScaledSphereRadius() + GetFishCollisionRadius()
                + 2. * FMath::Max(0.1f, Environment.SkinWidth);
        }
        const double DefenseSpacing = FMath::Max3(Spacing, Gap, LeaderClearance);
        CompactLocalSlots.Reserve(Count);
        if (Count == 1)
        {
            // 一条跟随鱼无法包围首领，先安全地护在后方，不占首领中心。
            CompactLocalSlots.Add(FVector(-DefenseSpacing, 0., 0.));
            return;
        }
        const int32 PairedCount = (Count % 2 == 0) ? Count : Count - 3;
        for (int32 Index = 0; Index < PairedCount; ++Index)
        {
            const FIntVector& Cell = Cells[Index];
            CompactLocalSlots.Add(FVector(Cell.X, Cell.Y, Cell.Z) * DefenseSpacing);
        }
        if (Count % 2 != 0)
        {
            // 三个非零点的和为零：奇数队伍同样居中，只调整末尾三条鱼。
            CompactLocalSlots.Add(FVector(DefenseSpacing, 0., 0.));
            CompactLocalSlots.Add(FVector(0., DefenseSpacing, 0.));
            CompactLocalSlots.Add(FVector(-DefenseSpacing, -DefenseSpacing, 0.));
        }
        return;
    }

    const TArray<FIntVector>& Cells = FormationCells(false);
    const int32 Count = FMath::Min(States.Num(), Cells.Num());
    const double Aspect = 1. + FMath::Max(0.f, StreamExtraAspect)
        / (1. + double(Count) / FMath::Max(1.f, StreamRoundnessFishScale));
    double FrontX = -BIG_NUMBER;
    CompactLocalSlots.Reserve(Count);
    for (int32 Index = 0; Index < Count; ++Index)
    {
        const FIntVector& Cell = Cells[Index];
        const FVector Offset(Cell.X * Spacing * Aspect, Cell.Y * Spacing, Cell.Z * Spacing);
        CompactLocalSlots.Add(Offset);
        FrontX = FMath::Max(FrontX, Offset.X);
    }
    for (FVector& Slot : CompactLocalSlots)
    {
        Slot.X -= FrontX + Gap;
    }
}

// [核心队形过渡] 平滑参考朝向、局部形变和世界目标，不瞬移真实鱼。
void ABoids3DSchoolActor::UpdateFormationRuntime(float DeltaSeconds)
{
    if (!IsValid(Leader) || !FMath::IsFinite(DeltaSeconds) || DeltaSeconds <= 0.f) { return; }
    const double Step = FMath::Min(double(DeltaSeconds), 8. / 60.);
    Leader->SetFormationMotion(GetDesiredSpeedMultiplier(), GetDesiredAccelerationMultiplier());
    if (CurrentFormation == EFishFormation::Line)
    {
        bCompactTargetsInitialized = false;
        return;
    }

    const FQuat DesiredFrame = Leader->GetActorQuat();
    if (!bCompactTargetsInitialized)
    {
        FormationFrame = DesiredFrame;
        CurrentLocalSlots.Reset();
        CompactWorldGoals.Reset();
        CompactGoalVelocities.Reset();
    }
    const double Angle = FormationFrame.AngularDistance(DesiredFrame);
    const double RotationStep = FMath::DegreesToRadians(
        FMath::Max(1., double(FormationFrameTurnRate))) * Step;
    if (Angle > 1.e-6)
    {
        FormationFrame = FQuat::Slerp(
            FormationFrame, DesiredFrame, FMath::Min(1., RotationStep / Angle)).GetNormalized();
    }

    RebuildCompactSlots();
    const FVector Origin = Leader->GetActorLocation();
    const int32 OldCount = CurrentLocalSlots.Num();
    CurrentLocalSlots.SetNum(States.Num());
    CompactWorldGoals.SetNum(States.Num());
    CompactGoalVelocities.SetNum(States.Num());
    for (int32 Index = OldCount; Index < States.Num(); ++Index)
    {
        CurrentLocalSlots[Index] = FormationFrame.UnrotateVector(States[Index].Position - Origin);
        CompactWorldGoals[Index] = States[Index].Position;
        CompactGoalVelocities[Index] = States[Index].Velocity;
    }
    bCompactTargetsInitialized = true;

    const FBoids3DSettings RuntimeSettings = GetRuntimeSettings();
    const double MaxGoalSpeed = FMath::Min(double(RuntimeSettings.MaxSpeed) * 0.95, FMath::Max(
        double(Leader->GetEffectiveCruiseSpeed()) * 1.05,
        double(RuntimeSettings.MaxSpeed) * FMath::Clamp(double(FormationTargetSpeedRatio), 0.5, 0.95)));
    const double MaxMorphDistance = FMath::Max(1., double(FormationMorphSpeed)) * Step;
    for (int32 Index = 0; Index < States.Num(); ++Index)
    {
        if (!CompactLocalSlots.IsValidIndex(Index)) { continue; }
        CurrentLocalSlots[Index] +=
            (CompactLocalSlots[Index] - CurrentLocalSlots[Index]).GetClampedToMaxSize(MaxMorphDistance);
        const FVector DesiredPosition = Origin + FormationFrame.RotateVector(CurrentLocalSlots[Index]);
        const FVector PreviousPosition = CompactWorldGoals[Index];
        CompactWorldGoals[Index] +=
            (DesiredPosition - PreviousPosition).GetClampedToMaxSize(MaxGoalSpeed * Step);
        CompactGoalVelocities[Index] = (CompactWorldGoals[Index] - PreviousPosition) / Step;
    }
}

// 1：默认一字队形，沿首领真实路线排队。
void ABoids3DPlayerController::SelectLineFormation()
{
    if (auto* School = FindSchool()) { School->SetFormation(EFishFormation::Line); }
}

// 2：人数越多越接近圆形，同时提高加速与巡航能力。
void ABoids3DPlayerController::SelectStreamlinedFormation()
{
    if (auto* School = FindSchool()) { School->SetFormation(EFishFormation::Streamlined); }
}

// 3：方形防御队形，巡航目标恢复默认速度。
void ABoids3DPlayerController::SelectDefenseFormation()
{
    if (auto* School = FindSchool()) { School->SetFormation(EFishFormation::Defense); }
}
