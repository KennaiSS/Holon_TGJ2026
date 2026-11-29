#include "FishNavigationHUD.h"
#include "Boids3DLabActors.h"
#include "FishLevelFlow.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/PackageName.h"
#include "TextureResource.h"
#include "UObject/UnrealType.h"

// Find a baked map using its full, stable package name.
const FFishNavigationMapDefinition* UFishNavigationSettings::FindMap(FName Package) const
{
    return Maps.FindByPredicate([Package](const FFishNavigationMapDefinition& Item)
        { return Item.LevelPackage == Package; });
}

// Strip UEDPIE prefixes, matching the level-flow subsystem's travel keys.
FName UFishExplorationSubsystem::GetLevelPackage(const UWorld* World)
{
    if (!World) { return NAME_None; }
    const FString Directory = FPackageName::GetLongPackagePath(World->GetOutermost()->GetName());
    return FName(*(Directory / UGameplayStatics::GetCurrentLevelName(World, true)));
}

// Create one strong-referenced transient texture for each level in this session.
FFishExplorationMapState& UFishExplorationSubsystem::EnsureState(FName Package, int32 RequestedResolution)
{
    FFishExplorationMapState& State = MapStates.FindOrAdd(Package);
    if (State.Texture && State.Resolution > 0) { return State; }
    State.Resolution = FMath::Clamp(RequestedResolution, 64, 1024);
    State.Pixels.Init(0, State.Resolution * State.Resolution);
    State.Texture = UTexture2D::CreateTransient(State.Resolution, State.Resolution, PF_B8G8R8A8);
    if (State.Texture)
    {
        State.Texture->SRGB = false;
        State.Texture->NeverStream = true;
        State.Texture->Filter = TF_Bilinear;
        State.Texture->AddressX = TA_Clamp;
        State.Texture->AddressY = TA_Clamp;
        State.Texture->UpdateResource();
        State.bUploadPending = true;
    }
    return State;
}

// Return the existing mask and publish any changes deferred from the prior frame.
UTexture2D* UFishExplorationSubsystem::GetFogTexture(FName Package, int32 Resolution)
{
    FFishExplorationMapState& State = EnsureState(Package, Resolution);
    if (State.bUploadPending) { Upload(State); }
    return State.Texture;
}

// Rasterize a circular world-space brush; max blending makes discovery permanent.
bool UFishExplorationSubsystem::Stamp(FFishExplorationMapState& State,
    const FFishNavigationMapDefinition& Definition, FVector2D Position, float Radius)
{
    const FVector2D Extent = Definition.WorldMax - Definition.WorldMin;
    if (Extent.X <= 1. || Extent.Y <= 1. || Radius <= 0.f || State.Resolution <= 0) { return false; }
    const int32 Size = State.Resolution;
    const FVector2D UV = (Position - Definition.WorldMin) / Extent;
    const int32 MinX = FMath::Clamp(FMath::FloorToInt((UV.X - Radius / Extent.X) * Size), 0, Size - 1);
    const int32 MaxX = FMath::Clamp(FMath::CeilToInt((UV.X + Radius / Extent.X) * Size), 0, Size - 1);
    const int32 MinY = FMath::Clamp(FMath::FloorToInt((UV.Y - Radius / Extent.Y) * Size), 0, Size - 1);
    const int32 MaxY = FMath::Clamp(FMath::CeilToInt((UV.Y + Radius / Extent.Y) * Size), 0, Size - 1);
    const double Inner = Radius * 0.72;
    const double Feather = FMath::Max(1., double(Radius) - Inner);
    bool bChanged = false;
    for (int32 Y = MinY; Y <= MaxY; ++Y)
    {
        const double WorldY = Definition.WorldMin.Y + (double(Y) + 0.5) / Size * Extent.Y;
        for (int32 X = MinX; X <= MaxX; ++X)
        {
            const double WorldX = Definition.WorldMin.X + (double(X) + 0.5) / Size * Extent.X;
            const double Distance = FVector2D::Distance(Position, FVector2D(WorldX, WorldY));
            if (Distance >= Radius) { continue; }
            double Weight = FMath::Clamp((double(Radius) - Distance) / Feather, 0., 1.);
            Weight = Weight * Weight * (3. - 2. * Weight);
            const uint8 Value = uint8(FMath::Clamp(FMath::RoundToInt(Weight * 255.), 0, 255));
            uint8& Pixel = State.Pixels[Y * Size + X];
            if (Value > Pixel)
            {
                if (Pixel == 0) { ++State.RevealedPixelCount; }
                Pixel = Value;
                bChanged = true;
            }
        }
    }
    return bChanged;
}

