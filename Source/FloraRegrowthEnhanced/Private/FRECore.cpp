#include "FRECore.h"
#include "FloraRegrowthEnhancedModule.h"
#include "FGFoliageRemovalSubsystem.h"
#include "InstancedFoliageActor.h"
#include "FoliageType.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Patching/NativeHookManager.h"

namespace
{
	/**
	 * Original transforms of foliage instances that have been removed, keyed by FFRECore::LocationKey.
	 * Only lives in memory: it is refilled every time an area streams in (ApplyInitialRemovals hook)
	 * and whenever something is cut (RemoveFoliageInstance(s) hooks).
	 */
	TMap<uint32, FTransform> GTransformCache;
	TWeakObjectPtr<UWorld> GTransformCacheWorld;

	TMap<uint32, FTransform>& CacheFor(const UWorld* World)
	{
		if (GTransformCacheWorld.Get() != World)
		{
			GTransformCache.Reset();
			GTransformCacheWorld = const_cast<UWorld*>(World);
		}
		return GTransformCache;
	}

	void CacheInstance(UHierarchicalInstancedStaticMeshComponent* HISM, int32 InstanceId)
	{
		if (!HISM || !HISM->IsValidInstance(InstanceId))
		{
			return;
		}
		FTransform Transform;
		if (HISM->GetInstanceTransform(InstanceId, Transform, /*bWorldSpace*/ true))
		{
			CacheFor(HISM->GetWorld()).Add(FFRECore::LocationKey(Transform.GetLocation()), Transform);
		}
	}
}

uint32 FFRECore::LocationKey(const FVector& Location)
{
	return AFGFoliageRemovalSubsystem::HashFoliageInstanceLocation(Location);
}

void FFRECore::RememberTransformsBeforeRemoval(AFGFoliageRemovalSubsystem* Self, AInstancedFoliageActor* IFA)
{
	// Diagnostics: the first few calls are logged in detail so we can see what the game hands us.
	static int32 CallCount = 0;
	const bool bLogDetail = ++CallCount <= 15;

	if (!Self || !IFA)
	{
		return;
	}
	const FIntVector Cell = Self->GetFoliageCellForIFA(IFA);
	const FFoliageRemovalSaveDataPerCell* CellData = Self->mSaveData.Find(Cell);
	if (bLogDetail)
	{
		TInlineComponentArray<UHierarchicalInstancedStaticMeshComponent*> DebugHISMs(IFA);
		int32 DebugInstances = 0;
		for (const UHierarchicalInstancedStaticMeshComponent* HISM : DebugHISMs)
		{
			DebugInstances += HISM ? HISM->GetInstanceCount() : 0;
		}
		UE_LOG(LogFloraRegrowth, Log, TEXT("ApplyInitialRemovals #%d: IFA %s, cell %s, %d removal cells on record, cell found: %s, %d HISMs with %d instances"),
			CallCount, *IFA->GetName(), *Cell.ToString(), Self->mSaveData.Num(), CellData ? TEXT("yes") : TEXT("no"),
			DebugHISMs.Num(), DebugInstances);
	}
	if (!CellData)
	{
		return;
	}

	TSet<uint32> RemovedKeys;
	for (const auto& TypeAndData : CellData->SaveDataMap)
	{
		for (const FVector& Location : TypeAndData.Value.RemovedLocations)
		{
			RemovedKeys.Add(LocationKey(Location));
		}
	}
	if (RemovedKeys.IsEmpty())
	{
		return;
	}

	TMap<uint32, FTransform>& Cache = CacheFor(IFA->GetWorld());
	int32 Cached = 0;
	TInlineComponentArray<UHierarchicalInstancedStaticMeshComponent*> HISMs(IFA);
	for (UHierarchicalInstancedStaticMeshComponent* HISM : HISMs)
	{
		const int32 Count = HISM ? HISM->GetInstanceCount() : 0;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			FTransform Transform;
			if (HISM->GetInstanceTransform(Index, Transform, /*bWorldSpace*/ true))
			{
				const uint32 Key = LocationKey(Transform.GetLocation());
				if (RemovedKeys.Contains(Key))
				{
					Cache.Add(Key, Transform);
					++Cached;
				}
			}
		}
	}
	if (bLogDetail)
	{
		UE_LOG(LogFloraRegrowth, Log, TEXT("Cell %s streamed in: remembered %d of %d removed foliage transforms"),
			*Cell.ToString(), Cached, RemovedKeys.Num());
	}
}

