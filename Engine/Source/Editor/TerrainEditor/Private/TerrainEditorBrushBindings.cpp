// 편집 World의 스크립트 brush 붙이기와 알림(Docs/Design/Terrain 18.9절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorBindingKey.h"
#include "TerrainEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Text/String.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainEditorBrushBindings.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushBinding.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushPlacement.h>
#include <World/World.h>

namespace rocks {

namespace {

String BrushActorName(World& world, ObjectHandle brush) noexcept {
    String name(TerrainAllocator());
    if (!world.Objects().GetName(world.Access(), brush, name)) {
        name.Clear();
    }

    return name;
}

} // namespace

void TerrainEditorBrushBindings::PlaceCreated() noexcept {
    const auto* const subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr || subsystem->Brushes().IsEmpty()) {
        return;
    }

    Array<ObjectHandle> created(TerrainAllocator());
    if (auto listed = history_.AppendCreated(created); !listed) {
        Log::Error(LogTerrainEditor,
                   "New terrain brushes were not assigned to an edit layer: the new objects could "
                   "not be listed: {Error}",
                   ErrorCodeName(listed.Error()));
        return;
    }

    if (created.IsEmpty()) {
        return;
    }

    const TerrainScriptBrushPlace place =
        source_.IsBound() ? source_.Execute() : TerrainScriptBrushPlace{};
    // 실패는 까닭과 함께 이미 로그에 있다.
    (void)TerrainScriptBrushPlacement::PlaceCreated(world_, created.View(), place);
}

Result<void> TerrainEditorBrushBindings::CollectProblems(Array<Problem>& out) noexcept {
    const auto* const subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return Result<void>::Success();
    }

    for (const ObjectHandle brush : subsystem->Brushes()) {
        auto problem = TerrainScriptBrushBinding::Check(world_, brush);
        if (!problem) {
            Log::Warning(LogTerrainEditor,
                         "The terrain brush '{Brush}' could not be checked: "
                         "{Error}",
                         BrushActorName(world_, brush).View(), ErrorCodeName(problem.Error()));
            continue;
        }

        if (problem.Value() == TerrainScriptBrushProblem::None) {
            continue;
        }

        if (auto added = out.TryPushBack(Problem{brush, problem.Value()}); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

usize TerrainEditorBrushBindings::UnassignedCount() noexcept {
    const auto* const subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    const uint64 key =
        TerrainEditorBindingKey(world_, subsystem != nullptr ? subsystem->BrushSerial() : 0);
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
        unassigned_ += IsTerrainScriptBrushBindingProblem(found.problem) ? 1 : 0;
    }

    countedKey_ = key;
    return unassigned_;
}

void TerrainEditorBrushBindings::ReportProblems() noexcept {
    Array<Problem> problems(TerrainAllocator());
    if (auto listed = CollectProblems(problems); !listed) {
        Log::Error(LogTerrainEditor, "The terrain brushes could not be checked: {Error}",
                   ErrorCodeName(listed.Error()));
        return;
    }

    for (const Problem& found : problems) {
        bool isKnown = false;
        for (const Problem& reported : reported_) {
            isKnown =
                isKnown || (reported.brush == found.brush && reported.problem == found.problem);
        }

        if (!isKnown && !IsTerrainScriptBrushBindingProblem(found.problem)) {
            Log::Warning(LogTerrainEditor,
                         "The terrain brush '{Brush}' is only partly applied: {Reason}. Add the "
                         "layer to the terrain or change Affected Layers",
                         BrushActorName(world_, found.brush).View(),
                         TerrainScriptBrushProblemReason(found.problem));
        } else if (!isKnown) {
            Log::Warning(LogTerrainEditor,
                         "The terrain brush '{Brush}' does nothing: {Reason}. Assign it in its "
                         "settings",
                         BrushActorName(world_, found.brush).View(),
                         TerrainScriptBrushProblemReason(found.problem));
        }
    }

    // 고쳐진 문제가 다시 생기면 다시 알린다.
    reported_ = Move(problems);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
