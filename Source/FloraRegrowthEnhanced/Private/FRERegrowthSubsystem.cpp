#include "FRERegrowthSubsystem.h"
#include "FRECore.h"
#include "FloraRegrowthEnhancedModule.h"
#include "FGFoliageRemovalSubsystem.h"
#include "FGBuildableSubsystem.h"
#include "FGLightweightBuildableSubsystem.h"
#include "Buildables/FGBuildable.h"
#include "FGGameState.h"
#include "FGTimeSubsystem.h"
#include "Configuration/ConfigManager.h"
#include "Configuration/ModConfiguration.h"
#include "Configuration/Properties/ConfigPropertySection.h"
#include "Configuration/Properties/ConfigPropertyBool.h"
#include "Configuration/Properties/ConfigPropertyFloat.h"
#include "Configuration/Properties/ConfigPropertyInteger.h"
#include "Engine/GameInstance.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "TimerManager.h"

namespace
{
	const TCHAR* ModReference = TEXT("FloraRegrowthEnhanced");

	/** Limits for the "seconds between checks" setting. */
	constexpr int32 MinPassIntervalSeconds = 15;
	constexpr int32 MaxPassIntervalSeconds = 300;
	/** Delay before the first pass after loading, so the world can settle. */
	constexpr float FirstPassDelaySeconds = 20.f;
	/** Only foliage within this distance of a player is considered each pass. Farther areas regrow when you visit them. */
	constexpr double RegrowthRadiusCm = 30000.0; // 300 m
	/** Extra distance for buildings, so long ones (belts, rails) whose origin is outside the radius still count. */
	constexpr double BuildingMarginCm = 20000.0; // 200 m
	/** Limits for the "regrowths per check" setting, so a huge backlog never causes a hitch. */
	constexpr int32 MinRegrowthsPerPass = 1;
	constexpr int32 MaxAllowedRegrowthsPerPass = 5000;
	/** Never regrow right on top of a player. */
	constexpr float PlayerClearanceCm = 1500.f;
	/** Size of the spatial grid cells used for the building distance check. */
	constexpr float GridCellCm = 10000.f;
	/** Fallback footprint for a building whose size we can't determine (one 8 m foundation). */
	const FBox FallbackLocalBox(FVector(-400.f, -400.f, -100.f), FVector(400.f, 400.f, 400.f));

	/** 2D grid of building footprints, for "is this point within X meters of any building?" checks. */
	class FBuildingGrid
	{
	public:
		explicit FBuildingGrid(float InBufferCm) : BufferCm(FMath::Max(InBufferCm, 0.f)) {}

		void Add(const FBox& Box)
		{
			if (!Box.IsValid)
			{
				return;
			}
			const FBox2D Footprint(FVector2D(Box.Min.X, Box.Min.Y), FVector2D(Box.Max.X, Box.Max.Y));
			const int32 MinX = FMath::FloorToInt((Footprint.Min.X - BufferCm) / GridCellCm);
			const int32 MinY = FMath::FloorToInt((Footprint.Min.Y - BufferCm) / GridCellCm);
			const int32 MaxX = FMath::FloorToInt((Footprint.Max.X + BufferCm) / GridCellCm);
			const int32 MaxY = FMath::FloorToInt((Footprint.Max.Y + BufferCm) / GridCellCm);
			if (static_cast<int64>(MaxX - MinX + 1) * (MaxY - MinY + 1) > 40000)
			{
				++SkippedHuge;
				return;
			}
			const int32 Index = Footprints.Add(Footprint);
			for (int32 X = MinX; X <= MaxX; ++X)
			{
				for (int32 Y = MinY; Y <= MaxY; ++Y)
				{
					Cells.FindOrAdd(FIntPoint(X, Y)).Add(Index);
				}
			}
		}

		/** Horizontal distance only: anything above or below a building counts as "near" it. */
		bool IsNearBuilding(const FVector& Point) const
		{
			const FIntPoint Cell(FMath::FloorToInt(Point.X / GridCellCm), FMath::FloorToInt(Point.Y / GridCellCm));
			const TArray<int32>* Candidates = Cells.Find(Cell);
			if (!Candidates)
			{
				return false;
			}
			const double BufferSq = static_cast<double>(BufferCm) * BufferCm;
			for (const int32 Index : *Candidates)
			{
				const FBox2D& B = Footprints[Index];
				const double DX = FMath::Max3(B.Min.X - Point.X, 0.0, Point.X - B.Max.X);
				const double DY = FMath::Max3(B.Min.Y - Point.Y, 0.0, Point.Y - B.Max.Y);
				if (DX * DX + DY * DY <= BufferSq)
				{
					return true;
				}
			}
			return false;
		}

