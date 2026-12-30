// 낡은 grass map을 그리게 하고 저장하기(Docs/Design/Terrain 6.8.2절 "에디터에서 만들기").
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainGrassText.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Documents/PackageDirtyTracker.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Localization/Text.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Clock.h>
#include <Progress/ProgressBinding.h>
#include <Progress/ProgressHub.h>
#include <Progress/ProgressScope.h>
#include <Progress/ProgressTaskHandle.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainCollisionComponent.h>
#include <Terrain/Components/TerrainCollisionData.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Components/TerrainComponent.h>
#include <Terrain/Edit/TerrainCollisionMap.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Grass/TerrainGrassMap.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/Grass/TerrainGrassBuilder.h>
#include <TerrainEditor/Grass/TerrainGrassMapRenderer.h>
#include <TerrainEditor/Grass/TerrainGrassMaterialSource.h>
#include <TerrainMaterial/TerrainGrassMaterial.h>
#include <World/World.h>

namespace rocks {

namespace {

// 한 번에 그리는 수의 기본값이다(UE grass.GrassMap.MaxComponentsRendering의 에디터 값).
constexpr uint32 DefaultGrassMapsRendering = 3;

// Tick마다 계산하는 생성 키 수다. 큰 지형을 처음 열어도 프레임이 멈추지 않게 한다.
constexpr usize GrassKeysPerTick = 32;

// Finish가 component 하나를 다시 요청하는 횟수의 한도다. 렌더러가 읽는 중일 때의 요청은 세지
// 않으므로 보통은 몇 번이면 된다. 넘으면 낡은 것으로 남기고 다음 Tick이 이어 간다.
constexpr uint32 MaxGrassFinishRetries = 256;

// Finish에서 렌더러가 읽는 것도 없는데 결과가 이어서 오지 않은 Wait의 한도다. 넘으면 그리지 못하는
// 것으로 보고 그만둔다(렌더러의 결함으로 저장이나 명령이 끝나지 않는 일을 막는다).
constexpr uint32 MaxGrassIdleWaits = 1024;

// Finish에서 읽는 것의 수가 바뀌지 않는 시간의 기본 한도다. UE는 30초지만 셰이더를 그 안에서 강제로
// 컴파일한다. 여기서는 다른 스레드의 컴파일을 기다리므로 큰 셰이더 하나보다 훨씬 길게 둔다.
constexpr uint32 DefaultLoadingStallMilliseconds = 10 * 60 * 1000;
constexpr uint64 NanosecondsPerMillisecond = 1'000'000;

// Tick마다 다시 묻는 숨긴 component의 한도다. 지형 Actor마다 하나씩 묻는다.
constexpr uint32 MaxHiddenGrassProbes = 16;

// 저장 경고에 적는 component 수다.
constexpr usize MaxGrassCellsInWarning = 8;
constexpr usize GrassCellTextBytes = 256;

double NearestViewDistanceSquared(Span<const Vec3d> views, const Vec3d& center) noexcept {
    double nearest = views.IsEmpty() ? 0.0 : NumericLimits<double>::Max();
    for (const Vec3d& view : views) {
        const Vec3d offset = view - center;
        const double distance = Dot(offset, offset);
        nearest = distance < nearest ? distance : nearest;
    }

    return nearest;
}

} // namespace

TerrainGrassBuilder::TerrainGrassBuilder(World& world, editor::TransactionHistory& history,
                                         TerrainGrassMaterialSource& materials) noexcept
    : world_(world), history_(history), materials_(materials),
      maxRendering_(DefaultGrassMapsRendering),
      loadingStallMilliseconds_(DefaultLoadingStallMilliseconds) {
}

TerrainGrassBuilder::~TerrainGrassBuilder() {
    CancelAll();
    if (auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>()) {
        subsystem->SetGrassMapsPending(false);
    }
}

void TerrainGrassBuilder::SetRenderer(TerrainGrassMapRenderer* renderer) noexcept {
    if (renderer == renderer_) {
        return;
    }

    CancelAll();
    renderer_ = renderer;
}

void TerrainGrassBuilder::SetMaxRendering(uint32 count) noexcept {
    maxRendering_ = count == 0 ? 1 : count;
}

void TerrainGrassBuilder::SetLoadingStallLimit(uint32 milliseconds) noexcept {
    loadingStallMilliseconds_ = milliseconds;
}

bool TerrainGrassBuilder::IsGone(ErrorCode error) noexcept {
    return error == ErrorCode::StaleHandle || error == ErrorCode::Destroyed;
}

bool TerrainGrassBuilder::IsRebuildLeft(const Entry& entry) noexcept {
    return entry.state != State::Current && entry.isForced && entry.hasCurrentMap;
}

usize TerrainGrassBuilder::CountState(State state) const noexcept {
    usize count = 0;
    for (const Entry& entry : entries_) {
        count += entry.state == state ? 1 : 0;
    }

    return count;
}

bool TerrainGrassBuilder::CanRender() const noexcept {
    return renderer_ != nullptr && renderer_->IsAvailable(world_);
}

bool TerrainGrassBuilder::IsEditing() const noexcept {
    return history_.OpenEditCount() != 0 || history_.IsOpen();
}

void TerrainGrassBuilder::Tick() noexcept {
    ++tick_;
    isSuspended_ = false;
    isSaveCancelled_ = false;
    isStalled_ = false;
    warnedCount_ = 0;
    if (IsEditing()) {
        UpdatePending();
        return;
    }

    if (!CanRender()) {
        CancelAll();
    }

    // 훑기가 먼저다: 내려간 component나 바뀐 머티리얼의 결과를 넣지 않는다.
    if (ScanIfChanged() && CanRender()) {
        (void)TakeResults();
        RefreshBusy();
        CheckEntries(GrassKeysPerTick);
        StartRequests();
    }

    RequestCollision();
    UpdatePending();
}

bool TerrainGrassBuilder::TakeCollisionRequested() noexcept {
    const bool isRequested = isCollisionRequested_;
    isCollisionRequested_ = false;
    return isRequested;
}

void TerrainGrassBuilder::Suspend() noexcept {
    isSuspended_ = true;
    UpdatePending();
}

usize TerrainGrassBuilder::PendingCount() const noexcept {
    if (!CanRender()) {
        return 0;
    }

    usize count = 0;
    for (const Entry& entry : entries_) {
        const bool isWaiting = entry.state == State::Unchecked || entry.state == State::Outdated;
        const bool isLeft =
            entry.state == State::Rendering || (isWaiting && !terrains_[entry.terrain].isBusy);
        count += isLeft ? 1 : 0;
    }

    return count;
}

usize TerrainGrassBuilder::OutdatedCount() const noexcept {
    usize count = 0;
    for (const Entry& entry : entries_) {
        bool isCounted = false;
        switch (entry.state) {
        case State::Unchecked:
        case State::Waiting:
            break;
        case State::Current: {
            editor::PackageDirtyState state;
            isCounted = IsMapUnsaved(entry, state) && !state.dirty && !state.unsaved;
            break;
        }
        case State::Outdated:
        case State::Rendering:
        case State::Hidden:
        case State::Failed:
            isCounted = true;
            break;
        }

        count += isCounted ? 1 : 0;
    }

    return count;
}

usize TerrainGrassBuilder::UncheckedCount() const noexcept {
    return CountState(State::Unchecked);
}

usize TerrainGrassBuilder::WaitingCount() const noexcept {
    return CountState(State::Waiting);
}

Result<void> TerrainGrassBuilder::CollectOutdated(Array<TerrainGrassOutdated>& out) const noexcept {
    using Reason = TerrainGrassOutdated::Reason;
    out.Clear();
    for (const Entry& entry : entries_) {
        if (entry.state == State::Current) {
            continue;
        }

        TerrainGrassOutdated outdated;
        outdated.terrain = terrains_[entry.terrain].guid;
        outdated.cell = entry.cell;
        outdated.hasCurrentMap = IsRebuildLeft(entry);
        if (entry.state == State::Hidden) {
            outdated.reason = Reason::Hidden;
        } else if (entry.state == State::Waiting) {
            outdated.reason = Reason::Material;
        } else if (entry.state == State::Failed) {
            outdated.reason = Reason::Failed;
        }

        if (auto added = out.TryPushBack(outdated); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void TerrainGrassBuilder::NoteMapChanged(Entry& entry) noexcept {
    editor::PackageDirtyState state;
    entry.isMapChanged = history_.FindPackageState(entry.component, state);
    entry.savesAtChange = state.saves;
    entry.isCollisionChanged = true;
}

bool TerrainGrassBuilder::IsMapUnsaved(const Entry& entry,
                                       editor::PackageDirtyState& state) const noexcept {
    return entry.isMapChanged && history_.FindPackageState(entry.component, state) &&
           state.saves == entry.savesAtChange;
}

usize TerrainGrassBuilder::MarkUnsaved() noexcept {
    if (IsEditing()) {
        return 0;
    }

    usize count = 0;
    for (const Entry& entry : entries_) {
        editor::PackageDirtyState state;
        if (IsMapUnsaved(entry, state)) {
            ++count;
            history_.MarkPackages(Span<const ObjectHandle>(&entry.component, 1));
        }
    }

    if (count != 0) {
        history_.NoteUnrecorded();
    }

    return count;
}

void TerrainGrassBuilder::UpdatePending() noexcept {
    if (auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>()) {
        // 예약한 충돌은 다음 프레임의 병합 처리가 만든다.
        const bool isLeft = PendingCount() != 0 || isCollisionRequested_;
        subsystem->SetGrassMapsPending(!isSuspended_ && !IsEditing() && isLeft);
    }
}

void TerrainGrassBuilder::RebuildAll() noexcept {
    isRebuildPending_ = true;
    if (!IsEditing()) {
        (void)ScanIfChanged();
    }

    UpdatePending();
}

void TerrainGrassBuilder::ForceEntries() noexcept {
    isRebuildPending_ = false;
    for (Entry& entry : entries_) {
        if (entry.state == State::Current && entry.materialHash == ContentHash{}) {
            continue;
        }

        CancelRequest(entry);
        entry.isForced = true;
        entry.triedTick = 0;
        if (entry.state != State::Waiting) {
            entry.state = State::Unchecked;
        }
    }
}

void TerrainGrassBuilder::StartRequests() noexcept {
    // 숨긴 것이 많아도 Tick마다 묻는 수가 늘지 않게, 거절된 수도 함께 센다.
    usize rendering = RenderingCount();
    uint32 refused = 0;
    while (rendering < maxRendering_ && refused < maxRendering_ + MaxHiddenGrassProbes) {
        Entry* next = NextRequest();
        if (next == nullptr) {
            return;
        }

        Start(*next);
        if (next->state == State::Rendering) {
            ++rendering;
        } else {
            ++refused;
        }
    }
}

TerrainGrassBuilder::Entry* TerrainGrassBuilder::NextRequest() noexcept {
    // 낡은 것이 숨긴 것보다 먼저고, 그다음은 오래전에 시도한 것(0은 아직), 가까운 것 순이다. 그래서
    // 셰이더를 기다리는 것 몇 개가 나머지를 막지 않는다.
    const Span<const Vec3d> views = world_.ViewLocations();
    Entry* best = nullptr;
    double bestDistance = 0.0;
    for (Entry& entry : entries_) {
        const bool isWanted = entry.state == State::Outdated || entry.state == State::Hidden;
        if (!isWanted || terrains_[entry.terrain].isBusy || entry.triedTick == tick_ ||
            entry.retryCount >= MaxGrassFinishRetries) {
            continue;
        }

        const double distance = NearestViewDistanceSquared(views, entry.center);
        bool isBetter = best == nullptr;
        if (!isBetter && entry.state != best->state) {
            isBetter = entry.state == State::Outdated;
        } else if (!isBetter && entry.triedTick != best->triedTick) {
            isBetter = entry.triedTick < best->triedTick;
        } else if (!isBetter) {
            isBetter = distance < bestDistance;
        }

        if (isBetter) {
            best = &entry;
            bestDistance = distance;
        }
    }

    return best;
}

void TerrainGrassBuilder::Start(Entry& entry) noexcept {
    auto material = materials_.Find(entry.material);
    if (!material || material.Value() == nullptr) {
        // 훑은 뒤 머티리얼의 답이 바뀌었다. 번호가 커져 다음에 다시 훑는다.
        entry.state = State::Waiting;
        return;
    }

    if (auto captured = CaptureInputs(entry, *material.Value()); !captured) {
        Fail(entry, captured.Error());
        return;
    }

    const bool wasHidden = entry.state == State::Hidden;
    const bool readsPhysicalMaterial = !entry.capture.physicalMaterials.IsEmpty();
    auto begun = renderer_->Begin(world_, {.component = entry.component,
                                           .material = entry.material,
                                           .weightCount = entry.capture.weightCount,
                                           .readsPhysicalMaterial = readsPhysicalMaterial});
    if (begun) {
        entry.ticket = begun.Value();
        entry.state = State::Rendering;
        if (wasHidden) {
            SpreadHidden(entry, true);
        }
    } else if (begun.Error() == ErrorCode::NotFound) {
        Retry(entry, State::Hidden);
        // 숨긴 것은 기다려도 보이지 않는다. 이 Finish에서는 다시 묻지 않는다.
        entry.retryCount = isFinishing_ ? MaxGrassFinishRetries : 0;
        SpreadHidden(entry, false);
    } else {
        Fail(entry, begun.Error());
    }
}

void TerrainGrassBuilder::SpreadHidden(const Entry& asked, bool isShown) noexcept {
    for (Entry& entry : entries_) {
        if (entry.state != State::Hidden || entry.proxy != asked.proxy) {
            continue;
        }

        if (isShown) {
            entry.state = State::Outdated;
            entry.triedTick = 0;
        } else {
            entry.triedTick = tick_;
        }
    }
}

void TerrainGrassBuilder::Retry(Entry& entry, State state) noexcept {
    entry.state = state;
    entry.triedTick = tick_;
    entry.retryCount += isFinishing_ && renderer_->LoadingCount(world_) == 0 ? 1 : 0;
}

Result<void> TerrainGrassBuilder::CaptureInputs(Entry& entry,
                                                const TerrainGrassMaterial& material) noexcept {
    Capture capture;
    capture.key = entry.key;
    capture.placement = entry.placement;
    capture.mergedRevision = entry.mergedRevision;
    capture.bakesHeight = entry.bakesHeight;
    if (auto copied = capture.physicalMaterials.TryAppend(material.physicalMaterials.View());
        !copied) {
        return copied;
    }

    for (const TerrainGrassMaterialOutput& output : material.outputs) {
        TerrainGrassPlane plane;
        auto text = output.name.TryClone(TerrainAllocator());
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        plane.name = Move(text.Value());
        if (auto added = capture.planes.TryPushBack(Move(plane)); !added) {
            return added;
        }

        if (auto added = capture.indices.TryPushBack(output.index); !added) {
            return added;
        }

        capture.weightCount =
            output.index + 1 > capture.weightCount ? output.index + 1 : capture.weightCount;
        TerrainNamedGrassType type(TerrainAllocator());
        auto name = world_.Objects().Names()->TryIntern(output.name.View());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        type.name = name.Value();
        if (!output.grassType.IsNull()) {
            if (auto assigned = type.grassType.TryAssign(output.grassType, StringView());
                !assigned) {
                return assigned;
            }
        }

        if (auto added = capture.types.TryPushBack(Move(type)); !added) {
            return added;
        }
    }

    auto read = world_.With<TerrainComponent>(
        entry.component, [&](const TerrainComponent& value) noexcept -> Result<void> {
            const TerrainComponentEditData* data = value.EditData();
            if (data == nullptr) {
                return Result<void>::Failure(ErrorCode::Destroyed);
            }

            capture.componentSizeQuads = data->componentSizeQuads;
            for (const TerrainMergedWeights& layer : data->merged.weights) {
                if (layer.layerInfo == EngineTerrainHoleLayerId) {
                    return capture.holeWeights.TryAppend(layer.weights.View());
                }
            }

            return Result<void>::Success();
        });
    if (read) {
        entry.capture = Move(capture);
    }

    return read;
}

uint32 TerrainGrassBuilder::TakeResults() noexcept {
    uint32 stored = 0;
    TerrainGrassMapResult result;
    while (renderer_->Take(world_, result)) {
        Entry* entry = nullptr;
        for (Entry& candidate : entries_) {
            if (candidate.state == State::Rendering && candidate.ticket == result.ticket) {
                entry = &candidate;
                break;
            }
        }

        if (entry == nullptr) {
            continue;
        }

        entry->ticket = 0;
        entry->state = State::Unchecked;
        ErrorCode error = result.error;
        // 높이만 청했는데 옮기는 것이 없는 머티리얼이다. 빈 결과를 저장해 다시 묻지 않는다.
        const bool isUnmoved = error == ErrorCode::Unsupported && entry->capture.weightCount == 0 &&
                               entry->capture.physicalMaterials.IsEmpty();
        if (error == ErrorCode::None || isUnmoved) {
            auto kept = StoreResult(*entry, result);
            error = kept ? ErrorCode::None : kept.Error();
        }

        // 그리는 사이에 바뀐 입력의 실패는 지금 입력의 실패가 아니다.
        const Capture& capture = entry->capture;
        const bool isSameInput =
            entry->isKeyed && capture.key == entry->key && capture.placement == entry->placement;
        if (error == ErrorCode::None) {
            ++stored;
            entry->isForced = false;
            entry->triedTick = 0;
            entry->retryCount = 0;
        } else if (error == ErrorCode::NotReady || !isSameInput) {
            Retry(*entry, State::Unchecked);
        } else {
            Fail(*entry, error);
        }

        entry->capture = Capture{};
    }

    return stored;
}

Result<void> TerrainGrassBuilder::StoreResult(Entry& entry,
                                              TerrainGrassMapResult& result) noexcept {
    Capture& capture = entry.capture;
    const usize side = static_cast<usize>(capture.componentSizeQuads) + 1;
    const usize vertexCount = side * side;
    const bool isDrawn = result.error == ErrorCode::None;
    const usize numberCount = capture.physicalMaterials.IsEmpty() ? 0 : vertexCount;
    if (isDrawn && (result.heights.Size() != vertexCount ||
                    result.weights.Size() != vertexCount * capture.weightCount ||
                    result.physicalMaterials.Size() != numberCount)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto collision = isDrawn ? MakeCollisionMap(entry, result)
                             : Result<SharedPtr<const TerrainCollisionMap>>::Success({});
    if (!collision) {
        return Result<void>::Failure(collision.Error());
    }

    for (usize index = 0; index < capture.planes.Size(); ++index) {
        const Span<const uint8> weights =
            result.weights.View().Mid(capture.indices[index] * vertexCount, vertexCount);
        if (auto copied = capture.planes[index].weights.TryAppend(weights); !copied) {
            return copied;
        }
    }

    auto map = isDrawn
                   ? TerrainGrassMap::TryCreate(capture.componentSizeQuads, Move(result.heights),
                                                Move(capture.planes), capture.holeWeights.View())
                   : TerrainGrassMap::TryCreateEmpty(capture.componentSizeQuads);
    if (!map) {
        return Result<void>::Failure(map.Error());
    }

    // 레벨을 dirty로 만들지 않고 undo에도 넣지 않는다: 다른 데이터에서 다시 구할 수 있는 값이다.
    auto stored = world_.With<TerrainComponent>(
        entry.component, [&](TerrainComponent& value) noexcept -> Result<void> {
            return value.StoreGrassMap(
                {capture.key, capture.placement, Move(map.Value()), Move(collision.Value())},
                Move(capture.types));
        });
    if (stored) {
        NoteMapChanged(entry);
    }

    return stored;
}

Result<SharedPtr<const TerrainCollisionMap>>
TerrainGrassBuilder::MakeCollisionMap(const Entry& entry, TerrainGrassMapResult& result) noexcept {
    using MapResult = Result<SharedPtr<const TerrainCollisionMap>>;
    const Capture& capture = entry.capture;
    if (!capture.bakesHeight && capture.physicalMaterials.IsEmpty()) {
        return MapResult::Success({});
    }

    Array<int16> offsets(TerrainAllocator());
    if (capture.bakesHeight) {
        const auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
        const TerrainInfo* info =
            subsystem != nullptr ? subsystem->FindInfo(terrains_[entry.terrain].guid) : nullptr;
        if (info == nullptr || info->MergedRevision(entry.component) != capture.mergedRevision) {
            return MapResult::Failure(ErrorCode::NotReady);
        }

        auto read = world_.With<TerrainComponent>(
            entry.component, [&](const TerrainComponent& value) noexcept -> Result<void> {
                const TerrainComponentEditData* data = value.EditData();
                if (data == nullptr) {
                    return Result<void>::Failure(ErrorCode::NotReady);
                }

                auto made = TerrainCollisionMap::HeightOffsets(result.heights.View(),
                                                               data->merged.heights.View());
                if (!made) {
                    return Result<void>::Failure(made.Error());
                }

                offsets = Move(made.Value());
                return Result<void>::Success();
            });
        if (!read) {
            return MapResult::Failure(read.Error());
        }
    }

    Array<AssetId> materials(TerrainAllocator());
    if (auto copied = materials.TryAppend(capture.physicalMaterials.View()); !copied) {
        return MapResult::Failure(copied.Error());
    }

    return TerrainCollisionMap::TryCreate(capture.componentSizeQuads, Move(offsets),
                                          Move(result.physicalMaterials), Move(materials));
}

bool TerrainGrassBuilder::IsCollisionOutdated(const TerrainInfo& info,
                                              const Entry& entry) noexcept {
    const Optional<IntVec2> cell = info.ComponentKey(entry.component);
    const ObjectHandle pair = cell.HasValue() ? info.FindCollisionComponent(*cell) : ObjectHandle{};
    if (pair.IsNull()) {
        return false;
    }

    ContentHash wanted{};
    bool isOutdated = false;
    (void)world_.With<TerrainComponent>(
        entry.component, [&](const TerrainComponent& value) noexcept {
            const TerrainComponentEditData* data = value.EditData();
            wanted = data != nullptr ? data->grass.CollisionHash() : ContentHash{};
        });
    (void)world_.With<TerrainCollisionComponent>(
        pair, [&](const TerrainCollisionComponent& value) noexcept {
            const TerrainCollisionData* data = value.CollisionData();
            isOutdated = data != nullptr && data->mapHash != wanted;
        });
    return isOutdated;
}

void TerrainGrassBuilder::RequestCollision() noexcept {
    auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return;
    }

    for (Entry& entry : entries_) {
        if (!entry.isCollisionChanged) {
            continue;
        }

        const TerrainInfo* info = subsystem->FindInfo(terrains_[entry.terrain].guid);
        if (info == nullptr || !IsCollisionOutdated(*info, entry)) {
            entry.isCollisionChanged = false;
            entry.isCollisionFailed = false;
            continue;
        }

        if (auto requested = subsystem->RequestMerge(info->TerrainGuid(), entry.component,
                                                     TerrainMergeKind::Collision);
            !requested) {
            // 다음 Tick이 다시 한다. 그 전에 저장하면 남은 병합으로 저장되어 쿠킹이 거부하고, 다시
            // 연 레벨이 이어서 한다.
            (void)world_.With<TerrainComponent>(
                entry.component, [](TerrainComponent& value) noexcept {
                    if (TerrainComponentEditData* data = value.EditData()) {
                        data->merged.pending = data->merged.pending | TerrainMergeKind::Collision;
                    }
                });
            if (!entry.isCollisionFailed) {
                Log::Error(LogTerrainEditor,
                           "The collision of terrain component ({X}, {Y}) could not be updated "
                           "from its material: {Error}",
                           entry.cell.x, entry.cell.y, ErrorCodeName(requested.Error()));
            }

            entry.isCollisionFailed = true;
            continue;
        }

        entry.isCollisionChanged = false;
        entry.isCollisionFailed = false;
        isCollisionRequested_ = true;
    }
}

void TerrainGrassBuilder::Fail(Entry& entry, ErrorCode error) noexcept {
    CancelRequest(entry);
    if (IsGone(error)) {
        SetNothingToBuild(entry);
        return;
    }

    entry.state = State::Failed;
    Log::Error(LogTerrainEditor,
               "The grass map of terrain component ({X}, {Y}) could not be built; it keeps its "
               "previous grass until its terrain or material changes: {Error}",
               entry.cell.x, entry.cell.y, ErrorCodeName(error));
}

void TerrainGrassBuilder::CancelRequest(Entry& entry) noexcept {
    if (entry.state != State::Rendering) {
        return;
    }

    renderer_->Cancel(entry.ticket);
    entry.ticket = 0;
    entry.capture = Capture{};
    entry.state = State::Unchecked;
}

void TerrainGrassBuilder::CancelAll() noexcept {
    for (Entry& entry : entries_) {
        CancelRequest(entry);
    }
}

usize TerrainGrassBuilder::RenderingCount() const noexcept {
    return CountState(State::Rendering);
}

TerrainGrassBuildSummary TerrainGrassBuilder::Finish() noexcept {
    TerrainGrassBuildSummary summary;
    if (IsEditing()) {
        CountRemaining(summary);
        return summary;
    }

    if (!ScanIfChanged()) {
        summary.isUnknown = true;
        RequestCollision();
        return summary;
    }

    isFinishing_ = true;
    // 숨긴 것이 그사이 보이게 됐을 수 있다. 한 번씩 다시 묻는다.
    for (Entry& entry : entries_) {
        entry.state = entry.state == State::Hidden ? State::Outdated : entry.state;
        entry.retryCount = 0;
    }

    RefreshBusy();
    if (const usize pending = PendingCount(); pending != 0) {
        const Text title(TerrainGrassBuildTitle);
        ProgressTaskDesc desc;
        desc.title = &title;
        desc.presentation = ProgressPresentation::Blocking;
        desc.cancel = ProgressCancel::UserCancellable;
        // hub를 켜지 않은 호스트(시험과 일부 명령)는 진행 표시 없이 한다.
        ProgressTaskHandle task;
        if (auto begun = ProgressHub::Get().Begin(desc)) {
            task = Move(begun.Value());
        }

        {
            auto binding = task.IsValid()
                               ? ProgressBinding::Bind(task.Id(), ProgressBindingRole::Primary)
                               : Result<ProgressBinding>::Failure(ErrorCode::NotReady);
            ProgressScope progress(static_cast<double>(pending));
            FinishRequests(progress, summary);
        }

        if (task.IsValid()) {
            (void)task.Finish(summary.isCancelled ? ProgressOutcome::Cancelled
                                                  : ProgressOutcome::Succeeded);
        }
    } else {
        // 그릴 수 없어도 낡은 수는 알 수 있다.
        CheckEntries(NumericLimits<usize>::Max());
    }

    if (summary.isCancelled && !summary.isUnknown) {
        // 견주지 못한 것을 낡았다고 세지 않게 마저 견준다. 그리지는 않는다.
        CheckEntries(NumericLimits<usize>::Max());
    }

    for (Entry& entry : entries_) {
        entry.retryCount = 0;
    }

    isFinishing_ = false;
    if (!summary.isUnknown) {
        CountRemaining(summary);
    }

    // 취소했거나 렌더러가 멈췄어도 그때까지 저장한 것은 충돌에 넣는다.
    RequestCollision();
    UpdatePending();
    return summary;
}

void TerrainGrassBuilder::FinishRequests(ProgressScope& progress,
                                         TerrainGrassBuildSummary& summary) noexcept {
    uint32 idleWaits = 0;
    uint64 loadingCount = renderer_->LoadingCount(world_);
    uint64 loadingChangedAt = platform::MonotonicNanoseconds();
    while (!progress.IsCancellationRequested()) {
        // 그리는 동안 장치를 잃을 수 있다.
        if (!CanRender() || idleWaits >= MaxGrassIdleWaits) {
            Log::Error(LogTerrainEditor,
                       "The renderer stopped before the grass maps were finished; {Count} of them "
                       "were being drawn",
                       static_cast<uint64>(RenderingCount()));
            isStalled_ = true;
            CancelAll();
            return;
        }

        // 장면을 진행하는 동안 머티리얼이나 지형이 바뀔 수 있다.
        if (!ScanIfChanged()) {
            summary.isUnknown = true;
            CancelAll();
            return;
        }

        RefreshBusy();
        // 한 Tick에 한 번씩만 시도하므로 돌 때마다 센다.
        ++tick_;
        CheckEntries(GrassKeysPerTick);
        StartRequests();
        if (RenderingCount() == 0) {
            bool isLeft = false;
            for (const Entry& entry : entries_) {
                const bool isWaiting =
                    entry.state == State::Unchecked || entry.state == State::Outdated;
                isLeft = isLeft || (isWaiting && !terrains_[entry.terrain].isBusy &&
                                    entry.retryCount < MaxGrassFinishRetries);
            }

            if (!isLeft) {
                return;
            }

            progress.Tick();
            continue;
        }

        const usize rendering = RenderingCount();
        renderer_->Wait(world_);
        const uint32 stored = TakeResults();
        const uint64 left = renderer_->LoadingCount(world_);
        const bool isIdle = RenderingCount() == rendering && left == 0;
        idleWaits = isIdle ? idleWaits + 1 : 0;
        summary.built += stored;
        if (stored == 0) {
            progress.Tick();
        } else {
            progress.EnterStep(static_cast<double>(stored));
        }

        if (stored == 0 && renderer_->IsPostponed(world_)) {
            Log::Warning(LogTerrainEditor,
                         "Saved assets have not reached the terrain yet; its grass maps are built "
                         "after the next editor update");
            CancelAll();
            return;
        }

        const uint64 now = platform::MonotonicNanoseconds();
        if (stored != 0 || left != loadingCount) {
            loadingCount = left;
            loadingChangedAt = now;
        } else if (left != 0 && now - loadingChangedAt >=
                                    loadingStallMilliseconds_ * NanosecondsPerMillisecond) {
            Log::Error(LogTerrainEditor,
                       "The grass maps were not finished: {Count} assets or shaders are still "
                       "loading and made no progress for {Milliseconds} ms",
                       left, loadingStallMilliseconds_);
            isStalled_ = true;
            CancelAll();
            return;
        }
    }

    CancelAll();
    summary.isCancelled = true;
}

void TerrainGrassBuilder::CountRemaining(TerrainGrassBuildSummary& summary) const noexcept {
    for (const Entry& entry : entries_) {
        if (IsRebuildLeft(entry)) {
            ++summary.notRebuilt;
        } else if (entry.state == State::Failed) {
            ++summary.failed;
        } else if (entry.state == State::Waiting) {
            ++summary.waiting;
        } else if (entry.state != State::Current) {
            ++summary.outdated;
        }
    }
}

void TerrainGrassBuilder::ProcessBeforeSave() noexcept {
    if (isSaveCancelled_ || isStalled_ || !CanRender()) {
        return;
    }

    const TerrainGrassBuildSummary summary = Finish();
    isSaveCancelled_ = summary.isCancelled;
    if (summary.outdated != 0 || summary.failed != 0) {
        WarnOutdated(summary);
    }
}

void TerrainGrassBuilder::WarnOutdated(const TerrainGrassBuildSummary& summary) noexcept {
    // 여러 레벨을 한 번에 저장할 때 같은 말을 되풀이하지 않는다.
    const uint32 count = summary.outdated + summary.failed;
    if (count == warnedCount_) {
        return;
    }

    warnedCount_ = count;
    char storage[GrassCellTextBytes];
    FixedStringBuilder cells{Span<char>(storage)};
    usize listed = 0;
    for (const Entry& entry : entries_) {
        if (entry.state == State::Current || entry.state == State::Waiting ||
            IsRebuildLeft(entry)) {
            continue;
        }

        if (listed == MaxGrassCellsInWarning) {
            (void)cells.TryAppend(", ...");
            break;
        }

        (void)cells.TryAppendFormat("{}({}, {})", listed == 0 ? "" : ", ", entry.cell.x,
                                    entry.cell.y);
        ++listed;
    }

    Log::Warning(LogTerrainEditor,
                 "{Count} terrain components are saved with outdated grass maps and the level "
                 "cannot be cooked until they are rebuilt: {Cells}",
                 count, cells.View());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
