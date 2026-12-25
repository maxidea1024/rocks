// 새 지형 패치를 붙이고 잘못 붙은 패치를 고치기(Docs/Design/Terrain 15.7절, 15.8절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorLog.h"
#include "TerrainEditorModifiedProxies.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/Terrain.h>
#include <Terrain/Patches/TerrainPatchComponent.generated.h>
#include <Terrain/Patches/TerrainPatchComponent.h>
#include <Terrain/Render/TerrainConsoleSettings.h>
#include <Terrain/TerrainSettings.generated.h>
#include <Terrain/TerrainSettings.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainEditorChangeSink.h>
#include <TerrainEditor/TerrainEditorPatchBindings.h>
#include <TerrainTools/Patch/TerrainMissingPatches.h>
#include <TerrainTools/Patch/TerrainPatchBinding.h>
#include <TerrainTools/Patch/TerrainPatchPlacement.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr StringView FixPatchBindingsTitle("Fix Patch Bindings");

// 로그에 쓰는 소유 Actor의 이름이다. 읽지 못하면 비었다.
String PatchActorName(World& world, ObjectHandle patch) noexcept {
    String name(TerrainAllocator());
    if (!world.Objects().GetName(world.Access(), world.GetOwningActor(patch), name)) {
        name.Clear();
    }

    return name;
}

} // namespace

TerrainEditorPatchBindings::TerrainEditorPatchBindings(World& world,
                                                       editor::TransactionHistory& history) noexcept
    : world_(world), history_(history), fixSerial_(terrain::ConsoleFixPatchBindingsSerial()),
      forgetSerial_(terrain::ConsoleForgetMissingPatchesSerial()) {
}

const TerrainSettings&
TerrainEditorPatchBindings::Settings(const TerrainSettings& fallback) const noexcept {
    const config::ConfigContext* const context = world_.Settings();
    const auto* const settings =
        context != nullptr ? static_cast<const TerrainSettings*>(
                                 context->FindSettings(GeneratedType<TerrainSettings>::Id()))
                           : nullptr;
    return settings != nullptr ? *settings : fallback;
}

void TerrainEditorPatchBindings::PlaceCreated() noexcept {
    const auto* const subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr || subsystem->Patches().IsEmpty()) {
        return;
    }

    Array<ObjectHandle> created(TerrainAllocator());
    if (auto listed = history_.AppendCreated(created); !listed) {
        Log::Error(LogTerrainEditor,
                   "New terrain patches were not assigned to a terrain: the new objects could not "
                   "be listed: {Error}",
                   ErrorCodeName(listed.Error()));
        return;
    }

    if (created.IsEmpty()) {
        return;
    }

    TerrainEditorChangeSink sink(history_, world_);
    if (auto begun = sink.BeginOperation(); !begun) {
        return;
    }

    const TerrainSettings defaults(TerrainAllocator());
    // 실패는 까닭과 함께 이미 로그에 있다.
    (void)TerrainPatchPlacement::PlaceCreated(world_, created.View(), Settings(defaults), sink);
    sink.EndOperation();
}

void TerrainEditorPatchBindings::ForgetWaiting() noexcept {
    if (auto* const subsystem = world_.GetSubsystem<TerrainWorldSubsystem>()) {
        subsystem->ClearPatchesWantingLayer();
    }
}

void TerrainEditorPatchBindings::BindWaiting() noexcept {
    auto* const subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr || subsystem->PatchesWantingLayer().IsEmpty()) {
        return;
    }

    // 뒤이은 편집이 다시 바꾼 패치는 뺀다. 붙이는 동안 목록이 바뀌지 않게 옮겨 담는다.
    Array<ObjectHandle> waiting(TerrainAllocator());
    ErrorCode failure = ErrorCode::None;
    for (const ObjectHandle patch : subsystem->PatchesWantingLayer()) {
        bool isWaiting = false;
        (void)world_.With<TerrainPatchComponent>(
            patch, [&isWaiting](TerrainPatchComponent& component) noexcept {
                isWaiting = !component.TerrainRef().IsNull() && component.EditLayer() == Guid{};
            });
        // 지형이 풀리지 않으면(로드되지 않은 레벨) 다른 지형에 붙이지 않는다.
        auto terrain = isWaiting ? TerrainPatchBinding::FindTerrain(world_, patch)
                                 : Result<ObjectHandle>::Success(ObjectHandle{});
        if (!terrain) {
            Log::Warning(LogTerrainEditor,
                         "The terrain of the terrain patch of actor '{Actor}' could not be read: "
                         "{Error}",
                         PatchActorName(world_, patch).View(), ErrorCodeName(terrain.Error()));
            continue;
        }

        if (terrain.Value().IsNull()) {
            continue;
        }

        if (auto added = waiting.TryPushBack(patch); !added) {
            failure = added.Error();
            break;
        }
    }

    subsystem->ClearPatchesWantingLayer();
    if (failure != ErrorCode::None) {
        Log::Error(LogTerrainEditor,
                   "Terrain patches were not assigned to an edit layer of their new terrain: "
                   "{Error}",
                   ErrorCodeName(failure));
        return;
    }

    if (waiting.IsEmpty()) {
        return;
    }

    TerrainEditorChangeSink sink(history_, world_);
    if (auto begun = sink.BeginOperation(); !begun) {
        return;
    }

    const TerrainSettings defaults(TerrainAllocator());
    const TerrainSettings& settings = Settings(defaults);
    for (const ObjectHandle patch : waiting) {
        (void)Bind(patch, settings, sink);
    }

    sink.EndOperation();
}