// Stamp only meaningful movement; interpolate short moves and never bridge long teleports.
bool UFishExplorationSubsystem::Reveal(FName Package,
    const FFishNavigationMapDefinition& Definition, FVector2D Position,
    float Radius, float MoveThreshold, int32 Resolution)
{
    if (Package.IsNone() || Position.ContainsNaN() || !FMath::IsFinite(Radius) || Radius <= 0.f) { return false; }
    FFishExplorationMapState& State = EnsureState(Package, Resolution);
    const double Distance = State.bHasPreviousPosition
        ? FVector2D::Distance(Position, State.PreviousPosition) : BIG_NUMBER;
    if (State.bHasPreviousPosition && Distance < FMath::Max(0.f, MoveThreshold)) { return false; }
    bool bChanged = false;
    if (State.bHasPreviousPosition && Distance <= double(Radius) * 4.)
    {
        const int32 Steps = FMath::Clamp(FMath::CeilToInt(Distance / FMath::Max(1., double(Radius) * 0.45)), 1, 12);
        for (int32 Index = 1; Index <= Steps; ++Index)
        {
            bChanged |= Stamp(State, Definition,
                FMath::Lerp(State.PreviousPosition, Position, double(Index) / Steps), Radius);
        }
    }
    else { bChanged = Stamp(State, Definition, Position, Radius); }
    State.PreviousPosition = Position;
    State.bHasPreviousPosition = true;
    State.bUploadPending |= bChanged;
    if (State.bUploadPending) { Upload(State); }
    return bChanged;
}

// Respawns and scripted movement retain explored pixels but start a fresh brush trail.
void UFishExplorationSubsystem::BreakTrail(FName Package)
{
    if (FFishExplorationMapState* State = MapStates.Find(Package)) { State->bHasPreviousPosition = false; }
}

// Expose a cheap progress counter without reading back GPU texture data.
int32 UFishExplorationSubsystem::GetRevealCount(FName Package) const
{
    const FFishExplorationMapState* State = MapStates.Find(Package);
    return State ? State->RevealedPixelCount : 0;
}

// Give the render command its own allocations; their cleanup is safe after HUD/world teardown.
void UFishExplorationSubsystem::Upload(FFishExplorationMapState& State)
{
    if (!State.Texture || !State.Texture->GetResource() || State.Pixels.IsEmpty()) { return; }
    const int32 Size = State.Resolution;
    const SIZE_T ByteCount = SIZE_T(Size) * Size * 4;
    uint8* Data = static_cast<uint8*>(FMemory::Malloc(ByteCount));
    for (int32 Index = 0; Index < State.Pixels.Num(); ++Index)
    {
        const uint8 Value = State.Pixels[Index];
        Data[Index * 4] = Value;
        Data[Index * 4 + 1] = Value;
        Data[Index * 4 + 2] = Value;
        Data[Index * 4 + 3] = 255;
    }
    FUpdateTextureRegion2D* Region = new FUpdateTextureRegion2D(0, 0, 0, 0, Size, Size);
    State.Texture->UpdateTextureRegions(0, 1, Region, uint32(Size * 4), 4, Data,
        [](uint8* Pixels, const FUpdateTextureRegion2D* Regions)
        {
            FMemory::Free(Pixels);
            delete Regions;
        });
    State.bUploadPending = false;
}

// Cache the current stage flow and read its existing start/cinematic booleans.
bool UFishNavigationHUDRenderer::IsPresentationHidden(UWorld* World)
{
    if (!World) { return true; }
    if (CachedWorld.Get() != World)
    {
        CachedWorld = World;
        CachedSchool.Reset();
        CachedStageFlow.Reset();
        bRevealWasAllowed = false;
        for (TActorIterator<AActor> It(World); It; ++It)
        {
            if (FindFProperty<FBoolProperty>(It->GetClass(), TEXT("GameStarted")))
            {
                CachedStageFlow = *It;
                break;
            }
        }
    }
    const AActor* Flow = CachedStageFlow.Get();
    if (!Flow) { return false; }
    // Read-only reflection keeps this renderer independent of the stage Blueprint class.
    auto Read = [Flow](FName Name, bool Fallback)
    {
        const FBoolProperty* Property = FindFProperty<FBoolProperty>(Flow->GetClass(), Name);
        return Property ? Property->GetPropertyValue_InContainer(Flow) : Fallback;
    };
    return !Read(TEXT("GameStarted"), true) || Read(TEXT("CS01Playing"), false)
        || Read(TEXT("FirstEnemyRevealPlaying"), false);
}

