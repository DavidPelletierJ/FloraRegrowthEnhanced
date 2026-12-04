#pragma once

#include "CoreMinimal.h"
#include "Subsystem/ModSubsystem.h"
#include "FGSaveInterface.h"
#include "FRERegrowthSubsystem.generated.h"

/**
 * Runs on the host. Every few seconds it looks at all cut-down foliage, starts a timer for anything new,
 * and regrows whatever has waited long enough and is far enough away from every building.
 *
 * Settings come from the mod's config (Mods menu):
 *   Enabled               (bool)
 *   BufferDistanceMeters  (float slider)  - minimum distance from any building
 *   RegrowthTimeHours     (float slider)  - in-game hours before regrowth, 0 = immediately
 *   RegrowthsPerCheck     (int slider)    - most plants that regrow per check
 *   CheckIntervalSeconds  (int slider)    - real seconds between checks
 */
UCLASS()
class FLORAREGROWTHENHANCED_API AFRERegrowthSubsystem : public AModSubsystem, public IFGSaveInterface
{
	GENERATED_BODY()
public:
	AFRERegrowthSubsystem();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	// Begin IFGSaveInterface
	virtual void PreSaveGame_Implementation(int32 SaveVersion, int32 GameVersion) override {}
	virtual void PostSaveGame_Implementation(int32 SaveVersion, int32 GameVersion) override {}
	virtual void PreLoadGame_Implementation(int32 SaveVersion, int32 GameVersion) override {}
	virtual void PostLoadGame_Implementation(int32 SaveVersion, int32 GameVersion) override {}
	virtual void GatherDependencies_Implementation(TArray<UObject*>& OutDependentObjects) override {}
	virtual bool NeedTransform_Implementation() override { return false; }
	virtual bool ShouldSave_Implementation() const override { return true; }
	// End IFGSaveInterface

	/** Runs one regrowth pass now. */
	UFUNCTION(BlueprintCallable, Category = "Flora Regrowth")
	void RunRegrowthPass();

private:
	struct FSettings
	{
		bool bEnabled = true;
		float BufferMeters = 6.f;
		float RegrowthHours = 24.f;
		int32 MaxRegrowthsPerPass = 300;
		int32 CheckIntervalSeconds = 30;
	};
	FSettings ReadSettings() const;

	/** Timer callback: runs a pass, then schedules the next one using the current interval setting. */
	void OnPassTimer();
	void ScheduleNextPass(float DelaySeconds);

	/** Real seconds that one in-game hour lasts in this save. */
	float GetSecondsPerGameHour() const;

	/**
	 * Play time (seconds) when this save first ran with the mod. Foliage that was already removed before then
	 * counts as cut at this moment, so we don't need to store a timer for each of the (often millions of) old removals.
	 */
	UPROPERTY(SaveGame)
	int32 mTrackingStartedAt = -1;

	/** Cut time (total play seconds) of foliage removed after tracking started. Keyed by FFRECore::LocationKey. */
	UPROPERTY(SaveGame)
	TMap<uint32, int32> mCutAt;

	struct FCellTypeKey
	{
		FIntVector Cell;
		const class UFoliageType* Type = nullptr;
		bool operator==(const FCellTypeKey& Other) const { return Cell == Other.Cell && Type == Other.Type; }
		friend uint32 GetTypeHash(const FCellTypeKey& Key) { return HashCombine(GetTypeHash(Key.Cell), GetTypeHash(Key.Type)); }
	};

	/** Length of each removal list at the previous pass. Anything beyond it is a fresh cut. Not saved. */
	TMap<FCellTypeKey, int32> mKnownCounts;
	/** Foliage cells we have looked at this session. A new list in one of these is all fresh cuts. Not saved. */
	TSet<FIntVector> mVisitedCells;

	FTimerHandle mPassTimer;
};
