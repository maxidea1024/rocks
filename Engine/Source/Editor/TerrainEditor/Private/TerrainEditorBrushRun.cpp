// 스크립트 brush의 단 하나를 돌려 결과를 넣는 일(Docs/Design/Terrain 18.6절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorLog.h"
#include "TerrainEditorModifiedProxies.h"
#include "TerrainEditorObjectName.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/EditorScriptScope.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Clock.h>
#include <Terrain/Brushes/TerrainBrush.generated.h>
#include <Terrain/Brushes/TerrainBrush.h>
#include <Terrain/Brushes/TerrainBrushLayer.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainBrushRenderer.h>
#include <TerrainEditor/TerrainEditorBrushes.h>
#include <TerrainTools/ScriptBrush/TerrainBrushRunTarget.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStage.h>
#include <World/World.h>

namespace rocks {

namespace {

// 장치를 잃어 버린 묶음을 이만큼 잇달아 다시 하면 새 연결을 기다린다.
constexpr uint32 BrushRunMaxLostGroups = 3;

constexpr uint64 BrushRunMicrosecond = 1'000;

constexpr TerrainMergeKind BrushRunBothKinds =
    TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap;

bool IsSameBrushArea(const TerrainBrushArea& left, const TerrainBrushArea& right) noexcept {
    return left.sizeX == right.sizeX && left.sizeY == right.sizeY &&
           left.toWorld.rotation == right.toWorld.rotation &&
           left.toWorld.translation == right.toWorld.translation &&
           left.toWorld.scale == right.toWorld.scale;
}

bool HasSameBrushes(Span<const ObjectHandle> left, Span<const ObjectHandle> right) noexcept {
    bool isSame = left.Size() == right.Size();
    for (usize index = 0; isSame && index < left.Size(); ++index) {
        isSame = left[index] == right[index];
    }

    return isSame;
}

// kinds의 상태가 모두 같은지다.
bool IsSameBrushState(const TerrainBrushStageState& left, const TerrainBrushStageState& right,
                      TerrainMergeKind kinds) noexcept {
    return (!HasTerrainMergeKind(kinds, TerrainMergeKind::Heightmap) ||
            left.heights == right.heights) &&
           (!HasTerrainMergeKind(kinds, TerrainMergeKind::Weightmap) ||
            left.weights == right.weights);
}

} // namespace

void TerrainEditorBrushes::Start() noexcept {
    usize memberIndex = 0;
    usize stageIndex = 0;
    if (!Pick(memberIndex, stageIndex)) {
        return;
    }

    next_ = memberIndex + 1;
    Member& member = members_[memberIndex];
    Stage& stage = member.stages[stageIndex];
    const TerrainBrushStage& source = member.states.Stages()[stageIndex];
    const TerrainBrushStageState before = member.states.States()[stageIndex];
    TerrainBrushFailure failure;
    failure.terrainGuid = member.terrainGuid;
    failure.layer = stage.layer;
    failure.brush = source.brushes.Size() == 1 ? source.brushes[0] : ObjectHandle{};
    const uint64 madeAt = platform::MonotonicNanoseconds();
    auto made = TerrainBrushStageRun::Make(world_, member.terrainGuid, source,
                                           stage.isRequested ? BrushRunBothKinds : stage.stale,
                                           paintLayers_);
    if (!made) {
        // 아래 layer의 패치가 읽는 텍스처를 기다린다.
        if (made.Error() == ErrorCode::NotReady) {
            HoldStage(member.terrainGuid, stage.layer, Hold::Input, before);
            return;
        }

        failure.error = made.Error();
        Fail(failure, before, Hold::Input);
        return;
    }

    run_ = Run{};
    run_.work = Move(made.Value());
    run_.isRequested = stage.isRequested;
    run_.onlyBrush = failure.brush;
    if (auto kept = run_.brushes.TryAppend(source.brushes.View()); !kept) {
        run_ = Run{};
        failure.error = kept.Error();
        Fail(failure, before);
        return;
    }

    stage.isRequested = false;
    const uint64 drawnAt = platform::MonotonicNanoseconds();
    run_.times.prepare = drawnAt - madeAt;
    const bool isDrawn = DrawAll(failure);
    run_.times.record = platform::MonotonicNanoseconds() - drawnAt - run_.times.input;
    // brush가 스스로 바꾼 값은 다음 판정의 기준이 된다.
    world_.FlushDeferredEditEffects();
    MarkServed(source.brushes.View());
    const auto* const subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* const info =
        subsystem != nullptr ? subsystem->FindInfo(failure.terrainGuid) : nullptr;
    auto after = info != nullptr ? ReadTerrainBrushStageState(world_, *info, source, code_)
                                 : Result<TerrainBrushStageState>::Failure(ErrorCode::NotFound);
    if (isDrawn && after) {
        // brush가 이번에 그리지 않은 종류의 상태까지 바꿨으면 둘을 함께 다시 그린다. 따로 그리면 한
        // 종류의 결과가 다른 종류를 번갈아 낡게 해 끝나지 않는다.
        const TerrainMergeKind others = static_cast<TerrainMergeKind>(
            static_cast<uint8>(BrushRunBothKinds) & ~static_cast<uint8>(run_.work.Kinds()));
        Stage* const drawn = FindStage(member, failure.layer);
        if (drawn != nullptr && !IsSameBrushState(before, after.Value(), others)) {
            drawn->isRequested = true;
        }

        run_.state = after.Value();
        run_.phase = Phase::Drawing;
        run_.startedAt = platform::MonotonicNanoseconds();
        return;
    }

    renderer_->CancelGroup(run_.group);
    const bool isLost =
        !isDrawn && failure.error == ErrorCode::Unsupported && !renderer_->IsReady();
    DropRun(isLost);
    if (isLost) {
        return;
    }

    if (isDrawn) {
        failure.reason = TerrainBrushFailureReason::Input;
        failure.error = after.Error();
    }

    Fail(failure, after ? after.Value() : before);
}

bool TerrainEditorBrushes::DrawAll(TerrainBrushFailure& failure) noexcept {
    failure.reason = TerrainBrushFailureReason::Target;
    for (const TerrainBrushRunTarget& target : run_.work.Targets()) {
        if (auto made = EnsureTargets(target.kind, run_.work.Area()); !made) {
            failure.error = made.Error();
            return false;
        }
    }

    failure.reason = TerrainBrushFailureReason::Draw;
    auto group = renderer_->BeginGroup();
    if (!group) {
        failure.error = group.Error();
        return false;
    }

    run_.group = group.Value();
    for (usize target = 0; target < run_.work.Targets().Size(); ++target) {
        if (!DrawTarget(target, failure)) {
            return false;
        }
    }

    const uint64 number = run_.group;
    auto done = TerrainBrushDrawDone::TryCreate(
        TerrainAllocator(),
        [this, number](Result<void> result) noexcept { HandleDrawn(number, Move(result)); });
    if (!done) {
        failure.error = done.Error();
        return false;
    }

    if (auto ended = renderer_->EndGroup(Move(done.Value())); !ended) {
        failure.error = ended.Error();
        return false;
    }

    return true;
}

bool TerrainEditorBrushes::DrawTarget(usize target, TerrainBrushFailure& failure) noexcept {
    const TerrainBrushRunTarget& item = run_.work.Targets()[target];
    Targets& pair = TargetsOf(item.kind);
    failure.reason = TerrainBrushFailureReason::Input;
    const uint64 filledAt = platform::MonotonicNanoseconds();
    auto pixels = render::RenderBlob::TryAllocate(TerrainAllocator(), run_.work.ImageBytes(target));
    auto filled = pixels ? run_.work.FillInput(target, pixels.Value().MutableView())
                         : Result<void>::Failure(pixels.Error());
    run_.times.input += platform::MonotonicNanoseconds() - filledAt;
    if (!filled) {
        failure.error = filled.Error();
        return false;
    }

    failure.reason = TerrainBrushFailureReason::Draw;
    if (auto uploaded = renderer_->Upload(pair.first, pair.sizeX, pair.sizeY, Move(pixels.Value()));
        !uploaded) {
        failure.error = uploaded.Error();
        return false;
    }

    for (const ObjectHandle brush : item.brushes) {
        // brush가 그리지 않은 자리에는 앞의 값이 남는다.
        if (auto copied = renderer_->Copy(pair.second, pair.first); !copied) {
            failure.error = copied.Error();
            return false;
        }

        renderer_->Protect(pair.first);
        const ErrorCode called = CallBrush(brush, target, pair.first, pair.second);
        renderer_->Protect(RenderTargetRef{});
        const ErrorCode drawn = renderer_->GroupError();
        if (called != ErrorCode::None || drawn != ErrorCode::None) {
            failure.brush = brush;
            failure.reason = called != ErrorCode::None ? TerrainBrushFailureReason::Script
                                                       : TerrainBrushFailureReason::Draw;
            failure.error = called != ErrorCode::None ? called : drawn;
            return false;
        }

        const RenderTargetRef result = pair.second;
        pair.second = pair.first;
        pair.first = result;
    }

    auto read = renderer_->Read(pair.first);
    auto kept = read ? run_.reads.TryPushBack(read.Value()) : Result<void>::Failure(read.Error());
    if (!kept) {
        failure.error = kept.Error();
        return false;
    }

    return true;
}

ErrorCode TerrainEditorBrushes::CallBrush(ObjectHandle brush, usize target,
                                          const RenderTargetRef& input,
                                          const RenderTargetRef& output) noexcept {
    const TerrainBrushRunTarget& item = run_.work.Targets()[target];
    TerrainBrushLayer layer(TerrainAllocator());
    layer.area = run_.work.Area();
    layer.target = item.kind;
    if (auto named = layer.layerName.TryAssign(item.layerName.View()); !named) {
        return named.Error();
    }

    auto record = FindOrAddBrush(brush);
    if (!record) {
        return record.Error();
    }

    const bool initializes =
        !record.Value()->isInitialized || !IsSameBrushArea(record.Value()->area, layer.area);
    ErrorCode error = ErrorCode::None;
    EditorScriptScope scripts(world_.Objects());
    auto called = world_.With<TerrainBrush>(brush, [&](TerrainBrush& value) noexcept {
        if (initializes) {
            if (auto initialized = value.CallInitialize(layer.area); !initialized) {
                error = initialized.Error();
                return;
            }
        }

        if (auto rendered = value.CallRenderLayer(layer, input, output); !rendered) {
            error = rendered.Error();
        }
    });
    if (!called) {
        return called.Error();
    }

    if (error == ErrorCode::None) {
        record.Value()->isInitialized = true;
        record.Value()->area = layer.area;
    }

    return error;
}

Result<void> TerrainEditorBrushes::EnsureTargets(TerrainBrushTarget kind,
                                                 const TerrainBrushArea& area) noexcept {
    Targets& pair = TargetsOf(kind);
    if (!pair.second.IsNull() && pair.sizeX == area.sizeX && pair.sizeY == area.sizeY) {
        return Result<void>::Success();
    }

    if (!pair.first.IsNull()) {
        renderer_->Release(pair.first);
    }

    if (!pair.second.IsNull()) {
        renderer_->Release(pair.second);
    }

    pair = Targets{};
    auto first = renderer_->Create(kind, area.sizeX, area.sizeY);
    if (!first) {
        return Result<void>::Failure(first.Error());
    }

    pair.first = first.Value();
    auto second = renderer_->Create(kind, area.sizeX, area.sizeY);
    if (!second) {
        return Result<void>::Failure(second.Error());
    }

    pair.second = second.Value();
    pair.sizeX = area.sizeX;
    pair.sizeY = area.sizeY;
    return Result<void>::Success();
}

void TerrainEditorBrushes::ReleaseTargets() noexcept {
    Targets* const pairs[] = {&heights_, &weights_};
    for (Targets* const pair : pairs) {
        if (renderer_ != nullptr && !pair->first.IsNull()) {
            renderer_->Release(pair->first);
        }

        if (renderer_ != nullptr && !pair->second.IsNull()) {
            renderer_->Release(pair->second);
        }

        *pair = Targets{};
    }
}

void TerrainEditorBrushes::HandleDrawn(uint64 group, Result<void> result) noexcept {
    if (run_.phase != Phase::Drawing || run_.group != group) {
        return;
    }

    // 결과는 편집할 수 있는 때(Advance)에 넣는다.
    run_.phase = Phase::Drawn;
    run_.times.draw = platform::MonotonicNanoseconds() - run_.startedAt;
    run_.group = 0;
    run_.error = result ? ErrorCode::None : result.Error();
    for (const uint64 read : run_.reads) {
        if (run_.error != ErrorCode::None) {
            return;
        }

        auto image = renderer_->TakeRead(read);
        auto kept = image ? run_.images.TryPushBack(Move(image.Value()))
                          : Result<void>::Failure(image.Error());
        run_.error = kept ? ErrorCode::None : kept.Error();
    }
}

bool TerrainEditorBrushes::Finish() noexcept {
    // 구간을 열 수 없으면 다음 프레임에 다시 한다.
    auto scope = history_.BeginUnrecorded();
    if (!scope) {
        return false;
    }

    const Guid terrainGuid = run_.work.TerrainGuid();
    const Guid layer = run_.work.Layer();
    Member* const member = FindMember(terrainGuid);
    Stage* const stage = member != nullptr ? FindStage(*member, layer) : nullptr;
    // 도는 동안 brush가 더해지거나 없어졌거나 순서가 바뀌었으면 버린다.
    if (stage == nullptr || member->failure != ErrorCode::None ||
        !HasSameBrushes(member->states.Stages()[member->states.IndexOf(layer)].brushes.View(),
                        run_.brushes.View())) {
        DropRun(true);
        return false;
    }

    // 도는 동안 바뀐 brush의 결과도 넣는다. 버리면 EditorTick에서 프레임마다 바뀌는 brush의 결과가
    // 영영 들어가지 않는다. 행에는 부른 때의 상태가 남아 낡은 채이므로 다음에 다시 돈다.
    const bool isCurrent = IsSameBrushState(member->states.States()[member->states.IndexOf(layer)],
                                            run_.state, run_.work.Kinds());

    if (run_.error == ErrorCode::Cancelled || run_.error == ErrorCode::Destroyed) {
        if (++lostGroups_ > BrushRunMaxLostGroups) {
            lostGroups_ = 0;
            HoldStage(terrainGuid, layer, Hold::Device, run_.state);
        }

        DropRun(true);
        return false;
    }

    lostGroups_ = 0;
    const uint64 storedAt = platform::MonotonicNanoseconds();
    TerrainBrushFailure failure;
    failure.terrainGuid = terrainGuid;
    failure.layer = layer;
    failure.brush = run_.onlyBrush;
    failure.reason = TerrainBrushFailureReason::Draw;
    failure.error = run_.error;
    for (usize target = 0; failure.error == ErrorCode::None && target < run_.work.Targets().Size();
         ++target) {
        if (auto taken = run_.work.TakeOutput(target, run_.images[target].View()); !taken) {
            failure.error = taken.Error();
            failure.reason = taken.Error() == ErrorCode::CorruptData
                                 ? TerrainBrushFailureReason::Value
                                 : TerrainBrushFailureReason::Draw;
        }
    }

    const TerrainBrushStageState state = run_.state;
    if (failure.error != ErrorCode::None) {
        DropRun(false);
        Fail(failure, state);
        return false;
    }

    auto stored = run_.work.Store(world_, state);
    const TerrainMergeKind kinds = run_.work.Kinds();
    TerrainBrushRunTimes times = run_.times;
    times.terrainGuid = terrainGuid;
    times.layer = layer;
    times.sizeX = run_.work.Area().sizeX;
    times.sizeY = run_.work.Area().sizeY;
    times.targets = static_cast<uint32>(run_.work.Targets().Size());
    times.store = platform::MonotonicNanoseconds() - storedAt;
    DropRun(false);
    MarkModifiedTerrainProxies(world_, history_);
    if (!stored) {
        failure.reason = TerrainBrushFailureReason::Store;
        failure.error = stored.Error();
        Fail(failure, state);
        // 앞의 component는 이미 적혔다.
        return true;
    }

    if (isCurrent) {
        stage->stale = static_cast<TerrainMergeKind>(static_cast<uint8>(stage->stale) &
                                                     ~static_cast<uint8>(kinds));
    }

    stage->hold = Hold::None;
    stage->toldError = ErrorCode::None;
    ClearFailure(terrainGuid, layer);
    lastRun_ = times;
    Log::Debug(LogTerrainEditor,
               "Applied the script brushes of terrain {Terrain}, edit layer {Layer} "
               "({Width} x {Height}, {Targets} targets) in microseconds: prepare {Prepare}, input "
               "{Input}, record {Record}, draw {Draw}, store {Store}",
               terrainGuid, layer, times.sizeX, times.sizeY, times.targets,
               times.prepare / BrushRunMicrosecond, times.input / BrushRunMicrosecond,
               times.record / BrushRunMicrosecond, times.draw / BrushRunMicrosecond,
               times.store / BrushRunMicrosecond);
    if (isCurrent) {
        return stored.Value() > 0;
    }

    // 넣은 결과가 이미 낡았다. 다음 프레임의 견주기 전에 저장해도 낡은 것으로 남게 지금 적는다.
    member->hasRows = false;
    return CheckRows(*member) || stored.Value() > 0;
}

void TerrainEditorBrushes::DropRun(bool keepsRequest) noexcept {
    if (keepsRequest && run_.isRequested) {
        Member* const member = FindMember(run_.work.TerrainGuid());
        if (Stage* const stage =
                member != nullptr ? FindStage(*member, run_.work.Layer()) : nullptr) {
            stage->isRequested = true;
        }
    }

    run_ = Run{};
}

void TerrainEditorBrushes::HoldStage(const Guid& terrainGuid, const Guid& layer, Hold hold,
                                     const TerrainBrushStageState& state) noexcept {
    Member* const member = FindMember(terrainGuid);
    Stage* const stage = member != nullptr ? FindStage(*member, layer) : nullptr;
    if (stage == nullptr) {
        return;
    }

    stage->hold = hold;
    stage->holdState = state;
    stage->holdSerial = HoldSerial(hold);
}

void TerrainEditorBrushes::Fail(const TerrainBrushFailure& failure,
                                const TerrainBrushStageState& state, Hold hold) noexcept {
    Member* const member = FindMember(failure.terrainGuid);
    Stage* const stage = member != nullptr ? FindStage(*member, failure.layer) : nullptr;
    const bool isKnown = stage != nullptr && stage->toldError == failure.error &&
                         stage->toldReason == failure.reason && stage->toldBrush == failure.brush;
    HoldStage(failure.terrainGuid, failure.layer, hold, state);
    if (stage != nullptr) {
        stage->toldBrush = failure.brush;
        stage->toldReason = failure.reason;
        stage->toldError = failure.error;
    }

    // 같은 실패를 되풀이하는 동안 화면은 그대로다.
    if (!isKnown || FindFailure(failure.terrainGuid, failure.layer) == nullptr) {
        ClearFailure(failure.terrainGuid, failure.layer);
        ++statusSerial_;
        if (auto added = failures_.TryPushBack(failure); !added) {
            Log::Error(LogTerrainEditor, "A terrain brush problem could not be kept: {Error}",
                       ErrorCodeName(added.Error()));
        }
    }

    if (isKnown) {
        return;
    }

    if (failure.brush != ObjectHandle{}) {
        Log::Warning(LogTerrainEditor,
                     "The terrain brush '{Brush}' could not be applied: {Reason}: {Error}. Its "
                     "last good result stays in the terrain",
                     TerrainEditorObjectName(world_, failure.brush).View(),
                     TerrainBrushFailureText(failure.reason), ErrorCodeName(failure.error));
    } else {
        Log::Warning(LogTerrainEditor,
                     "The script brushes of terrain {Terrain}, edit layer {Layer} could not be "
                     "applied: {Reason}: {Error}. Their last good result stays in the terrain",
                     failure.terrainGuid, failure.layer, TerrainBrushFailureText(failure.reason),
                     ErrorCodeName(failure.error));
    }
}

const TerrainBrushFailure* TerrainEditorBrushes::FindFailure(const Guid& terrainGuid,
                                                             const Guid& layer) const noexcept {
    for (const TerrainBrushFailure& failure : failures_) {
        if (failure.terrainGuid == terrainGuid && failure.layer == layer) {
            return &failure;
        }
    }

    return nullptr;
}

void TerrainEditorBrushes::ClearFailure(const Guid& terrainGuid, const Guid& layer) noexcept {
    for (usize index = failures_.Size(); index > 0; --index) {
        const TerrainBrushFailure& failure = failures_[index - 1];
        if (failure.terrainGuid == terrainGuid && failure.layer == layer) {
            (void)failures_.TryRemoveAt(index - 1);
            ++statusSerial_;
        }
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
