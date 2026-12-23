#include "CookedCellSource.h"
#include "StreamingCellTable.h"
#include "WorldStreamingConfig.h"

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/NamePool.h>
#include <LevelAssets/LevelLoader.h>
#include <Object/NameField.h>
#include <Platform/Clock.h>
#include <World/Streaming/WorldLayerEntry.h>
#include <World/Streaming/WorldStreamingSettings.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <WorldStreaming/StreamingSourceChange.h>
#include <WorldStreaming/WorldLayerStates.h>
#include <WorldStreaming/WorldStreamingSubsystem.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::WorldStreamingSubsystem)

namespace rocks {

namespace {

constexpr LogCategory LogWorldStreaming{"WorldStreaming"};

uint64 PlatformClock(void*) noexcept {
    return platform::MonotonicNanoseconds();
}

// 이름을 비운 주 격자는 DefaultStreamingGridName으로 부른다. 소스가 그 이름으로 고를 수 있다.
Result<Name> MainGridName(World& world, const StreamingGrid& mainGrid) noexcept {
    NamePool* names = world.Objects().Names();
    if (!mainGrid.name.IsNone() || names == nullptr) {
        return Result<Name>::Success(mainGrid.name);
    }

    return names->TryIntern(DefaultStreamingGridName);
}

} // namespace

WorldStreamingSubsystem::WorldStreamingSubsystem(Allocator& allocator) noexcept
    : allocator_(&allocator), index_(allocator), layerTargets_(allocator), selection_(allocator),
      nextSelection_(allocator), usedSources_(allocator), sources_(allocator) {
}

WorldStreamingSubsystem::~WorldStreamingSubsystem() = default;

WorldSubsystemType WorldStreamingSubsystem::Type() noexcept {
    static const SubsystemKey dependencies[] = {SubsystemKeyOf<LevelLoader>()};
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<WorldStreamingSubsystem>();
    type.name = "WorldStreaming";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<WorldStreamingSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };

    type.dependencies = Span<const SubsystemKey>(dependencies);
    type.shouldCreate = &WorldSubsystemGameOnly;
    return type;
}

Result<void> WorldStreamingSubsystem::Initialize(World& world) noexcept {
    if (world.Settings() != nullptr) {
        // 호스트 없이 만든 설정 문맥에서도 한도를 읽을 수 있게 한다.
        if (auto registered = RegisterWorldStreamingConfig(*world.Settings()); !registered) {
            return registered;
        }
    }

    auto table = UniquePtr<detail::StreamingCellTable>::TryMake(*allocator_, *allocator_, stats_);
    if (!table) {
        return Result<void>::Failure(table.Error());
    }

    LevelLoader* loader = world.GetSubsystem<LevelLoader>();
    if (auto attached = loader->SetStreamingDriver(this); !attached) {
        return attached;
    }

    loader_ = loader;
    if (auto added = world.AddLevelListener(&OnLevelChanged, this); !added) {
        (void)loader_->SetStreamingDriver(nullptr);
        loader_ = nullptr;
        return added;
    }

    if (auto added = world.AddRegenerationPrepareListener(&OnRegenerationPrepare, this); !added) {
        (void)world.RemoveLevelListener(&OnLevelChanged, this);
        (void)loader_->SetStreamingDriver(nullptr);
        loader_ = nullptr;
        return added;
    }

    table_ = Move(table.Value());
    listening_ = true;
    return Result<void>::Success();
}

void WorldStreamingSubsystem::Deinitialize(World& world) noexcept {
    if (listening_) {
        (void)world.RemoveRegenerationPrepareListener(&OnRegenerationPrepare, this);
        (void)world.RemoveLevelListener(&OnLevelChanged, this);
        listening_ = false;
    }

    if (loader_ != nullptr) {
        (void)loader_->SetStreamingDriver(nullptr);
        loader_ = nullptr;
    }

    if (table_) {
        table_->Abandon();
    }

    Clear();
    nextSource_.Reset();
    state_ = WorldStreamingState::Idle;
    stopping_ = false;
}

Result<void>
WorldStreamingSubsystem::UseCellSource(UniquePtr<StreamingCellSource> source) noexcept {
    if (!source) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    nextSource_ = Move(source);
    return Result<void>::Success();
}

void WorldStreamingSubsystem::SetClock(uint64 (*clock)(void* context) noexcept,
                                       void* context) noexcept {
    clock_ = clock;
    clockContext_ = context;
}

