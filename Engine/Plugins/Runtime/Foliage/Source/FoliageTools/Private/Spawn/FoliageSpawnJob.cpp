#include <FoliageTools/Spawn/FoliageSpawnJob.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Actors/FoliageActorPlace.h"
#include "../Cells/FoliageCellAccess.h"
#include "../Surface/FoliageGroundLoad.h"
#include "FoliageCellVolumes.h"
#include "FoliageSceneRoom.h"
#include "FoliageSpawnJobState.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/Volumes/FoliageVolume.generated.h>
#include <Foliage/Volumes/FoliageVolume.h>
#include <FoliageTools/Placement/FoliagePaintType.h>
#include <FoliageTools/Search/FoliageInstanceSearch.h>
#include <FoliageTools/Stroke/FoliageChangeSink.h>
#include <FoliageTools/Stroke/FoliageStroke.h>
#include <Platform/Clock.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

namespace rocks {

namespace {

// 시계를 보기 전에 땅에 내리는 식물의 수다.
constexpr usize FoliagePlantsPerStep = 16;

// 칸을 고르는 데 쓰는 값만 베낀다.
Result<FoliagePaintSettings> CopyFoliageCellSettings(const FoliagePaintSettings& from) noexcept {
    FoliagePaintSettings out;
    out.gridSize = from.gridSize;
    out.runtimeGrid = from.runtimeGrid;
    auto copied = CopyFoliageLayers(from.worldLayers.View(), out.worldLayers);
    return copied ? Result<FoliagePaintSettings>::Success(Move(out))
                  : Result<FoliagePaintSettings>::Failure(copied.Error());
}

// World에 심긴 식생의 수다.
Result<usize> CountFoliagePlants(World& world) noexcept {
    using Out = Result<usize>;
    Array<ObjectHandle> cells(FoliageAllocator());
    if (auto collected = CollectFoliageCells(world, cells); !collected) {
        return Out::Failure(collected.Error());
    }

    usize count = 0;
    for (const ObjectHandle cell : cells) {
        (void)world.With<FoliageCellComponent>(
            cell, [&count](const FoliageCellComponent& component) noexcept {
                for (const FoliageEditBlock& block : component.Blocks()) {
                    count += block.instances.Size();
                }
            });
    }

    return Out::Success(count);
}

Result<FoliageStrokeOutcome>
ReplaceFoliagePlants(World& world, FoliageChangeSink& sink, FoliageInstanceSearch& search,
                     const FoliagePaintSettings& settings, Span<const FoliageSpawnedVolume> volumes,
                     const FoliageSpawnDifference& difference) noexcept {
    using Out = Result<FoliageStrokeOutcome>;
    auto copied = CopyFoliageCellSettings(settings);
    if (!copied) {
        return Out::Failure(copied.Error());
    }

    auto stroke = FoliageStroke::Begin(world, sink, search, Move(copied.Value()), 0);
    if (!stroke) {
        return Out::Failure(stroke.Error());
    }

    // 실패하면 획을 없앨 때 되돌아간다.
    auto replaced = stroke.Value().Replace(volumes, difference);
    if (!replaced) {
        return replaced;
    }

    auto finished = stroke.Value().Finish();
    return finished ? Move(replaced) : Out::Failure(finished.Error());
}

} // namespace

Result<void> FoliageSpawnJob::State::AddVolume(ObjectHandle volume) noexcept {
    for (const Area& known : areas) {
        if (known.volume.actor == volume) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    auto read = FoliageSpawnVolume::Read(world, volume);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    SoftObjectRef<FoliageSpawner> spawner(FoliageAllocator());
    if (auto copied = world.With<FoliageVolume>(volume,
                                                [&spawner](const FoliageVolume& value) noexcept {
                                                    return spawner.TryAssign(value.spawner);
                                                });
        !copied) {
        return copied;
    }

    if (spawner.IsNull() || !read.Value().box.HasInside()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    usize forest = 0;
    while (forest < forests.Size() && !(forests[forest]->spawner == spawner)) {
        ++forest;
    }

    if (forest == forests.Size()) {
        auto made = UniquePtr<FoliageSpawnForest>::TryMake(FoliageAllocator());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        made.Value()->spawner = Move(spawner);
        if (auto pushed = forests.TryPushBack(Move(made.Value())); !pushed) {
            return pushed;
        }
    }

    Area added;
    added.volume = Move(read.Value());
    added.forest = forest;
    return areas.TryPushBack(Move(added));
}

Result<void> FoliageSpawnJob::State::SortAreas() noexcept {
    // 겹친 곳의 나무를 어느 볼륨이 갖는지가 고른 차례에 따라 달라지지 않는다.
    algo::Sort(areas.View(), [](const Area& left, const Area& right) noexcept {
        return GuidLess(left.volume.entity, right.volume.entity);
    });
    for (const Area& sorted : areas) {
        FoliageSpawnedVolume wanted;
        wanted.volume = sorted.volume.actor;
        if (auto pushed = planted.TryPushBack(Move(wanted)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool FoliageSpawnJob::State::HasLostVolume() const noexcept {
    for (const Area& known : areas) {
        if (!IsFoliageVolume(world, known.volume.actor) ||
            world.IsPendingDestroy(known.volume.actor)) {
            return true;
        }
    }

    return false;
}

void FoliageSpawnJob::State::Stop(ErrorCode reason) noexcept {
    stage = FoliageSpawnStage::Stopped;
    error = reason;
    cancel.Cancel();
}

Result<bool> FoliageSpawnJob::State::Step() noexcept {
    switch (stage) {
    case FoliageSpawnStage::Preparing:
        return Prepare();
    case FoliageSpawnStage::Simulating:
        return Simulate();
    case FoliageSpawnStage::WaitingForGround:
        return WaitForGround();
    case FoliageSpawnStage::Placing:
        return PlaceSome();
    case FoliageSpawnStage::Ready:
    case FoliageSpawnStage::Stopped:
        break;
    }

    return Result<bool>::Success(false);
}

void FoliageSpawnJob::State::RestartGround() noexcept {
    stage = FoliageSpawnStage::WaitingForGround;
    isReadingCells = false;
}

Result<bool> FoliageSpawnJob::State::WaitForGround() noexcept {
    using Out = Result<bool>;
    if (isReadingCells) {
        if (cellsRead < cells.Size()) {
            auto read = ReadStanding(cells[cellsRead]);
            ++cellsRead;
            return read ? Out::Success(true) : Out::Failure(read.Error());
        }

        isReadingCells = false;
        stage = FoliageSpawnStage::Placing;
        return Out::Success(true);
    }

    auto loaded = IsFoliageGroundLoaded(world);
    if (!loaded || !loaded.Value()) {
        return loaded;
    }

    placer.Reset();
    ownRows.Clear();
    twins = FoliageSpawnTwins();
    area = 0;
    spot = 0;
    spotsDone = 0;
    twinsSkipped = 0;
    for (FoliageSpawnedVolume& volume : planted) {
        volume.plants.Clear();
    }

    cells.Clear();
    cellsRead = 0;
    if (auto collected = CollectFoliageCells(world, cells); !collected) {
        return Out::Failure(collected.Error());
    }

    isReadingCells = true;
    return Out::Success(true);
}

Result<void> FoliageSpawnJob::State::ReadStanding(ObjectHandle cell) noexcept {
    if (auto resolved = ResolveFoliageCellVolumes(world, cell, scratchVolumes); !resolved) {
        return resolved;
    }

    for (usize row = 0; row < scratchVolumes.Size(); ++row) {
        for (const Area& target : areas) {
            if (scratchVolumes[row] != target.volume.actor) {
                continue;
            }

            if (auto added = ownRows.Add(FoliageRowKey{cell, static_cast<uint32>(row)}); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    return twins.AddStanding(world, cell, ownRows);
}

Result<void> FoliageSpawnJob::State::OpenArea() noexcept {
    const FoliageSpawnForest& forest = *forests[areas[area].forest];
    auto made = UniquePtr<FoliageSpawnPlacer>::TryMake(FoliageAllocator(), world, forest.plan,
                                                       forest.paints.View(), ownRows);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    placer = Move(made.Value());
    return Result<void>::Success();
}

Result<bool> FoliageSpawnJob::State::PlaceSome() noexcept {
    using Out = Result<bool>;
    if (area == areas.Size()) {
        placer.Reset();
        stage = FoliageSpawnStage::Ready;
        return Out::Success(true);
    }

    if (!placer) {
        if (auto opened = OpenArea(); !opened) {
            return Out::Failure(opened.Error());
        }
    }

    const Area& target = areas[area];
    const FoliageSpawnPlan& plan = forests[target.forest]->plan;
    for (usize step = 0; step < FoliagePlantsPerStep && spot < target.spots.Size(); ++step) {
        FoliageSpawnedPlant plant;
        auto verdict = placer->Place(target.volume, target.spots[spot], plant);
        if (!verdict) {
            return Out::Failure(verdict.Error());
        }

        if (verdict.Value() == FoliageSpawnVerdict::Waiting) {
            RestartGround();
            return Out::Success(false);
        }

        if (verdict.Value() == FoliageSpawnVerdict::Placed) {
            auto claimed = twins.Claim(static_cast<uint32>(area), plan.types[plant.type].asset,
                                       plant.position);
            if (!claimed) {
                return Out::Failure(claimed.Error());
            }

            if (!claimed.Value()) {
                ++twinsSkipped;
            } else if (auto pushed = planted[area].plants.TryPushBack(plant); !pushed) {
                return Out::Failure(pushed.Error());
            }
        }

        ++spot;
        ++spotsDone;
    }

    if (spot == target.spots.Size()) {
        ++area;
        spot = 0;
        placer.Reset();
    }

    return Out::Success(true);
}

FoliageSpawnJob::FoliageSpawnJob(UniquePtr<State>&& state) noexcept : state_(Move(state)) {
}

FoliageSpawnJob::FoliageSpawnJob(FoliageSpawnJob&& other) noexcept = default;
FoliageSpawnJob& FoliageSpawnJob::operator=(FoliageSpawnJob&& other) noexcept = default;
FoliageSpawnJob::~FoliageSpawnJob() noexcept = default;

Result<FoliageSpawnJob> FoliageSpawnJob::Begin(World& world, FoliageSpawnSource& source,
                                               Span<const ObjectHandle> volumes,
                                               const FoliagePaintSettings& settings,
                                               WorkerScheduler* scheduler) noexcept {
    using Out = Result<FoliageSpawnJob>;
    if (volumes.IsEmpty() || settings.gridSize < FoliageSettings::MinGridSize ||
        settings.gridSize > FoliageSettings::MaxGridSize) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    auto made = UniquePtr<State>::TryMake(FoliageAllocator(), world, source, scheduler);
    if (!made) {
        return Out::Failure(made.Error());
    }

    State& state = *made.Value();
    auto copied = CopyFoliageCellSettings(settings);
    if (!copied) {
        return Out::Failure(copied.Error());
    }

    state.settings = Move(copied.Value());
    auto cancel = CancelSource::Create(FoliageAllocator());
    if (!cancel) {
        return Out::Failure(cancel.Error());
    }

    state.cancel = Move(cancel.Value());
    for (const ObjectHandle volume : volumes) {
        if (auto added = state.AddVolume(volume); !added) {
            return Out::Failure(added.Error());
        }
    }

    if (auto sorted = state.SortAreas(); !sorted) {
        return Out::Failure(sorted.Error());
    }

    return Out::Success(FoliageSpawnJob(Move(made.Value())));
}

Result<FoliageSpawnStage> FoliageSpawnJob::Tick(uint64 budget) noexcept {
    using Out = Result<FoliageSpawnStage>;
    State& state = *state_;
    if (state.stage != FoliageSpawnStage::Stopped && state.HasLostVolume()) {
        state.Stop(ErrorCode::Cancelled);
    }

    const uint64 begin = platform::MonotonicNanoseconds();
    bool canGoOn = true;
    while (canGoOn && state.stage != FoliageSpawnStage::Ready &&
           state.stage != FoliageSpawnStage::Stopped) {
        auto stepped = state.Step();
        if (!stepped) {
            state.Stop(stepped.Error());
            break;
        }

        canGoOn = stepped.Value() && platform::MonotonicNanoseconds() - begin < budget;
    }

    return state.stage == FoliageSpawnStage::Stopped ? Out::Failure(state.error)
                                                     : Out::Success(state.stage);
}

void FoliageSpawnJob::RestartPlacing() noexcept {
    if (state_->stage == FoliageSpawnStage::WaitingForGround ||
        state_->stage == FoliageSpawnStage::Placing || state_->stage == FoliageSpawnStage::Ready) {
        state_->RestartGround();
    }
}

void FoliageSpawnJob::Cancel() noexcept {
    if (state_->stage != FoliageSpawnStage::Stopped) {
        state_->Stop(ErrorCode::Cancelled);
    }
}

FoliageSpawnProgress FoliageSpawnJob::Progress() const noexcept {
    const State& state = *state_;
    FoliageSpawnProgress out;
    out.stage = state.stage;
    if (state.stage == FoliageSpawnStage::Simulating) {
        for (const UniquePtr<FoliageSpawnForest>& forest : state.forests) {
            out.total += forest->variants.Size();
            out.done += forest->simulated;
        }

        for (const State::Area& area : state.areas) {
            ++out.total;
            out.done += area.isJoined ? 1 : 0;
        }
    } else if (state.stage == FoliageSpawnStage::Placing ||
               state.stage == FoliageSpawnStage::Ready) {
        out.done = state.spotsDone;
        out.twins = state.twinsSkipped;
        for (usize index = 0; index < state.areas.Size(); ++index) {
            out.total += state.areas[index].spots.Size();
            out.planted += state.planted[index].plants.Size();
        }
    }

    return out;
}

const AssetId& FoliageSpawnJob::Problem() const noexcept {
    return state_->problem;
}

Result<FoliageSpawnDifference> FoliageSpawnJob::Compare(FoliageChangeSink& sink,
                                                        usize maxPlants) noexcept {
    using Out = Result<FoliageSpawnDifference>;
    State& state = *state_;
    if (state.stage != FoliageSpawnStage::Ready) {
        return Out::Failure(ErrorCode::NotReady);
    }

    auto difference =
        FoliageSpawnDifference::Make(state.world, sink, state.planted.View(), state.settings);
    if (!difference) {
        return difference;
    }

    auto standing = CountFoliagePlants(state.world);
    if (!standing) {
        return Out::Failure(standing.Error());
    }

    const auto* scene = state.world.GetSubsystem<RenderSceneSubsystem>();
    const usize limit = scene != nullptr
                            ? math::Min(static_cast<usize>(scene->MaxSceneInstances()), maxPlants)
                            : maxPlants;
    if (!HasFoliageSceneRoom(standing.Value(), difference.Value().removed.Size(),
                             difference.Value().added.Size(), limit)) {
        return Out::Failure(ErrorCode::CapacityExceeded);
    }

    return difference;
}

Result<FoliageStrokeOutcome>
FoliageSpawnJob::Apply(FoliageChangeSink& sink, FoliageInstanceSearch& search,
                       const FoliageSpawnDifference& difference) noexcept {
    State& state = *state_;
    if (state.stage != FoliageSpawnStage::Ready) {
        return Result<FoliageStrokeOutcome>::Failure(ErrorCode::NotReady);
    }

    return ReplaceFoliagePlants(state.world, sink, search, state.settings, state.planted.View(),
                                difference);
}

Result<FoliageStrokeOutcome> ClearFoliageVolumes(World& world, FoliageChangeSink& sink,
                                                 FoliageInstanceSearch& search,
                                                 Span<const ObjectHandle> volumes) noexcept {
    using Out = Result<FoliageStrokeOutcome>;
    Array<FoliageSpawnedVolume> empty(FoliageAllocator());
    for (const ObjectHandle volume : volumes) {
        FoliageSpawnedVolume wanted;
        wanted.volume = volume;
        if (auto pushed = empty.TryPushBack(Move(wanted)); !pushed) {
            return Out::Failure(pushed.Error());
        }
    }

    const FoliagePaintSettings settings;
    auto difference = FoliageSpawnDifference::Make(world, sink, empty.View(), settings);
    if (!difference) {
        return Out::Failure(difference.Error());
    }

    auto cleared =
        ReplaceFoliagePlants(world, sink, search, settings, empty.View(), difference.Value());
    if (cleared) {
        cleared.Value().refusedByLevel += difference.Value().refusedByLevel;
    }

    return cleared;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