void FFRECore::InstallHooks()
{
	// Handlers are defined outside the macros: commas inside template arguments would break macro parsing.

	// An area of the map streams in: the game is about to delete every instance listed in its removal data.
	// Remember their transforms first so we can put them back later without reloading.
	auto OnApplyInitialRemovals = [](auto& Scope, AFGFoliageRemovalSubsystem* Self, AInstancedFoliageActor* IFA)
	{
		RememberTransformsBeforeRemoval(Self, IFA);
	};
	SUBSCRIBE_METHOD(AFGFoliageRemovalSubsystem::ApplyInitialRemovals, OnApplyInitialRemovals);

	// Something gets cut or cleared during play: remember what it looked like.
	using FRemoveSingleSignature = bool (AFGFoliageRemovalSubsystem::*)(UHierarchicalInstancedStaticMeshComponent*, int32, FTransform*);
	auto OnRemoveSingle = [](auto& Scope, AFGFoliageRemovalSubsystem* Self, UHierarchicalInstancedStaticMeshComponent* HISM,
		int32 InstanceId, FTransform* OutTransform)
	{
		CacheInstance(HISM, InstanceId);
	};
	SUBSCRIBE_METHOD_EXPLICIT(FRemoveSingleSignature, AFGFoliageRemovalSubsystem::RemoveFoliageInstance, OnRemoveSingle);

	auto OnRemoveMany = [](auto& Scope, AFGFoliageRemovalSubsystem* Self, APlayerController* Instigator,
		UHierarchicalInstancedStaticMeshComponent* HISM, const TArray<int32>& InstanceIds, TArray<FTransform>* OutTransforms)
	{
		for (const int32 InstanceId : InstanceIds)
		{
			CacheInstance(HISM, InstanceId);
		}
	};
	SUBSCRIBE_METHOD(AFGFoliageRemovalSubsystem::RemoveFoliageInstances, OnRemoveMany);

	UE_LOG(LogFloraRegrowth, Log, TEXT("Foliage hooks installed"));
}

void FFRECore::ForEachRemovalList(AFGFoliageRemovalSubsystem* Subsystem,
	TFunctionRef<bool(const FIntVector&)> CellFilter,
	TFunctionRef<void(const FIntVector&, const UFoliageType*, const TArray<FVector>&)> Fn)
{
	if (!Subsystem)
	{
		return;
	}
	for (const auto& CellAndData : Subsystem->mSaveData)
	{
		if (!CellFilter(CellAndData.Key))
		{
			continue;
		}
		for (const auto& TypeAndData : CellAndData.Value.SaveDataMap)
		{
			const UFoliageType* Type = TypeAndData.Key;
			if (Type && !TypeAndData.Value.RemovedLocations.IsEmpty())
			{
				Fn(CellAndData.Key, Type, TypeAndData.Value.RemovedLocations);
			}
		}
	}
}

int32 FFRECore::NumCachedTransforms()
{
	return GTransformCache.Num();
}