// Resolve the school once per world; never retain a raw pointer across OpenLevel.
ABoids3DSchoolActor* UFishNavigationHUDRenderer::ResolveSchool(UWorld* World)
{
    if (CachedSchool.IsValid() && CachedSchool->GetWorld() == World) { return CachedSchool.Get(); }
    for (TActorIterator<ABoids3DSchoolActor> It(World); It; ++It) { CachedSchool = *It; return *It; }
    return nullptr;
}

// Hidden HUD frames still notify this method, so their movement is not painted after resuming.
void UFishNavigationHUDRenderer::SuspendExploration(UWorld* World)
{
    UGameInstance* Instance = World ? World->GetGameInstance() : nullptr;
    UFishExplorationSubsystem* Exploration = Instance ? Instance->GetSubsystem<UFishExplorationSubsystem>() : nullptr;
    if (Exploration && !LevelPackage.IsNone()) { Exploration->BreakTrail(LevelPackage); }
    bRevealWasAllowed = false;
}

// Render navigation only during gameplay and reveal only the controlled leader's neighborhood.
void UFishNavigationHUDRenderer::Draw(AHUD& HUD, UCanvas* Canvas)
{
    UWorld* World = HUD.GetWorld();
    APlayerController* Player = HUD.GetOwningPlayerController();
    ABoids3DLeaderPawn* Leader = Player ? Cast<ABoids3DLeaderPawn>(Player->GetPawn()) : nullptr;
    UGameInstance* Instance = World ? World->GetGameInstance() : nullptr;
    UFishExplorationSubsystem* Exploration = Instance ? Instance->GetSubsystem<UFishExplorationSubsystem>() : nullptr;
    auto* Flow = UFishLevelFlowSubsystem::Get(&HUD);
    const bool bAllowed = Canvas && Player && Leader && Exploration && !Leader->IsDead()
        && Player->GetViewTarget() == Leader && Player->IsActorTickEnabled()
        && (!Flow || !Flow->IsTransitioning()) && !IsPresentationHidden(World);
    if (!bAllowed)
    {
        SuspendExploration(World);
        return;
    }
    if (!Settings)
    {
        Settings = LoadObject<UFishNavigationSettings>(nullptr,
            TEXT("/Game/Gameplay/UI/Navigation/DA_FishNavigation.DA_FishNavigation"));
    }
    if (!Settings) { return; }
    const FName Package = UFishExplorationSubsystem::GetLevelPackage(World);
    const FFishNavigationMapDefinition* Definition = Settings->FindMap(Package);
    if (!Definition) { return; }
    const FVector2D Extent = Definition->WorldMax - Definition->WorldMin;
    if (Extent.X <= 1. || Extent.Y <= 1.) { return; }
    UTexture2D* Fog = Exploration->GetFogTexture(Package, Settings->FogResolution);
    if (!Fog) { return; }
    if (!MapMID || MaterialLevelPackage != Package)
    {
        UMaterialInterface* Material = Settings->MapMaterial.LoadSynchronous();
        UTexture2D* Base = Definition->BaseMap.LoadSynchronous();
        if (!Material || !Base) { return; }
        MapMID = UMaterialInstanceDynamic::Create(Material, this);
        if (!MapMID) { return; }
        MapMID->SetTextureParameterValue(TEXT("BaseMap"), Base);
        MapMID->SetTextureParameterValue(TEXT("FogMap"), Fog);
        MaterialLevelPackage = Package;
        bRevealWasAllowed = false;
    }
    LevelPackage = Package;
    const FVector Location = Leader->GetActorLocation();
    const FVector2D Position(Location.X, Location.Y);
    if (!bRevealWasAllowed) { Exploration->BreakTrail(Package); NextRevealTime = 0.; }
    bRevealWasAllowed = true;
    const double Now = World->GetRealTimeSeconds();
    if (Now >= NextRevealTime)
    {
        Exploration->Reveal(Package, *Definition, Position, Settings->RevealRadius,
            Settings->RevealMoveThreshold, Settings->FogResolution);
        NextRevealTime = Now + FMath::Max(0.02f, Settings->RevealInterval);
    }
    RevealCount = Exploration->GetRevealCount(Package);
    const FVector2D CenterUV = (Position - Definition->WorldMin) / Extent;
    const float Yaw = Leader->OrthoCamera ? Leader->OrthoCamera->GetComponentRotation().Yaw
        : (Player->PlayerCameraManager ? Player->PlayerCameraManager->GetCameraRotation().Yaw : 45.f);
    const double Angle = FMath::DegreesToRadians(double(Yaw));
    const FVector2D Up(FMath::Cos(Angle), FMath::Sin(Angle));
    const FVector2D Right(-Up.Y, Up.X);
    const FVector2D Down = -Up;
    const double DiameterWorld = FMath::Max(100.f, Settings->ViewRadius) * 2.;
    const FVector2D UVRight = Right * DiameterWorld / Extent;
    const FVector2D UVDown = Down * DiameterWorld / Extent;
    MapMID->SetVectorParameterValue(TEXT("CenterUV"), FLinearColor(CenterUV.X, CenterUV.Y, 0., 0.));
    MapMID->SetVectorParameterValue(TEXT("UVRight"), FLinearColor(UVRight.X, UVRight.Y, 0., 0.));
    MapMID->SetVectorParameterValue(TEXT("UVDown"), FLinearColor(UVDown.X, UVDown.Y, 0., 0.));
    MapMID->SetScalarParameterValue(TEXT("MapOpacity"), FMath::Clamp(Settings->MapOpacity, 0.f, 1.f));
    const float Scale = FMath::Clamp(Canvas->ClipY / FMath::Max(100.f, Settings->ReferenceHeight), 0.5f, 2.f);
    const float Diameter = FMath::Max(80.f, Settings->MapDiameter) * Scale;
    const float Margin = FMath::Max(0.f, Settings->Margin) * Scale;
    const FVector2D Center(Margin + Diameter * 0.5f, Margin + Diameter * 0.5f);
    HUD.DrawMaterial(MapMID, Margin, Margin, Diameter, Diameter, 0.f, 0.f, 1.f, 1.f);
    const int32 Segments = 96;
    for (int32 Index = 0; Index < Segments; ++Index)
    {
        const double A = 2. * PI * Index / Segments;
        const double B = 2. * PI * (Index + 1) / Segments;
        const FVector2D P = Center + FVector2D(FMath::Cos(A), FMath::Sin(A)) * (Diameter * 0.5);
        const FVector2D Q = Center + FVector2D(FMath::Cos(B), FMath::Sin(B)) * (Diameter * 0.5);
        HUD.DrawLine(P.X, P.Y, Q.X, Q.Y, Settings->BorderColor, 1.25f * Scale);
    }
    FVector2D Heading(Leader->GetActorForwardVector().X, Leader->GetActorForwardVector().Y);
    Heading.Normalize();
    FVector2D Arrow(FVector2D::DotProduct(Heading, Right), -FVector2D::DotProduct(Heading, Up));
    if (!Arrow.Normalize()) { Arrow = FVector2D(0., -1.); }
    const FVector2D Wing(-Arrow.Y, Arrow.X);
    const FVector2D Tip = Center + Arrow * (10. * Scale);
    const FVector2D Left = Center - Arrow * (7. * Scale) + Wing * (5. * Scale);
    const FVector2D RightTip = Center - Arrow * (7. * Scale) - Wing * (5. * Scale);
    HUD.DrawLine(Tip.X, Tip.Y, Left.X, Left.Y, Settings->ArrowColor, 2.f * Scale);
    HUD.DrawLine(Left.X, Left.Y, RightTip.X, RightTip.Y, Settings->ArrowColor, 2.f * Scale);
    HUD.DrawLine(RightTip.X, RightTip.Y, Tip.X, Tip.Y, Settings->ArrowColor, 2.f * Scale);
    ABoids3DSchoolActor* School = ResolveSchool(World);
    DisplayedFormation = School ? FMath::Clamp(int32(School->CurrentFormation) + 1, 1, 3) : 1;
    UFont* Font = GEngine ? GEngine->GetLargeFont() : nullptr;
    if (!Font) { return; }
    for (int32 Number = 1; Number <= 3; ++Number)
    {
        const FString Text = FString::FromInt(Number);
        const bool bSelected = Number == DisplayedFormation;
        const float TextScale = 1.2f * Scale;
        float Width = 0.f, Height = 0.f;
        HUD.GetTextSize(Text, Width, Height, Font, TextScale);
        const float X = Margin + Diameter + 34.f * Scale;
        const float Y = Center.Y + (Number - 2) * 43.f * Scale;
        HUD.DrawText(Text, bSelected ? Settings->SelectedFormationColor : Settings->InactiveFormationColor,
            X - Width * 0.5f, Y - Height * 0.5f, Font, TextScale, false);
        if (bSelected)
        {
            HUD.DrawLine(X - 15.f * Scale, Y - 6.f * Scale, X - 15.f * Scale,
                Y + 6.f * Scale, Settings->SelectedFormationColor, 2.f * Scale);
        }
    }
}