void WorldStreamingSubsystem::OnLevelChanged(void* owner, World& world, ObjectHandle level,
                                             LevelChange change) noexcept {
    WorldStreamingSubsystem& self = *static_cast<WorldStreamingSubsystem*>(owner);
    if (level != world.MainLevel()) {
        self.table_->OnLevelChanged(world, level, change);
        return;
    }

    if (change == LevelChange::Adopted) {
        self.state_ = WorldStreamingState::Starting;
        return;
    }

    if (change != LevelChange::Removing) {
        return;
    }

    // 시작하기 전에 사라졌으면 내릴 셀이 없다. stopping_이 이미 섰으면 앞 맵의 셀이 남아 있다.
    self.stopping_ = self.stopping_ || self.state_ == WorldStreamingState::Running;
    self.state_ = WorldStreamingState::Idle;
}

bool WorldStreamingSubsystem::OnRegenerationPrepare(void* owner, World& world) noexcept {
    (void)world;
    return static_cast<WorldStreamingSubsystem*>(owner)->table_->DropAllPrepared();
}

void WorldStreamingSubsystem::Clear() noexcept {
    source_.Reset();
    index_.Clear();
    layerTargets_.Clear();
    selection_.Clear();
    nextSelection_.Clear();
    usedSources_.Clear();
    sources_.Clear();
    selected_ = false;
    selectionFailed_ = false;
    rejectedSources_ = 0;
}

void WorldStreamingSubsystem::Start(World& world) noexcept {
    const ObjectHandle mainLevel = world.MainLevel();
    const ObjectHandle settings = world.LevelWorldSettings(mainLevel);
    auto enabled = world.With<WorldSettings>(
        settings, [](WorldSettings& value) noexcept { return value.streaming.enabled; });
    // 셀 공급자 없이 연 Tryout World는 셀로 나누지 않은 레벨을 편입한 것이다.
    const bool undivided = world.Kind() == WorldKind::Tryout && !nextSource_;
    if (enabled && (!enabled.Value() || undivided)) {
        nextSource_.Reset();
        state_ = WorldStreamingState::Idle;
        return;
    }

    auto begun = enabled ? Begin(world, settings) : Result<void>::Failure(enabled.Error());
    if (begun) {
        state_ = WorldStreamingState::Running;
        return;
    }

    Log::Error(LogWorldStreaming, "World streaming could not start for {World}: {Error}",
               world.Name(), ErrorCodeName(begun.Error()));
    Clear();
    state_ = WorldStreamingState::Failed;
}

Result<void> WorldStreamingSubsystem::Begin(World& world, ObjectHandle settings) noexcept {
    source_ = Move(nextSource_);
    if (!source_) {
        auto map = world.GetLevelAsset(world.MainLevel());
        if (!map) {
            return Result<void>::Failure(map.Error());
        }

        auto cooked = CookedCellSource::Create(*allocator_, *loader_, map.Value());
        if (!cooked) {
            return Result<void>::Failure(cooked.Error());
        }

        source_ = Move(cooked.Value());
    }

    auto cells = source_->MakeCells(*allocator_);
    if (!cells) {
        return Result<void>::Failure(cells.Error());
    }

    auto read = world.With<WorldSettings>(settings, [&](WorldSettings& value) noexcept {
        auto mainName = MainGridName(world, value.streaming.mainGrid);
        if (!mainName) {
            return Result<void>::Failure(mainName.Error());
        }

        if (auto built = index_.Build(value.streaming, mainName.Value(), Move(cells.Value()));
            !built) {
            return built;
        }

        return ReadLayers(value.streaming.layers.View(), value.streaming.layerOperator);
    });
    if (!read) {
        return read;
    }

    return table_->Start(*source_, index_.Cells());
}

