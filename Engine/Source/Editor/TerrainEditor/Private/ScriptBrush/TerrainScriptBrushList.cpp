// 스크립트 brush 목록의 값(Docs/Design/Terrain 18.10.2절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "../Tools/TerrainToolTarget.h"
#include "TerrainScriptBrushLabel.h"
#include "TerrainScriptBrushList.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Object/EditorDisplayText.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Terrain/Brushes/TerrainBrush.generated.h>
#include <Terrain/Brushes/TerrainBrush.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/EditLayers/TerrainEditLayer.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainBrushStageStatus.h>
#include <TerrainEditor/TerrainEditorBrushes.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushBinding.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushOrder.h>
#include <World/World.h>

namespace rocks {

Result<void> TerrainScriptBrushList::Refresh() noexcept {
    entries_.Clear();
    layer_ = Guid{};
    layerKind_ = Text();
    acceptsBrushes_ = false;
    isLayerLocked_ = false;
    Result<void> read = target_.HasOwner() ? Read() : Result<void>::Success();
    if (!read) {
        entries_.Clear();
        Log::Error(LogTerrainEditor,
                   "The script brushes of terrain {Terrain} could not be read: {Error}",
                   target_.TerrainGuid(), ErrorCodeName(read.Error()));
    }

    return read;
}

const TerrainScriptBrushEntry* TerrainScriptBrushList::Find(ObjectHandle brush) const noexcept {
    const usize index = IndexOf(brush);
    return index < entries_.Size() ? &entries_[index] : nullptr;
}

usize TerrainScriptBrushList::IndexOf(ObjectHandle brush) const noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].brush == brush) {
            return index;
        }
    }

    return entries_.Size();
}

Result<void> TerrainScriptBrushList::Read() noexcept {
    if (auto read = ReadLayer(); !read || !acceptsBrushes_) {
        return read;
    }

    Array<ObjectHandle> brushes(TerrainAllocator());
    if (auto listed = TerrainScriptBrushOrder::List(target_.GetWorld(), target_.Info()->Owner(),
                                                    layer_, brushes);
        !listed) {
        return listed;
    }

    for (const ObjectHandle brush : brushes) {
        TerrainScriptBrushEntry entry;
        auto read = ReadEntry(brush, entry);
        if (read) {
            read = entries_.TryPushBack(Move(entry));
        }

        if (!read) {
            return read;
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainScriptBrushList::ReadLayer() noexcept {
    const ObjectHandle object = target_.EditLayerObject();
    if (object.IsNull()) {
        return Result<void>::Success();
    }

    World& world = target_.GetWorld();
    if (auto read = world.With<TerrainEditLayer>(object,
                                                 [&](TerrainEditLayer& value) noexcept {
                                                     layer_ = value.guid;
                                                     isLayerLocked_ = value.locked;
                                                     acceptsBrushes_ =
                                                         value.SupportsScriptBrushes();
                                                 });
        !read) {
        return Result<void>::Failure(read.Error());
    }

    auto type = world.Objects().AcquireType(world.Access(), object);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    auto name = TypeDisplayName(type.Value().Schema());
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    layerKind_ = Move(name.Value());
    return Result<void>::Success();
}

Result<void> TerrainScriptBrushList::ReadEntry(ObjectHandle brush,
                                               TerrainScriptBrushEntry& out) const noexcept {
    World& world = target_.GetWorld();
    out.brush = brush;
    if (auto named = ReadTerrainActorLabel(world, brush, out.label); !named) {
        return named;
    }

    bool affectsAnything = false;
    if (auto read = world.With<TerrainBrush>(brush,
                                             [&](TerrainBrush& value) noexcept {
                                                 out.isVisible = value.IsBrushVisible();
                                                 out.affectsHeight = value.AffectsHeight();
                                                 out.affectsWeights = value.AffectsWeights();
                                                 out.affectsVisibility = value.AffectsVisibility();
                                                 affectsAnything = value.AffectsAnything();
                                             });
        !read) {
        return Result<void>::Failure(read.Error());
    }

    return out.isVisible && affectsAnything ? ReadState(out) : Result<void>::Success();
}

Result<void> TerrainScriptBrushList::ReadState(TerrainScriptBrushEntry& entry) const noexcept {
    TerrainEditorMerge* const merge = target_.Merge();
    const TerrainBrushStageStatus status =
        merge != nullptr ? merge->Brushes().StatusOf(target_.TerrainGuid(), layer_)
                         : TerrainBrushStageStatus::Current;
    if (status == TerrainBrushStageStatus::Failed) {
        entry.state = TerrainScriptBrushState::Failed;
        if (merge->Brushes().TerrainError(target_.TerrainGuid()) != ErrorCode::None) {
            entry.reason = TerrainBrushFailureReason::State;
            return Result<void>::Success();
        }

        for (const TerrainBrushFailure& failure : merge->Brushes().Failures()) {
            if (failure.terrainGuid != target_.TerrainGuid() || failure.layer != layer_) {
                continue;
            }

            entry.reason = failure.reason;
            if (!failure.brush.IsNull() && failure.brush != entry.brush) {
                entry.state = TerrainScriptBrushState::Blocked;
            }
        }

        return Result<void>::Success();
    }

    if (status == TerrainBrushStageStatus::Updating) {
        entry.state = TerrainScriptBrushState::Updating;
        return Result<void>::Success();
    }

    auto problem = TerrainScriptBrushBinding::Check(target_.GetWorld(), entry.brush);
    if (!problem) {
        return Result<void>::Failure(problem.Error());
    }

    if (problem.Value() == TerrainScriptBrushProblem::PaintLayerMissing) {
        entry.state = TerrainScriptBrushState::PaintLayerMissing;
    }

    return Result<void>::Success();
}

Result<void>
TerrainScriptBrushList::ReadUnassigned(Array<TerrainScriptBrushChoice>& out) const noexcept {
    out.Clear();
    const TerrainWorldSubsystem* const subsystem = target_.Subsystem();
    if (subsystem == nullptr || !target_.HasOwner()) {
        return Result<void>::Success();
    }

    World& world = target_.GetWorld();
    auto level = world.GetActorLevel(target_.Info()->Owner());
    if (!level) {
        return Result<void>::Failure(level.Error());
    }

    for (const ObjectHandle brush : subsystem->Brushes()) {
        auto own = world.GetActorLevel(brush);
        if (!own) {
            return Result<void>::Failure(own.Error());
        }

        if (own.Value() != level.Value()) {
            continue;
        }

        // Check는 숨긴 brush가 붙지 않은 것을 문제로 보지 않는다.
        bool isUnbound = false;
        if (auto read = world.With<TerrainBrush>(brush,
                                                 [&](TerrainBrush& value) noexcept {
                                                     isUnbound = value.TerrainRef().IsNull() ||
                                                                 value.EditLayer() == Guid{};
                                                 });
            !read) {
            return Result<void>::Failure(read.Error());
        }

        auto problem = TerrainScriptBrushBinding::Check(world, brush);
        if (!problem) {
            return Result<void>::Failure(problem.Error());
        }

        if (!isUnbound && !IsTerrainScriptBrushBindingProblem(problem.Value())) {
            continue;
        }

        TerrainScriptBrushChoice choice;
        choice.brush = brush;
        auto kept = ReadTerrainActorLabel(world, brush, choice.label);
        if (kept) {
            kept = out.TryPushBack(Move(choice));
        }

        if (!kept) {
            return kept;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