		int32 Num() const { return Footprints.Num(); }
		int32 SkippedHuge = 0;

	private:
		float BufferCm;
		TArray<FBox2D> Footprints;
		TMap<FIntPoint, TArray<int32>> Cells;
	};

	bool IsWithin2D(const FVector& Point, const TArray<FVector>& Centers, double RadiusSq)
	{
		for (const FVector& Center : Centers)
		{
			if (FVector::DistSquared2D(Point, Center) <= RadiusSq)
			{
				return true;
			}
		}
		return false;
	}

	/** Adds every building whose origin is within RadiusCm (horizontally) of one of the players. */
	void AddBuildings(UWorld* World, FBuildingGrid& Grid, const TArray<FVector>& Players, double RadiusCm)
	{
		const double RadiusSq = RadiusCm * RadiusCm;

		// Regular buildings (machines, conveyors, pipes, rails...)
		if (AFGBuildableSubsystem* Buildables = AFGBuildableSubsystem::Get(World))
		{
			for (AFGBuildable* Buildable : Buildables->GetAllBuildablesRef())
			{
				if (!IsValid(Buildable) || !IsWithin2D(Buildable->GetActorLocation(), Players, RadiusSq))
				{
					continue;
				}
				FBox Box = Buildable->GetComponentsBoundingBox(/*bNonColliding*/ false);
				const FBox Clearance = Buildable->GetCombinedClearanceBox();
				if (Clearance.IsValid)
				{
					Box += Clearance.TransformBy(Buildable->GetActorTransform());
				}
				if (!Box.IsValid)
				{
					Box = FallbackLocalBox.TransformBy(Buildable->GetActorTransform());
				}
				Grid.Add(Box);
			}
		}

		// Lightweight buildings (foundations, walls, beams, ramps...) have no actor, only a transform.
		if (AFGLightweightBuildableSubsystem* Lightweights = AFGLightweightBuildableSubsystem::Get(World))
		{
			for (const auto& ClassAndInstances : Lightweights->GetAllLightweightBuildableInstances())
			{
				const UClass* Class = ClassAndInstances.Key.Get();
				const AFGBuildable* CDO = Class ? Class->GetDefaultObject<AFGBuildable>() : nullptr;
				FBox ClassBox = CDO ? CDO->GetCombinedClearanceBox() : FBox(ForceInit);
				if (!ClassBox.IsValid)
				{
					ClassBox = FallbackLocalBox;
				}
				for (const FRuntimeBuildableInstanceData& Instance : ClassAndInstances.Value)
				{
					if (!Instance.BuiltWithRecipe)
					{
						continue; // empty slot left behind by a dismantled building
					}
					if (!IsWithin2D(Instance.Transform.GetLocation(), Players, RadiusSq))
					{
						continue;
					}
					const FBox& LocalBox = Instance.BoundingBox.IsValid ? Instance.BoundingBox : ClassBox;
					Grid.Add(LocalBox.TransformBy(Instance.Transform));
				}
			}
		}
	}

	/** A regrowth candidate, ranked by how close it is to the nearest player. */
	struct FCandidate
	{
		double DistSq2D;
		FIntVector Cell;
		const UFoliageType* Type;
		FVector Location;
	};
}

AFRERegrowthSubsystem::AFRERegrowthSubsystem()
{
	// Replicated so the players who joined hear what grew back, wherever they are on the map.
	ReplicationPolicy = ESubsystemReplicationPolicy::SpawnOnServer_Replicate;
	bAlwaysRelevant = true;
}

void AFRERegrowthSubsystem::Multicast_Regrown_Implementation(const TArray<FFRERegrownBatch>& Batches)
{
	if (HasAuthority())
	{
		return;  // the host already did it
	}
	AFGFoliageRemovalSubsystem* FoliageRemoval = AFGFoliageRemovalSubsystem::Get(GetWorld());
	if (!FoliageRemoval)
	{
		return;
	}
	int32 Regrown = 0;
	int32 Shown = 0;
	for (const FFRERegrownBatch& Batch : Batches)
	{
		const FFRECore::FRegrowResult Result = FFRECore::Regrow(FoliageRemoval, Batch.Cell, Batch.Type, Batch.Locations);
		Regrown += Result.Unrecorded;
		Shown += Result.InLoadedArea;
	}
	UE_LOG(LogFloraRegrowth, Log, TEXT("The host regrew plants: %d of them known here, %d in loaded areas"), Regrown, Shown);
}