Result<void> WorldStreamingSubsystem::ReadLayers(Span<const WorldLayerEntry> layers,
                                                 WorldLayerOperator layerOperator) noexcept {
    Array<WorldLayerState> states(*allocator_);
    for (const WorldLayerEntry& layer : layers) {
        if (auto added = states.TryPushBack(layer.initialState); !added) {
            return added;
        }
    }

    Array<WorldLayerState> effective(*allocator_);
    if (auto resolved = ResolveWorldLayerStates(layers, states.View(), effective); !resolved) {
        return resolved;
    }

    for (const StreamingCellInfo& cell : index_.Cells()) {
        if (auto added = layerTargets_.TryPushBack(
                StreamingCellLayerTarget(cell, effective.View(), layerOperator));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> WorldStreamingSubsystem::CollectSources(World& world) noexcept {
    sources_.Clear();
    if (auto collected = world.CollectStreamingSources(sources_); !collected) {
        return collected;
    }

    uint32 rejected = 0;
    for (usize index = 0; index < sources_.Size();) {
        if (IsUsableStreamingSource(sources_[index])) {
            ++index;
            continue;
        }

        ++rejected;
        ++stats_.rejectedSources;
        // 앞 프레임보다 늘었을 때만 알린다. 늘어난 뒤쪽 소스를 알리므로 하나가 다른 것을 가리지
        // 않는다.
        if (rejected > rejectedSources_) {
            auto name =
                AcquireNameFieldText(world.Objects().Names(), sources_[index].name, *allocator_);
            Log::Warning(LogWorldStreaming,
                         "Streaming source {Name} of object #{Slot} has an invalid location, "
                         "rotation or velocity and is ignored ({Count} ignored this frame)",
                         name && !name.Value().View().IsEmpty() ? name.Value().View()
                                                                : StringView("(unnamed)"),
                         sources_[index].owner.slot, rejected);
        }

        (void)sources_.TryRemoveAt(index);
    }

    rejectedSources_ = rejected;
    return Result<void>::Success();
}

void WorldStreamingSubsystem::SelectCells(World& world) noexcept {
    auto chosen = CollectSources(world);
    if (chosen && selected_ && MatchesStreamingSources(usedSources_.View(), sources_.View())) {
        selectionFailed_ = false;
        ++stats_.reusedSelections;
        return;
    }

    if (chosen) {
        chosen = nextSelection_.Select(index_, sources_.View(), layerTargets_.View());
    }

    if (!chosen) {
        if (!selectionFailed_) {
            Log::Warning(LogWorldStreaming,
                         "Streaming cells could not be selected, the last selection "
                         "stays: {Error}",
                         ErrorCodeName(chosen.Error()));
        }

        selectionFailed_ = true;
        ++stats_.failedSelections;
        return;
    }

    // 앞 판정의 버퍼는 다음 판정이 다시 쓴다.
    StreamingCellSelection lastSelection = Move(selection_);
    selection_ = Move(nextSelection_);
    nextSelection_ = Move(lastSelection);
    Array<StreamingSource> lastSources = Move(usedSources_);
    usedSources_ = Move(sources_);
    sources_ = Move(lastSources);
    selected_ = true;
    selectionFailed_ = false;
    ++stats_.selections;
    table_->UpdatePriorities(selection_);
}

void WorldStreamingSubsystem::SplitFrameTime(World& world) noexcept {
    // 편입할 셀이 이미 있으면 준비가 시간을 다 쓰지 못하게 반만 준다.
    const bool adopts = frameNanoseconds_ != 0 && table_->HasAdoptable(world, selection_);
    source_->SetPrepareBudget(adopts ? math::Max(frameNanoseconds_ / 2, uint64{1})
                                     : frameNanoseconds_);
}

void WorldStreamingSubsystem::BeforeAdvance(World& world, const TickContext& context) noexcept {
    (void)context;
    if (stopping_) {
        stopping_ = false;
        table_->Stop(world);
        Clear();
    }

    if (state_ == WorldStreamingState::Starting) {
        Start(world);
    }

    if (state_ != WorldStreamingState::Running) {
        return;
    }

    const WorldStreamingLimits limits = ReadWorldStreamingLimits(world);
    frameNanoseconds_ = limits.frameNanoseconds;
    if (!world.IsPaused()) {
        SelectCells(world);
        if (selected_) {
            table_->Release(world, selection_);
            table_->Prepare(selection_, limits.maxLoadingCells);
        }
    }

    if (selected_) {
        SplitFrameTime(world);
    }
}

void WorldStreamingSubsystem::AfterAdvance(World& world, const TickContext& context) noexcept {
    (void)context;
    if (state_ != WorldStreamingState::Running || !selected_) {
        return;
    }

    table_->Collect();
    detail::StreamingCellTable::AdoptBudget budget;
    budget.limited = frameNanoseconds_ != 0;
    budget.nanoseconds =
        frameNanoseconds_ - math::Min(frameNanoseconds_, source_->LastPrepareNanoseconds());
    budget.clock = clock_ != nullptr ? clock_ : &PlatformClock;
    budget.clockContext = clockContext_;
    table_->Adopt(world, selection_, budget, stopping_);
}

StreamingCellState WorldStreamingSubsystem::CellState(uint32 cell) const noexcept {
    return table_ ? table_->State(cell) : StreamingCellState::Unloaded;
}

StreamingCellTarget WorldStreamingSubsystem::CellTarget(uint32 cell) const noexcept {
    const Span<const StreamingCellDemand> demands = selection_.Demands();
    return cell < demands.Size() ? demands[cell].target : StreamingCellTarget::Unloaded;
}

ErrorCode WorldStreamingSubsystem::CellError(uint32 cell) const noexcept {
    return table_ ? table_->Error(cell) : ErrorCode::None;
}

ObjectHandle WorldStreamingSubsystem::CellLevel(uint32 cell) const noexcept {
    return table_ ? table_->Level(cell) : ObjectHandle{};
}

} // namespace rocks