FFRECore::FRegrowResult FFRECore::Regrow(AFGFoliageRemovalSubsystem* Subsystem, const FIntVector& Cell,
	const UFoliageType* Type, const TArray<FVector>& Locations)
{
	FRegrowResult Result;
	if (!Subsystem || !Type || Locations.IsEmpty())
	{
		return Result;
	}

	FFoliageRemovalSaveDataPerCell* CellData = Subsystem->mSaveData.Find(Cell);
	FFoliageRemovalSaveDataForFoliageType* Data = CellData ? CellData->SaveDataMap.Find(Type) : nullptr;
	if (!Data)
	{
		return Result;
	}

	TSet<uint32> WantedKeys;
	for (const FVector& Location : Locations)
	{
		WantedKeys.Add(LocationKey(Location));
	}

	// Rebuild the removal list without the regrowing locations, keeping the original order. KeptBefore[i] is how many
	// were kept in front of old position i, which moves the buckets below.
	const int32 OldCount = Data->RemovedLocations.Num();
	TArray<FVector> Kept;
	TArray<FVector> Regrowing;
	TArray<int32> KeptBefore;
	Kept.Reserve(OldCount);
	KeptBefore.Reserve(OldCount + 1);
	for (const FVector& Location : Data->RemovedLocations)
	{
		KeptBefore.Add(Kept.Num());
		(WantedKeys.Contains(LocationKey(Location)) ? Regrowing : Kept).Add(Location);
	}
	KeptBefore.Add(Kept.Num());
	if (Regrowing.IsEmpty())
	{
		return Result;
	}

	int32 LookupMisses = 0;
	for (const FVector& Location : Regrowing)
	{
		if (Data->RemovedLocationLookup.Remove(LocationKey(Location)) == 0)
		{
			++LookupMisses;
		}
	}
	if (LookupMisses > 0)
	{
		// Diagnostic: tells us if the game's lookup table uses a different hash than we assume.
		UE_LOG(LogFloraRegrowth, Warning, TEXT("%d regrown locations were not found in the removal lookup table"), LookupMisses);
	}

	Data->RemovedLocations = MoveTemp(Kept);
	// The removal list reaches players who joined in "buckets": ranges of the list, in order. Keep every bucket, shrunk
	// to what is left of it, so the host and the players' machines go on numbering them the same way.
	for (FInt32Range& Bucket : Data->RemovalBuckets)
	{
		const int32 Lower = FMath::Clamp(Bucket.HasLowerBound() ? Bucket.GetLowerBoundValue() + (Bucket.GetLowerBound().IsExclusive() ? 1 : 0) : 0, 0, OldCount);
		const int32 Upper = FMath::Clamp(Bucket.HasUpperBound() ? Bucket.GetUpperBoundValue() + (Bucket.GetUpperBound().IsInclusive() ? 1 : 0) : OldCount, Lower, OldCount);
		Bucket = FInt32Range(FInt32RangeBound::Inclusive(KeptBefore[Lower]), FInt32RangeBound::Exclusive(KeptBefore[Upper]));
	}
	Result.Unrecorded = Regrowing.Num();

	// If the area is loaded right now, put the instances back so the player sees them without reloading.
	if (UHierarchicalInstancedStaticMeshComponent* HISM = Subsystem->GetHISM(Cell, Type))
	{
		Result.InLoadedArea = Regrowing.Num();
		TMap<uint32, FTransform>& Cache = CacheFor(Subsystem->GetWorld());

		// Fallback when we never saw the original: same spot, a stable random turn, and the scale of a
		// neighbour of the same type. Only lasts this session: after a reload the game shows the real original.
		FVector FallbackScale = FVector::OneVector;
		FTransform Reference;
		if (HISM->GetInstanceCount() > 0 && HISM->GetInstanceTransform(0, Reference, /*bWorldSpace*/ true))
		{
			FallbackScale = Reference.GetScale3D();
		}

		TArray<FTransform> Transforms;
		Transforms.Reserve(Regrowing.Num());
		for (const FVector& Location : Regrowing)
		{
			const uint32 Key = LocationKey(Location);
			FTransform Transform;
			if (Cache.RemoveAndCopyValue(Key, Transform))
			{
				++Result.RestoredNow;
			}
			else
			{
				const FRandomStream Random(static_cast<int32>(Key));
				Transform = FTransform(FRotator(0.f, Random.FRandRange(0.f, 360.f), 0.f), Location, FallbackScale);
				++Result.Approximate;
			}
			Transforms.Add(Transform);
		}
		// One batched call: the component rebuilds its internal tree once instead of once per instance.
		HISM->AddInstances(Transforms, /*bShouldReturnIndices*/ false, /*bWorldSpace*/ true);
	}
	return Result;
}