bool TerrainEditorPatchBindings::Bind(ObjectHandle patch, const TerrainSettings& settings,
                                      TerrainChangeSink& sink) noexcept {
    auto bound = TerrainPatchBinding::Bind(world_, patch, settings, sink);
    if (bound) {
        return true;
    }

    const StringView reason =
        bound.Error() == ErrorCode::NotFound
            ? StringView("the level has no terrain")
            : (bound.Error() == ErrorCode::CapacityExceeded
                   ? StringView("the terrain has no patch edit layer and already has the "
                                "maximum number of edit layers")
                   : ErrorCodeName(bound.Error()));
    Log::Warning(LogTerrainEditor,
                 "The terrain patch of actor '{Actor}' could not be assigned to an edit layer: "
                 "{Reason}",
                 PatchActorName(world_, patch).View(), reason);
    return false;
}

Result<void> TerrainEditorPatchBindings::CollectProblems(Array<Problem>& out) noexcept {
    out.Clear();
    const auto* const subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return Result<void>::Success();
    }

    for (const ObjectHandle patch : subsystem->Patches()) {
        auto problem = TerrainPatchBinding::Check(world_, patch);
        if (!problem) {
            Log::Warning(LogTerrainEditor,
                         "The terrain patch of actor '{Actor}' could not be checked: {Error}",
                         PatchActorName(world_, patch).View(), ErrorCodeName(problem.Error()));
            continue;
        }

        if (problem.Value() == TerrainPatchProblem::None) {
            continue;
        }

        if (auto added = out.TryPushBack(Problem{patch, problem.Value()}); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void TerrainEditorPatchBindings::ReportProblems() noexcept {
    Array<Problem> problems(TerrainAllocator());
    if (auto listed = CollectProblems(problems); !listed) {
        Log::Error(LogTerrainEditor, "The terrain patches could not be checked: {Error}",
                   ErrorCodeName(listed.Error()));
        return;
    }

    for (const Problem& found : problems) {
        bool isKnown = false;
        for (const Problem& reported : reported_) {
            isKnown =
                isKnown || (reported.patch == found.patch && reported.problem == found.problem);
        }

        if (!isKnown && !IsTerrainPatchBindingProblem(found.problem)) {
            Log::Warning(LogTerrainEditor,
                         "The terrain patch of actor '{Actor}' is only partly applied: {Reason}. "
                         "Add the layer to the terrain or change the weight patch",
                         PatchActorName(world_, found.patch).View(),
                         TerrainPatchProblemReason(found.problem));
        } else if (!isKnown) {
            Log::Warning(
                LogTerrainEditor,
                "The terrain patch of actor '{Actor}' does nothing: {Reason}. Assign it in "
                "its settings or run terrain.fix_patch_bindings",
                PatchActorName(world_, found.patch).View(),
                TerrainPatchProblemReason(found.problem));
        }
    }

    // 고쳐진 문제가 다시 생기면 다시 알린다.
    reported_ = Move(problems);
}

uint64 TerrainEditorPatchBindings::BindingKey() const noexcept {
    const auto* const subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return 0;
    }

    uint64 key = MixHash(subsystem->PatchSerial());
    for (usize index = 0; index < subsystem->InfoCount(); ++index) {
        const ObjectHandle owner = subsystem->InfoAt(index).Owner();
        key = HashCombine(key, Hash<ObjectHandle>{}(owner));
        // 주인이 로드되지 않은 지형은 layer가 없다. layer의 GUID와 종류는 바뀌지 않는다.
        (void)world_.With<Terrain>(owner, [&key](Terrain& terrain) noexcept {
            for (usize layer = 0; layer < terrain.editLayers.Size(); ++layer) {
                key = HashCombine(key, Hash<ObjectHandle>{}(terrain.editLayers[layer]));
            }
        });
    }

    return key;
}

usize TerrainEditorPatchBindings::UnassignedCount() noexcept {
    const uint64 key = BindingKey();
    if (countedKey_ && *countedKey_ == key) {
        return unassigned_;
    }

    Array<Problem> problems(TerrainAllocator());
    if (auto listed = CollectProblems(problems); !listed) {
        // 다음에 다시 센다.
        return unassigned_;
    }

    unassigned_ = 0;
    for (const Problem& found : problems) {
        unassigned_ += IsTerrainPatchBindingProblem(found.problem) ? 1 : 0;
    }

    countedKey_ = key;
    return unassigned_;
}

usize TerrainEditorPatchBindings::ProblemCount() noexcept {
    Array<Problem> problems(TerrainAllocator());
    (void)CollectProblems(problems);
    return problems.Size();
}

Result<TerrainEditorPatchBindings::FixSummary> TerrainEditorPatchBindings::FixAll() noexcept {
    using FixResult = Result<FixSummary>;
    if (history_.IsOpen() || history_.OpenEditCount() > 0) {
        return FixResult::Failure(ErrorCode::Busy);
    }

    Array<Problem> problems(TerrainAllocator());
    if (auto listed = CollectProblems(problems); !listed) {
        return FixResult::Failure(listed.Error());
    }

    for (usize index = problems.Size(); index > 0; --index) {
        if (!IsTerrainPatchBindingProblem(problems[index - 1].problem)) {
            (void)problems.TryRemoveAt(index - 1, 1);
        }
    }

    FixSummary summary;
    if (problems.IsEmpty()) {
        Log::Info(LogTerrainEditor, "Every terrain patch is assigned to a terrain");
        return FixResult::Success(summary);
    }

    const TerrainSettings defaults(TerrainAllocator());
    const TerrainSettings& settings = Settings(defaults);
    editor::TransactionScope scope(history_, FixPatchBindingsTitle);
    TerrainEditorChangeSink sink(history_, world_);
    if (auto begun = sink.BeginOperation(); !begun) {
        return FixResult::Failure(begun.Error());
    }

    for (const Problem& found : problems) {
        const bool isFixed = Bind(found.patch, settings, sink);
        summary.fixed += isFixed ? 1 : 0;
        summary.failed += isFixed ? 0 : 1;
    }

    sink.EndOperation();
    Log::Info(LogTerrainEditor, "Fixed {Fixed} of {Count} terrain patches", summary.fixed,
              problems.Size());
    return FixResult::Success(summary);
}

Result<usize> TerrainEditorPatchBindings::ForgetMissing() noexcept {
    using ForgetResult = Result<usize>;
    auto* const subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return ForgetResult::Success(0);
    }

    auto scope = history_.BeginUnrecorded();
    if (!scope) {
        return ForgetResult::Failure(scope.Error());
    }

    usize total = 0;
    ErrorCode first = ErrorCode::None;
    for (usize index = 0; index < subsystem->InfoCount(); ++index) {
        const Guid terrainGuid = subsystem->InfoAt(index).TerrainGuid();
        auto forgotten = ForgetMissingTerrainPatches(world_, terrainGuid);
        if (forgotten) {
            total += forgotten.Value();
            continue;
        }

        Log::Error(LogTerrainEditor,
                   "The records of terrain patches that are not loaded could not be removed from "
                   "terrain {Terrain}: {Error}",
                   terrainGuid, ErrorCodeName(forgotten.Error()));
        first = first == ErrorCode::None ? forgotten.Error() : first;
    }

    // undo가 없으므로 표시하지 않으면 저장할 것이 없는 레벨로 보여 지운 것이 사라진다.
    MarkModifiedTerrainProxies(world_, history_);
    Log::Info(LogTerrainEditor,
              "Removed {Count} record(s) of terrain patches in levels that are not loaded", total);
    return first == ErrorCode::None ? ForgetResult::Success(total) : ForgetResult::Failure(first);
}

void TerrainEditorPatchBindings::RunCommands() noexcept {
    const uint32 fixes = terrain::ConsoleFixPatchBindingsSerial();
    const uint32 forgets = terrain::ConsoleForgetMissingPatchesSerial();
    if ((fixes == fixSerial_ && forgets == forgetSerial_) || history_.IsOpen() ||
        history_.OpenEditCount() > 0) {
        return;
    }

    if (fixes != fixSerial_) {
        fixSerial_ = fixes;
        if (auto fixed = FixAll(); !fixed) {
            Log::Error(LogTerrainEditor, "terrain.fix_patch_bindings failed: {Error}",
                       ErrorCodeName(fixed.Error()));
        }
    }

    if (forgets != forgetSerial_) {
        forgetSerial_ = forgets;
        if (auto forgotten = ForgetMissing(); !forgotten) {
            Log::Error(LogTerrainEditor, "terrain.forget_missing_patches failed: {Error}",
                       ErrorCodeName(forgotten.Error()));
        }
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
