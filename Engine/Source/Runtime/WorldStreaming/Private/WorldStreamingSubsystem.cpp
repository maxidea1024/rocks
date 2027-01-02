#include "CookedCellSource.h"
#include "StreamingCellTable.h"
#include "WorldStreamingConfig.h"
#include "WorldStreamingNames.h"
#include "WorldStreamingTrace.h"

#include <Core/Text/StringBuilder.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/NamePool.h>
#include <LevelAssets/LevelLoader.h>
#include <Object/NameField.h>
#include <Platform/Clock.h>
#include <TraceCapture/TraceCpuScope.h>
#include <World/Streaming/WorldStreamingSettings.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <WorldStreaming/StreamingSourceChange.h>
#include <WorldStreaming/WorldStreamingSubsystem.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::WorldStreamingSubsystem)

namespace rocks {

namespace {

constexpr LogCategory LogWorldStreaming{"WorldStreaming"};

bool HasLayer(const StreamingCellInfo& cell, usize layer) noexcept {
    for (const uint16 number : cell.layers) {
        if (number == layer) {
            return true;
        }
    }

    return false;
}

uint64 PlatformClock(void*) noexcept {
    return platform::MonotonicNanoseconds();
}

// 막고 기다리는 동안 셀을 다시 고르는 횟수의 상한이다.
constexpr uint32 MaxStreamingBlockPasses = 16;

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
    : allocator_(&allocator), index_(allocator), layers_(allocator), layerListeners_(allocator),
      layerTargets_(allocator), selection_(allocator), nextSelection_(allocator),
      usedSources_(allocator), sources_(allocator) {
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
    world_ = &world;
    auto added = world.SetStreamingBlocker(&OnBlock, this);
    blocking_ = added.IsOk();
    if (added) {
        added = world.SetStreamingCellLocator(this);
        locating_ = added.IsOk();
    }

    if (added) {
        added = world.AddLevelListener(&OnLevelChanged, this);
    }

    if (added) {
        added = world.AddRegenerationPrepareListener(&OnRegenerationPrepare, this);
    }

    if (added) {
        added = world.AddLevelReloader(&OnReload, this);
    }

    if (added) {
        added = world.AddLoadQuery(&IsLoadSettled, this);
    }

    if (added) {
        added = AddDumpCommand(world);
    }

    if (!added) {
        Detach(world);
        return added;
    }

    table_ = Move(table.Value());
    return Result<void>::Success();
}

void WorldStreamingSubsystem::Detach(World& world) noexcept {
    RemoveDumpCommand(world);
    // 달지 못한 것을 떼면 NotFound이고 아무 일도 없다.
    (void)world.RemoveLoadQuery(&IsLoadSettled, this);
    (void)world.RemoveLevelReloader(&OnReload, this);
    (void)world.RemoveRegenerationPrepareListener(&OnRegenerationPrepare, this);
    (void)world.RemoveLevelListener(&OnLevelChanged, this);
    if (blocking_) {
        (void)world.SetStreamingBlocker(nullptr, nullptr);
        blocking_ = false;
    }

    if (locating_) {
        (void)world.SetStreamingCellLocator(nullptr);
        locating_ = false;
    }

    if (loader_ != nullptr) {
        (void)loader_->SetStreamingDriver(nullptr);
        loader_ = nullptr;
    }

    world_ = nullptr;
}

void WorldStreamingSubsystem::OnWorldBeginPlay(World& world) noexcept {
    UpdateState(world);
}

void WorldStreamingSubsystem::OpenMap(World& world) noexcept {
    if (!stopping_ && state_ == WorldStreamingState::Starting) {
        Start(world);
    }
}

void WorldStreamingSubsystem::Deinitialize(World& world) noexcept {
    if (loader_ != nullptr) {
        Detach(world);
    }

    if (table_) {
        table_->Abandon();
    }

    Clear();
    nextSource_.Reset();
    layerListeners_.Clear();
    hold_ = nullptr;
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
        // 설정을 읽지 못하면 다음 판정의 Start가 그 오류를 알린다.
        const auto streams = self.StreamsMainLevel(world);
        if (streams && !streams.Value()) {
            self.nextSource_.Reset();
            self.state_ = WorldStreamingState::Idle;
            return;
        }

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

bool WorldStreamingSubsystem::OnReload(void* owner, World& world, ObjectHandle level) noexcept {
    (void)world;
    return static_cast<WorldStreamingSubsystem*>(owner)->table_->RequestReload(level);
}

void WorldStreamingSubsystem::Clear() noexcept {
    source_.Reset();
    index_.Clear();
    layers_.Clear();
    layerTargets_.Clear();
    layerTargetsChanged_ = false;
    selection_.Clear();
    nextSelection_.Clear();
    usedSources_.Clear();
    sources_.Clear();
    selected_ = false;
    selectionFailed_ = false;
    rejectedSources_ = 0;
    performance_ = StreamingPerformance::Good;
}

Result<bool> WorldStreamingSubsystem::StreamsMainLevel(World& world) const noexcept {
    // 셀 공급자 없이 연 Tryout World는 셀로 나누지 않은 레벨을 편입한 것이다.
    const bool undivided = world.Kind() == WorldKind::Tryout && !nextSource_;
    return world.With<WorldSettings>(
        world.LevelWorldSettings(world.MainLevel()),
        [&](WorldSettings& value) noexcept { return value.streaming.enabled && !undivided; });
}

void WorldStreamingSubsystem::Start(World& world) noexcept {
    const auto streams = StreamsMainLevel(world);
    if (streams && !streams.Value()) {
        nextSource_.Reset();
        state_ = WorldStreamingState::Idle;
        return;
    }

    auto begun = streams ? Begin(world, world.LevelWorldSettings(world.MainLevel()))
                         : Result<void>::Failure(streams.Error());
    if (begun) {
        state_ = WorldStreamingState::Running;
        if (hold_ != nullptr) {
            hold_->OnStreamingStarted(world);
        }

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

        auto cooked = CookedCellSource::Create(*allocator_, world, *loader_, map.Value());
        if (!cooked) {
            return Result<void>::Failure(cooked.Error());
        }

        source_ = Move(cooked.Value());
    }

    auto cells = source_->MakeCells(*allocator_);
    if (!cells) {
        return Result<void>::Failure(cells.Error());
    }

    auto layerTypes = source_->MakeLayerTypes(*allocator_);
    if (!layerTypes) {
        return Result<void>::Failure(layerTypes.Error());
    }

    auto hlodGrids = source_->MakeHlodGrids(*allocator_);
    if (!hlodGrids) {
        return Result<void>::Failure(hlodGrids.Error());
    }

    auto read = world.With<WorldSettings>(settings, [&](WorldSettings& value) noexcept {
        auto mainName = MainGridName(world, value.streaming.mainGrid);
        if (!mainName) {
            return Result<void>::Failure(mainName.Error());
        }

        if (auto built = index_.Build(value.streaming, mainName.Value(), Move(cells.Value()),
                                      hlodGrids.Value().View());
            !built) {
            return built;
        }

        layerOperator_ = value.streaming.layerOperator;
        return layers_.Start(value.streaming.layers.View(), layerTypes.Value().View());
    });
    if (!read) {
        return read;
    }

    if (auto sized = layerTargets_.TryResize(index_.Cells().Size()); !sized) {
        return sized;
    }

    mode_ = world.StreamingMode();
    RefreshLayerTargets();
    return table_->Start(*source_, index_.Cells());
}

void WorldStreamingSubsystem::RefreshLayerTargets() noexcept {
    const Span<const StreamingCellInfo> cells = index_.Cells();
    for (usize cell = 0; cell < cells.Size(); ++cell) {
        const bool skipped = (mode_ == WorldStreamingMode::AllCellsWithoutClientOnly &&
                              cells[cell].clientOnlyVisible) ||
                             (cells[cell].hlod && !hlodEnabled_);
        layerTargets_[cell] =
            skipped ? StreamingCellTarget::Unloaded
                    : StreamingCellLayerTarget(cells[cell], layers_.Effective(), layerOperator_);
    }

    layerTargetsChanged_ = true;
}

Result<void> WorldStreamingSubsystem::SetCellHold(IStreamingCellHold* hold) noexcept {
    if (hold != nullptr) {
        if (hold_ != nullptr) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }

        // stopping_이면 앞 맵의 셀이 아직 남아 있어 멈춤 알림이 짝 없이 간다.
        if (stopping_ || state_ == WorldStreamingState::Running) {
            return Result<void>::Failure(ErrorCode::Busy);
        }
    }

    hold_ = hold;
    return Result<void>::Success();
}

void WorldStreamingSubsystem::SetHlodCellsEnabled(bool enabled) noexcept {
    if (hlodEnabled_ == enabled) {
        return;
    }

    hlodEnabled_ = enabled;
    if (state_ == WorldStreamingState::Running) {
        RefreshLayerTargets();
    }
}

Result<void> WorldStreamingSubsystem::CheckLayers() const noexcept {
    switch (state_) {
    case WorldStreamingState::Running:
        return Result<void>::Success();
    case WorldStreamingState::Starting:
        return Result<void>::Failure(ErrorCode::NotReady);
    case WorldStreamingState::Idle:
    case WorldStreamingState::Failed:
        break;
    }

    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> WorldStreamingSubsystem::SetLayerState(AssetId layer, WorldLayerState state,
                                                    bool recursive) noexcept {
    if (auto checked = CheckLayers(); !checked) {
        return checked;
    }

    if (auto set = layers_.Set(layer, state, recursive); !set) {
        return set;
    }

    // 실효 상태가 그대로면 셀이 바라는 상태도 그대로다.
    if (!layers_.HasChange()) {
        return Result<void>::Success();
    }

    RefreshLayerTargets();
    NotifyLayerChanges();
    return Result<void>::Success();
}

Result<WorldLayerState> WorldStreamingSubsystem::GetLayerState(AssetId layer) const noexcept {
    auto checked = CheckLayers();
    return checked ? layers_.Get(layer) : Result<WorldLayerState>::Failure(checked.Error());
}

Result<WorldLayerState>
WorldStreamingSubsystem::GetEffectiveLayerState(AssetId layer) const noexcept {
    auto checked = CheckLayers();
    return checked ? layers_.GetEffective(layer)
                   : Result<WorldLayerState>::Failure(checked.Error());
}

void WorldStreamingSubsystem::NotifyLayerChanges() noexcept {
    // listener가 다시 바꾼 것은 바깥 호출이 이어서 알린다.
    if (notifyingLayers_) {
        return;
    }

    notifyingLayers_ = true;
    WorldLayerChange change;
    while (layers_.TakeChange(change)) {
        for (const LayerListenerEntry& entry : layerListeners_) {
            entry.listener(entry.owner, *this, change);
        }
    }

    notifyingLayers_ = false;
}

Result<void> WorldStreamingSubsystem::AddLayerListener(WorldLayerListener listener,
                                                       void* owner) noexcept {
    if (listener == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (notifyingLayers_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    for (const LayerListenerEntry& entry : layerListeners_) {
        if (entry.listener == listener && entry.owner == owner) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    return layerListeners_.TryPushBack(LayerListenerEntry{listener, owner});
}

Result<void> WorldStreamingSubsystem::RemoveLayerListener(WorldLayerListener listener,
                                                          void* owner) noexcept {
    if (listener == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (notifyingLayers_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    for (usize at = 0; at < layerListeners_.Size(); ++at) {
        if (layerListeners_[at].listener == listener && layerListeners_[at].owner == owner) {
            return layerListeners_.TryRemoveAt(at);
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> WorldStreamingSubsystem::Choose(StreamingCellSelection& selection,
                                             Span<const StreamingSource> sources) const noexcept {
    return mode_ == WorldStreamingMode::BySources
               ? selection.Select(index_, sources, layerTargets_.View())
               : selection.SelectAll(index_, layerTargets_.View());
}

bool WorldStreamingSubsystem::HasReached(const StreamingCellSelection& selection) const noexcept {
    for (const uint32 cell : selection.Order()) {
        if (!HasReached(selection, cell) && !IsLostHlodCell(cell)) {
            return false;
        }
    }

    return true;
}

bool WorldStreamingSubsystem::IsLostHlodCell(uint32 cell) const noexcept {
    return index_.Cells()[cell].hlod && table_->State(cell) == StreamingCellState::Failed;
}

bool WorldStreamingSubsystem::HasReached(const StreamingCellSelection& selection,
                                         uint32 cell) const noexcept {
    const StreamingCellState state = table_->State(cell);
    return state == StreamingCellState::Activated ||
           (state == StreamingCellState::Loaded &&
            selection.Demands()[cell].target != StreamingCellTarget::Activated);
}

Result<bool>
WorldStreamingSubsystem::IsStreamingCompleted(Span<const StreamingSource> sources) const noexcept {
    auto readiness = QueryStreaming(sources);
    return readiness ? Result<bool>::Success(readiness.Value().IsCompleted())
                     : Result<bool>::Failure(readiness.Error());
}

Result<StreamingReadiness>
WorldStreamingSubsystem::QueryStreaming(Span<const StreamingSource> sources) const noexcept {
    using Out = Result<StreamingReadiness>;
    for (const StreamingSource& source : sources) {
        if (!IsUsableStreamingSource(source)) {
            return Out::Failure(ErrorCode::InvalidArgument);
        }
    }

    StreamingReadiness readiness;
    readiness.state = state_;
    if (state_ != WorldStreamingState::Running) {
        return Out::Success(readiness);
    }

    StreamingCellSelection selection(*allocator_);
    if (auto selected = selection.Select(index_, sources, layerTargets_.View()); !selected) {
        return Out::Failure(selected.Error());
    }

    for (const uint32 cell : selection.Order()) {
        if (IsLostHlodCell(cell)) {
            continue;
        }

        ++readiness.cells;
        if (HasReached(selection, cell)) {
            ++readiness.reachedCells;
        } else if (table_->State(cell) != StreamingCellState::Failed) {
            continue;
        } else if (index_.Cells()[cell].spatial) {
            ++readiness.failedCells;
            readiness.error =
                readiness.error == ErrorCode::None ? table_->Error(cell) : readiness.error;
        } else {
            ++readiness.failedCommonCells;
        }
    }

    return Out::Success(readiness);
}

Result<StreamingReadiness> WorldStreamingSubsystem::QueryLayer(AssetId layer) const noexcept {
    using Out = Result<StreamingReadiness>;
    if (auto checked = CheckLayers(); !checked) {
        return Out::Failure(checked.Error());
    }

    auto number = layers_.FindRuntimeLayer(layer);
    if (!number) {
        return Out::Failure(number.Error());
    }

    StreamingReadiness readiness;
    readiness.state = state_;
    readiness.selecting = !selected_ || layerTargetsChanged_ || world_->StreamingMode() != mode_;
    const Span<const StreamingCellInfo> cells = index_.Cells();
    for (uint32 cell = 0; !readiness.selecting && cell < cells.Size(); ++cell) {
        if (!HasLayer(cells[cell], number.Value()) || IsLostHlodCell(cell)) {
            continue;
        }

        const StreamingCellState state = table_->State(cell);
        const bool failed = state == StreamingCellState::Failed;
        if (selection_.Demands()[cell].target == StreamingCellTarget::Unloaded) {
            // 바라지 않는 셀은 아직 내려가는 중일 때만 센다.
            const bool leaving =
                !failed && state != StreamingCellState::Unloaded && !table_->IsHeld(cell);
            readiness.cells += leaving ? 1 : 0;
            continue;
        }

        ++readiness.cells;
        if (HasReached(selection_, cell)) {
            ++readiness.reachedCells;
        } else if (failed) {
            ++readiness.failedCells;
            readiness.error =
                readiness.error == ErrorCode::None ? table_->Error(cell) : readiness.error;
        }
    }

    return Out::Success(readiness);
}

Result<bool> WorldStreamingSubsystem::IsAllStreamingCompleted() const noexcept {
    if (state_ != WorldStreamingState::Running) {
        return Result<bool>::Success(state_ == WorldStreamingState::Idle);
    }

    // 방식을 바꿨다. 새 방식의 셀은 다음 판정이 고른다.
    if (world_->StreamingMode() != mode_) {
        return Result<bool>::Success(false);
    }

    StreamingCellSelection selection(*allocator_);
    if (auto selected = ChooseNow(selection); !selected) {
        return Result<bool>::Failure(selected.Error());
    }

    return Result<bool>::Success(HasReached(selection));
}

Result<void> WorldStreamingSubsystem::ChooseNow(StreamingCellSelection& selection) const noexcept {
    Array<StreamingSource> sources(*allocator_);
    if (mode_ == WorldStreamingMode::BySources) {
        if (auto collected = world_->CollectStreamingSources(sources); !collected) {
            return collected;
        }

        for (usize index = sources.Size(); index > 0; --index) {
            if (!IsUsableStreamingSource(sources[index - 1])) {
                (void)sources.TryRemoveAt(index - 1);
            }
        }
    }

    return Choose(selection, sources.View());
}

Result<bool> WorldStreamingSubsystem::HasSettled(StringBuilderBase* waiting) const noexcept {
    if (stopping_ || state_ == WorldStreamingState::Starting) {
        if (waiting != nullptr) {
            waiting->Append("the streaming settings of the map");
        }

        return Result<bool>::Success(false);
    }

    // 스트리밍하지 않는 맵이거나 시작하지 못한 맵이다. 뒤의 것은 이미 Error를 남겼다.
    if (state_ != WorldStreamingState::Running) {
        return Result<bool>::Success(true);
    }

    if (world_->StreamingMode() != mode_) {
        return Result<bool>::Success(false);
    }

    StreamingCellSelection selection(*allocator_);
    if (auto selected = ChooseNow(selection); !selected) {
        return Result<bool>::Failure(selected.Error());
    }

    const bool unfinished = HasUnfinishedCells(selection);
    if (unfinished && waiting != nullptr) {
        AppendUnfinishedCells(selection, *waiting);
    }

    return Result<bool>::Success(!unfinished);
}

void WorldStreamingSubsystem::AppendUnfinishedCells(const StreamingCellSelection& selection,
                                                    StringBuilderBase& out) const noexcept {
    constexpr uint32 MaxNames = 3;
    uint32 count = 0;
    for (const uint32 cell : selection.Order()) {
        if (!IsUnfinished(selection, cell)) {
            continue;
        }

        if (count < MaxNames) {
            out.Append(count == 0 ? "streaming cells " : ", ");
            out.Append(index_.Cells()[cell].name.View());
        }

        ++count;
    }

    if (count > MaxNames) {
        out.AppendFormat(" and {} more", count - MaxNames);
    }
}

bool WorldStreamingSubsystem::IsLoadSettled(void* owner, World& world,
                                            StringBuilderBase* waiting) noexcept {
    auto& self = *static_cast<WorldStreamingSubsystem*>(owner);
    const auto settled = self.HasSettled(waiting);
    if (!settled && !self.settleFailed_) {
        Log::Warning(LogWorldStreaming,
                     "Could not tell whether the cells of {World} have been loaded: {Error}",
                     world.Name(), ErrorCodeName(settled.Error()));
    }

    self.settleFailed_ = !settled;
    return settled && settled.Value();
}

Result<void> WorldStreamingSubsystem::CollectSources(World& world) noexcept {
    sources_.Clear();
    // 서버 방식은 소스를 보지 않는다. 제공자의 실패와 움직임이 판정에 닿지 않는다.
    if (mode_ != WorldStreamingMode::BySources) {
        rejectedSources_ = 0;
        return Result<void>::Success();
    }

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

bool WorldStreamingSubsystem::HasUnfinishedCells(
    const StreamingCellSelection& selection) const noexcept {
    for (const uint32 cell : selection.Order()) {
        if (IsUnfinished(selection, cell)) {
            return true;
        }
    }

    return false;
}

bool WorldStreamingSubsystem::IsUnfinished(const StreamingCellSelection& selection,
                                           uint32 cell) const noexcept {
    return !HasReached(selection, cell) && table_->State(cell) != StreamingCellState::Failed;
}

void WorldStreamingSubsystem::SelectCells(World& world, bool mayReuse) noexcept {
    ROCKS_TRACE_CPU_SCOPE("WorldStreaming.Select");
    if (mode_ != world.StreamingMode()) {
        mode_ = world.StreamingMode();
        RefreshLayerTargets();
    }

    auto chosen = CollectSources(world);
    // 덜 끝난 셀의 거리는 조금만 움직여도 우선순위와 등급을 바꾼다. 서버 방식은 거리를 쓰지 않는다.
    const bool reusable =
        mode_ != WorldStreamingMode::BySources || (mayReuse && !HasUnfinishedCells(selection_));
    if (chosen && selected_ && !layerTargetsChanged_ && reusable &&
        MatchesStreamingSources(usedSources_.View(), sources_.View())) {
        selectionFailed_ = false;
        ++stats_.reusedSelections;
        detail::TraceReusedSelection();
        return;
    }

    if (chosen) {
        chosen = Choose(nextSelection_, sources_.View());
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
    layerTargetsChanged_ = false;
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

void WorldStreamingSubsystem::UpdateState(World& world) noexcept {
    if (stopping_) {
        stopping_ = false;
        table_->Stop(world);
        if (hold_ != nullptr) {
            hold_->OnStreamingStopped(world);
        }

        Clear();
    }

    if (state_ == WorldStreamingState::Starting) {
        Start(world);
    }
}

void WorldStreamingSubsystem::OnBlock(void* owner, World& world,
                                      StreamingBlockScope scope) noexcept {
    static_cast<WorldStreamingSubsystem*>(owner)->Block(world, scope);
}

void WorldStreamingSubsystem::Block(World& world, StreamingBlockScope scope) noexcept {
    UpdateState(world);
    if (state_ != WorldStreamingState::Running) {
        return;
    }

    ROCKS_TRACE_CPU_SCOPE("WorldStreaming.Block");
    ++stats_.blocks;
    bool canSettle = true;
    // 게임이 부탁한 기다리기는 화면이 가려진 로딩이나 순간 이동이라 옛 셀을 남겨 두지 않는다.
    IStreamingCellHold* hold = scope == StreamingBlockScope::AllCells ? nullptr : hold_;
    // 들어온 셀의 Actor가 소스나 층을 바꿀 수 있어 더 기다릴 것이 없을 때까지 다시 고른다.
    for (uint32 pass = 0; pass < MaxStreamingBlockPasses; ++pass) {
        SelectCells(world, false);
        if (!selected_) {
            return;
        }

        table_->Release(world, selection_, hold);
        const bool changed = table_->Block(world, selection_, scope, canSettle, stopping_);
        table_->ReportCounts();
        if (!changed || stopping_) {
            return;
        }
    }

    ++stats_.unfinishedBlocks;
    Log::Error(LogWorldStreaming,
               "Streaming cells of {World} kept changing while the game waited for them; the rest "
               "continues in the next frames",
               world.Name());
}

void WorldStreamingSubsystem::RatePerformance(World& world) noexcept {
    const WorldStreamingLimits limits = ReadWorldStreamingLimits(world);
    const StreamingPerformanceRating rating = table_->Rate(selection_, limits.performance);
    if (rating.performance != performance_) {
        performance_ = rating.performance;
        Log::Info(LogWorldStreaming, "Streaming performance of {World} is now {Performance}",
                  world.Name(), detail::StreamingPerformanceName(performance_));
    }

    if (rating.blocks && limits.blockOnSlow) {
        world.RequestStreamingBlock(StreamingBlockScope::SlowCells);
    }
}

void WorldStreamingSubsystem::BeforeAdvance(World& world, const TickContext& context) noexcept {
    (void)context;
    UpdateState(world);
    if (state_ != WorldStreamingState::Running) {
        return;
    }

    const WorldStreamingLimits limits = ReadWorldStreamingLimits(world);
    frameNanoseconds_ = limits.frameNanoseconds;
    if (!world.IsPaused()) {
        SelectCells(world, true);
        if (selected_) {
            table_->Release(world, selection_, hold_);
            // 서버는 모든 셀이 필요하므로 한도를 두지 않는다.
            table_->Prepare(selection_,
                            mode_ == WorldStreamingMode::BySources ? limits.maxLoadingCells : 0);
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
    // 편입이 주 Level을 내렸으면 셀은 다음 판정에서 멈춤 알림과 함께 내려간다.
    if (hold_ != nullptr && !stopping_) {
        hold_->OnStreamingAdvanced(world);
    }

    // 앞 프레임 끝에 막고 기다리며 편입한 시간도 든다.
    detail::TraceCellAdoption(table_->TakeAdoptNanoseconds());
    table_->ReportCounts();
    if (!world.IsPaused() && !stopping_) {
        RatePerformance(world);
    }

    DrawDebug(world);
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

StreamingCellTarget WorldStreamingSubsystem::CellLayerTarget(uint32 cell) const noexcept {
    return cell < layerTargets_.Size() ? layerTargets_[cell] : StreamingCellTarget::Unloaded;
}

bool WorldStreamingSubsystem::IsCellHeld(uint32 cell) const noexcept {
    return table_ && table_->IsHeld(cell);
}

ObjectHandle WorldStreamingSubsystem::CellLevel(uint32 cell) const noexcept {
    return table_ ? table_->Level(cell) : ObjectHandle{};
}

Result<void> WorldStreamingSubsystem::AppendCellLevelsAt(const Vec3d& place,
                                                         Array<ObjectHandle>& out) const noexcept {
    Array<uint32> cells(*allocator_);
    if (auto found = index_.FindCellsUnder(place, cells); !found) {
        return found;
    }

    const usize first = out.Size();
    for (const uint32 cell : cells) {
        const ObjectHandle level = CellLevel(cell);
        if (level.IsNull()) {
            continue;
        }

        if (auto added = out.TryPushBack(level); !added) {
            (void)out.TryRemoveAt(first, out.Size() - first);
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
