#pragma once

#include "CoreMinimal.h"

class AFGFoliageRemovalSubsystem;
class UFoliageType;

/**
 * Everything that touches the game's private foliage-removal data lives here.
 * FFRECore is declared a friend of AFGFoliageRemovalSubsystem and FFoliageRemovalSaveDataForFoliageType
 * through Config/AccessTransformers.ini.
 */
class FLORAREGROWTHENHANCED_API FFRECore
{
public:
	/** Hooks the game so we remember the exact transform (position, rotation, scale) of foliage before it is removed. */
	static void InstallHooks();

	/**
	 * Calls Fn once per (cell, foliage type) with that list of removed locations.
	 * The game only ever appends to these lists, so entries past a previously seen count are new removals.
	 */
	static void ForEachRemovalList(AFGFoliageRemovalSubsystem* Subsystem,
		TFunctionRef<bool(const FIntVector& Cell)> CellFilter,
		TFunctionRef<void(const FIntVector& Cell, const UFoliageType* Type, const TArray<FVector>& Locations)> Fn);

	/** Number of transforms currently remembered (for diagnostics). */
	static int32 NumCachedTransforms();

	struct FRegrowResult
	{
		/** Removed from the game's save data: these will be present the next time the area loads. */
		int32 Unrecorded = 0;
		/** Also put back into the world immediately, because the area is loaded and we knew the original transform. */
		int32 RestoredNow = 0;
		/** How many were in an area that is currently loaded (diagnostic). */
		int32 InLoadedArea = 0;
		/** Put back immediately with an approximate rotation and scale, because the original transform was unknown. */
		int32 Approximate = 0;
	};

	/** Brings back the given removed foliage instances of one foliage type in one cell. */
	static FRegrowResult Regrow(AFGFoliageRemovalSubsystem* Subsystem, const FIntVector& Cell,
		const UFoliageType* Type, const TArray<FVector>& Locations);

	/** Stable key for a foliage location, shared by the transform cache and the regrowth timers. */
	static uint32 LocationKey(const FVector& Location);

private:
	static void RememberTransformsBeforeRemoval(AFGFoliageRemovalSubsystem* Self, class AInstancedFoliageActor* IFA);
};