void AFRERegrowthSubsystem::BeginPlay()
{
	Super::BeginPlay();
	if (HasAuthority())
	{
		ScheduleNextPass(FirstPassDelaySeconds);
	}
}

void AFRERegrowthSubsystem::ScheduleNextPass(float DelaySeconds)
{
	GetWorldTimerManager().SetTimer(mPassTimer, this, &AFRERegrowthSubsystem::OnPassTimer,
		FMath::Max(DelaySeconds, 1.f), /*bLoop*/ false);
}

void AFRERegrowthSubsystem::OnPassTimer()
{
	RunRegrowthPass();
	// Re-read the interval every time, so changing the slider takes effect without reloading.
	ScheduleNextPass(static_cast<float>(ReadSettings().CheckIntervalSeconds));
}

void AFRERegrowthSubsystem::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	GetWorldTimerManager().ClearTimer(mPassTimer);
	Super::EndPlay(EndPlayReason);
}

AFRERegrowthSubsystem::FSettings AFRERegrowthSubsystem::ReadSettings() const
{
	FSettings Settings;
	const UGameInstance* GameInstance = GetGameInstance();
	UConfigManager* ConfigManager = GameInstance ? GameInstance->GetSubsystem<UConfigManager>() : nullptr;
	if (!ConfigManager)
	{
		return Settings;
	}
	FConfigId ConfigId;
	ConfigId.ModReference = ModReference;
	const UConfigPropertySection* Root = ConfigManager->GetConfigurationRootSection(ConfigId);
	if (!Root)
	{
		return Settings;
	}
	if (const UConfigPropertyBool* Enabled = Cast<UConfigPropertyBool>(Root->SectionProperties.FindRef(TEXT("Enabled"))))
	{
		Settings.bEnabled = Enabled->Value;
	}
	if (const UConfigPropertyFloat* Buffer = Cast<UConfigPropertyFloat>(Root->SectionProperties.FindRef(TEXT("BufferDistanceMeters"))))
	{
		Settings.BufferMeters = FMath::Max(Buffer->Value, 0.f);
	}
	if (const UConfigPropertyFloat* Hours = Cast<UConfigPropertyFloat>(Root->SectionProperties.FindRef(TEXT("RegrowthTimeHours"))))
	{
		Settings.RegrowthHours = FMath::Max(Hours->Value, 0.f);
	}
	if (const UConfigPropertyInteger* PerCheck = Cast<UConfigPropertyInteger>(Root->SectionProperties.FindRef(TEXT("RegrowthsPerCheck"))))
	{
		Settings.MaxRegrowthsPerPass = FMath::Clamp(PerCheck->Value, MinRegrowthsPerPass, MaxAllowedRegrowthsPerPass);
	}
	if (const UConfigPropertyInteger* Interval = Cast<UConfigPropertyInteger>(Root->SectionProperties.FindRef(TEXT("CheckIntervalSeconds"))))
	{
		Settings.CheckIntervalSeconds = FMath::Clamp(Interval->Value, MinPassIntervalSeconds, MaxPassIntervalSeconds);
	}
	return Settings;
}

float AFRERegrowthSubsystem::GetSecondsPerGameHour() const
{
	// One in-game day = day length + night length (in real minutes). Default game: 50 + 10 = 60 minutes.
	float DayMinutes = 60.f;
	if (const AFGTimeOfDaySubsystem* Time = AFGTimeOfDaySubsystem::Get(GetWorld()))
	{
		const float Total = Time->GetDayLength() + Time->GetNightLength();
		if (Total > 0.f)
		{
			DayMinutes = Total;
		}
	}
	return DayMinutes * 60.f / 24.f;
}

