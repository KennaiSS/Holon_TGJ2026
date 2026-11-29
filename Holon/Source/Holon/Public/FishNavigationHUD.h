#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "FishNavigationHUD.generated.h"

class AHUD;
class AActor;
class ABoids3DSchoolActor;
class UCanvas;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UTexture2D;

/** One baked top-down map. Image U points along world +X; image V along +Y. */
USTRUCT(BlueprintType)
struct HOLON_API FFishNavigationMapDefinition
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Map")
    FName LevelPackage;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Map")
    FVector2D WorldMin = FVector2D(-19000., -19000.);
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Map")
    FVector2D WorldMax = FVector2D(19000., 65000.);
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Map")
    TSoftObjectPtr<UTexture2D> BaseMap;
};

/** Editable presentation and exploration settings; loaded by the existing HUD. */
UCLASS(BlueprintType)
class HOLON_API UFishNavigationSettings : public UDataAsset
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Maps")
    TArray<FFishNavigationMapDefinition> Maps;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Maps")
    TSoftObjectPtr<UMaterialInterface> MapMaterial;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Layout", meta=(ClampMin="80"))
    float MapDiameter = 220.f;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Layout", meta=(ClampMin="100"))
    float ReferenceHeight = 900.f;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Layout", meta=(ClampMin="0"))
    float Margin = 28.f;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Layout", meta=(ClampMin="0", ClampMax="1"))
    float MapOpacity = 0.96f;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Map", meta=(ClampMin="100", Units="cm"))
    float ViewRadius = 3500.f;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Exploration", meta=(ClampMin="50", Units="cm"))
    float RevealRadius = 1100.f;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Exploration", meta=(ClampMin="64", ClampMax="1024"))
    int32 FogResolution = 512;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Exploration", meta=(ClampMin="0.02"))
    float RevealInterval = 0.12f;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Exploration", meta=(ClampMin="0", Units="cm"))
    float RevealMoveThreshold = 80.f;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Style")
    FLinearColor BorderColor = FLinearColor(0.48f, 0.72f, 0.70f, 0.82f);
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Style")
    FLinearColor ArrowColor = FLinearColor(1.f, 0.94f, 0.72f, 1.f);
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Style")
    FLinearColor SelectedFormationColor = FLinearColor(1.f, 0.95f, 0.76f, 1.f);
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Style")
    FLinearColor InactiveFormationColor = FLinearColor(0.54f, 0.70f, 0.70f, 0.46f);

    // Find the definition for a normalized, non-PIE level package.
    const FFishNavigationMapDefinition* FindMap(FName Package) const;
};

/** Transient session memory; its textures and pixels survive OpenLevel reloads. */
USTRUCT()
struct FFishExplorationMapState
{
    GENERATED_BODY()
    UPROPERTY(Transient)
    TObjectPtr<UTexture2D> Texture;
    UPROPERTY(Transient)
    TArray<uint8> Pixels;
    int32 Resolution = 0;
    int32 RevealedPixelCount = 0;
    bool bHasPreviousPosition = false;
    bool bUploadPending = false;
    FVector2D PreviousPosition = FVector2D::ZeroVector;
};

/** Per-level exploration persists for this GameInstance, not on disk. */
UCLASS()
class HOLON_API UFishExplorationSubsystem : public UGameInstanceSubsystem
{
    GENERATED_BODY()
public:
    // Normalize the current level name so PIE prefixes do not create extra maps.
    static FName GetLevelPackage(const UWorld* World);
    // Return/create the map's transient mask, uploading changed CPU pixels as needed.
    UTexture2D* GetFogTexture(FName Package, int32 Resolution);
    // Reveal around the leader and interpolate short movement segments only.
    bool Reveal(FName Package, const FFishNavigationMapDefinition& Definition,
        FVector2D Position, float Radius, float MoveThreshold, int32 Resolution);
    // Break drawing continuity after respawn, travel, or cinematic movement.
    void BreakTrail(FName Package);
    // Count pixels touched by exploration, for UI state and verification.
    int32 GetRevealCount(FName Package) const;
private:
    // Initialize a mask once; switching maps never clears another map's memory.
    FFishExplorationMapState& EnsureState(FName Package, int32 Resolution);
    // Add one soft-edged world-space brush without darkening previous exploration.
    bool Stamp(FFishExplorationMapState& State, const FFishNavigationMapDefinition& Definition,
        FVector2D Position, float Radius);
    // Upload an owned pixel copy; render-thread cleanup never references this UObject.
    void Upload(FFishExplorationMapState& State);
    UPROPERTY(Transient)
    TMap<FName, FFishExplorationMapState> MapStates;
};

/** Canvas renderer owned by ABoids3DHUD; it creates no input-handling widgets. */
UCLASS()
class HOLON_API UFishNavigationHUDRenderer : public UObject
{
    GENERATED_BODY()
public:
    // Draw the circular map, moving heading marker, and true selected formation.
    void Draw(AHUD& HUD, UCanvas* Canvas);
    // Break brush continuity when HUD rendering is suppressed by the owning AHUD.
    void SuspendExploration(UWorld* World);
    UPROPERTY(Transient, BlueprintReadOnly, Category="Navigation")
    FName LevelPackage;
    UPROPERTY(Transient, BlueprintReadOnly, Category="Navigation")
    int32 RevealCount = 0;
    UPROPERTY(Transient, BlueprintReadOnly, Category="Navigation")
    int32 DisplayedFormation = 1;
    UPROPERTY(Transient, BlueprintReadOnly, Category="Navigation")
    TObjectPtr<UMaterialInstanceDynamic> MapMID;
private:
    // Read existing stage presentation flags without adding Blueprint dependencies.
    bool IsPresentationHidden(UWorld* World);
    // Fetch/cache the current world's school; old actors expire during travel.
    ABoids3DSchoolActor* ResolveSchool(UWorld* World);
    UPROPERTY(Transient)
    TObjectPtr<UFishNavigationSettings> Settings;
    TWeakObjectPtr<ABoids3DSchoolActor> CachedSchool;
    TWeakObjectPtr<AActor> CachedStageFlow;
    TWeakObjectPtr<UWorld> CachedWorld;
    FName MaterialLevelPackage;
    double NextRevealTime = 0.;
    bool bRevealWasAllowed = false;
};