void AFRERegrowthSubsystem::RunRegrowthPass()
{
	UWorld* World = GetWorld();
	if (!World || !HasAuthority())
	{
		return;
	}
	const FSettings Settings = ReadSettings();
	if (!Settings.bEnabled)
	{
		return;
	}
	AFGFoliageRemovalSubsystem* FoliageRemoval = AFGFoliageRemovalSubsystem::Get(World);
	const AFGGameState* GameState = World->GetGameState<AFGGameState>();
	if (!FoliageRemoval || !GameState)
	{
		return;
	}

	const double StartTime = FPlatformTime::Seconds();
	const int32 Now = GameState->GetTotalPlayDuration();
	if (mTrackingStartedAt < 0)
	{
		mTrackingStartedAt = Now; // first time this save runs with the mod
	}
	const int32 RequiredSeconds = FMath::RoundToInt(Settings.RegrowthHours * GetSecondsPerGameHour());

	TArray<FVector> PlayerLocations;
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		if (const APlayerController* PC = It->Get())
		{
			if (const APawn* Pawn = PC->GetPawn())
			{
				PlayerLocations.Add(Pawn->GetActorLocation());
			}
		}
	}

	if (PlayerLocations.IsEmpty())
	{
		return; // regrowth is ranked by distance to players; nothing to do without any
	}

	// Only buildings near the players matter for this pass.
	FBuildingGrid Grid(Settings.BufferMeters * 100.f);
	AddBuildings(World, Grid, PlayerLocations, RegrowthRadiusCm + BuildingMarginCm);

	// Only foliage cells near the players are read. The game stores removals per square grid cell.
	const uint32 GridSize = FoliageRemoval->GetFoliageGridSize();
	const int32 CellReach = GridSize > 0 ? FMath::CeilToInt(RegrowthRadiusCm / GridSize) : 0;
	TArray<FIntVector> PlayerCells;
	if (GridSize > 0)
	{
		for (const FVector& Player : PlayerLocations)
		{
			PlayerCells.AddUnique(AFGFoliageRemovalSubsystem::GetFoliageCellForLocation(Player, GridSize));
		}
	}
	auto IsNearbyCell = [&](const FIntVector& Cell)
	{
		if (GridSize == 0)
		{
			return true; // unknown grid: fall back to reading everything
		}
		for (const FIntVector& PlayerCell : PlayerCells)
		{
			if (FMath::Abs(Cell.X - PlayerCell.X) <= CellReach && FMath::Abs(Cell.Y - PlayerCell.Y) <= CellReach)
			{
				return true;
			}
		}
		return false;
	};

	// Keep the MaxRegrowthsPerPass candidates closest to a player. Max-heap: the farthest kept candidate is on top.
	const int32 MaxRegrowthsPerPass = Settings.MaxRegrowthsPerPass;
	auto FartherFirst = [](const FCandidate& A, const FCandidate& B) { return A.DistSq2D > B.DistSq2D; };
	TArray<FCandidate> Nearest;
	Nearest.Reserve(MaxRegrowthsPerPass + 1);

	const double PlayerClearanceSq = FMath::Square(static_cast<double>(PlayerClearanceCm));
	const double RegrowthRadiusSq = RegrowthRadiusCm * RegrowthRadiusCm;
	int64 TotalRemoved = 0;
	int32 NewCuts = 0;
	int32 StillWaiting = 0;
	int32 BlockedByBuildings = 0;
	TSet<FIntVector> CellsThisPass;

	FFRECore::ForEachRemovalList(FoliageRemoval, IsNearbyCell,
		[&](const FIntVector& Cell, const UFoliageType* Type, const TArray<FVector>& Locations)
	{
		TotalRemoved += Locations.Num();
		CellsThisPass.Add(Cell);

		// Start timers for fresh cuts: the game appends new removals to the end of each list.
		const FCellTypeKey ListKey{Cell, Type};
		int32* Known = mKnownCounts.Find(ListKey);
		if (!Known)
		{
			// First look at this cell: everything already there is old.
			// A new list in a cell we were already watching means something was just cut there.
			Known = &mKnownCounts.Add(ListKey, mVisitedCells.Contains(Cell) ? 0 : Locations.Num());
		}
		for (int32 Index = FMath::Min(*Known, Locations.Num()); Index < Locations.Num(); ++Index)
		{
			const uint32 Key = FFRECore::LocationKey(Locations[Index]);
			if (!mCutAt.Contains(Key))
			{
				mCutAt.Add(Key, Now);
				++NewCuts;
			}
		}
		*Known = Locations.Num();

		const bool bHasTimers = mCutAt.Num() > 0;
		for (const FVector& Location : Locations)
		{
			int32 CutAt = mTrackingStartedAt;
			if (bHasTimers)
			{
				if (const int32* Timer = mCutAt.Find(FFRECore::LocationKey(Location)))
				{
					CutAt = *Timer;
				}
			}
			if (Now - CutAt < RequiredSeconds)
			{
				++StillWaiting;
				continue;
			}

			double NearestPlayerSq = TNumericLimits<double>::Max();
			for (const FVector& Player : PlayerLocations)
			{
				NearestPlayerSq = FMath::Min(NearestPlayerSq, FVector::DistSquared2D(Player, Location));
			}
			if (NearestPlayerSq < PlayerClearanceSq || NearestPlayerSq > RegrowthRadiusSq)
			{
				continue; // too close to someone right now, or outside the area we handle this pass
			}
			if (Nearest.Num() >= MaxRegrowthsPerPass && NearestPlayerSq >= Nearest.HeapTop().DistSq2D)
			{
				continue; // farther than everything we already picked
			}
			if (Grid.IsNearBuilding(Location))
			{
				++BlockedByBuildings;
				continue;
			}
			Nearest.HeapPush(FCandidate{NearestPlayerSq, Cell, Type, Location}, FartherFirst);
			if (Nearest.Num() > MaxRegrowthsPerPass)
			{
				Nearest.HeapPopDiscard(FartherFirst);
			}
		}
	});
	mVisitedCells.Append(CellsThisPass);

	TMap<FCellTypeKey, TArray<FVector>> ToRegrow;
	for (const FCandidate& Candidate : Nearest)
	{
		ToRegrow.FindOrAdd(FCellTypeKey{Candidate.Cell, Candidate.Type}).Add(Candidate.Location);
	}

	int32 Unrecorded = 0;
	int32 RestoredNow = 0;
	int32 InLoadedArea = 0;
	int32 Approximate = 0;
	TArray<FFRERegrownBatch> Batches;
	for (const auto& Entry : ToRegrow)
	{
		FFRERegrownBatch& Batch = Batches.AddDefaulted_GetRef();
		Batch.Cell = Entry.Key.Cell;
		Batch.Type = Entry.Key.Type;
		Batch.Locations = Entry.Value;
		const FFRECore::FRegrowResult Result = FFRECore::Regrow(FoliageRemoval, Entry.Key.Cell, Entry.Key.Type, Entry.Value);
		Unrecorded += Result.Unrecorded;
		RestoredNow += Result.RestoredNow;
		InLoadedArea += Result.InLoadedArea;
		Approximate += Result.Approximate;
		if (int32* Known = mKnownCounts.Find(Entry.Key))
		{
			*Known = FMath::Max(*Known - Result.Unrecorded, 0);
		}
		for (const FVector& Location : Entry.Value)
		{
			mCutAt.Remove(FFRECore::LocationKey(Location));
		}
	}
	if (!Batches.IsEmpty() && World->GetNetMode() != NM_Standalone)
	{
		// In pieces, so no single message gets too big (one location is 24 bytes).
		constexpr int32 MaxLocationsPerMessage = 1000;
		TArray<FFRERegrownBatch> Message;
		int32 InMessage = 0;
		for (FFRERegrownBatch& Batch : Batches)
		{
			if (InMessage > 0 && InMessage + Batch.Locations.Num() > MaxLocationsPerMessage)
			{
				Multicast_Regrown(Message);
				Message.Reset();
				InMessage = 0;
			}
			InMessage += Batch.Locations.Num();
			Message.Add(MoveTemp(Batch));
		}
		Multicast_Regrown(Message);
	}

	const double FarthestMeters = Nearest.Num() > 0 ? FMath::Sqrt(Nearest.HeapTop().DistSq2D) / 100.0 : 0.0;
	if (Unrecorded > 0 || NewCuts > 0 || Grid.SkippedHuge > 0)
	{
		UE_LOG(LogFloraRegrowth, Log,
			TEXT("Regrowth pass (%.1f ms, limit %d): %d regrown within %.0f m of a player (%d in loaded areas: %d exact, %d approximate), ")
			TEXT("%d new cuts, %d still waiting, %d blocked by buildings, %lld removed nearby in %d cells (grid %u cm), %d timers, %d cached transforms, %d nearby building footprints (%d oversized skipped)"),
			(FPlatformTime::Seconds() - StartTime) * 1000.0, MaxRegrowthsPerPass, Unrecorded, FarthestMeters, InLoadedArea, RestoredNow, Approximate,
			NewCuts, StillWaiting, BlockedByBuildings, TotalRemoved, CellsThisPass.Num(), GridSize, mCutAt.Num(),
			FFRECore::NumCachedTransforms(), Grid.Num(), Grid.SkippedHuge);
	}
}
