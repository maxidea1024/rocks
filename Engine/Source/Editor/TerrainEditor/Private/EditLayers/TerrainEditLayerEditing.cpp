// edit layer 목록을 바꾸는 명령(Docs/Design/Terrain 8.11.2절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/TerrainEditText.h"
#include "../Mode/TerrainLayerBlock.h"
#include "../Tools/TerrainToolPreferences.h"
#include "../Tools/TerrainToolTarget.h"
#include "../TerrainEditorLog.h"
#include "TerrainEditLayerEditing.h"
#include "TerrainEditLayerList.h"
#include "TerrainEditLayerText.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Interval.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Object/EditorDisplayText.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/EditLayers/TerrainEditLayer.h>
#include <Terrain/EditLayers/TerrainStandardLayer.generated.h>
#include <Terrain/EditLayers/TerrainStandardLayer.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainEditor/TerrainEditorPaintLayers.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>
#include <TerrainTools/World/TerrainEditLayerClearTargets.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr StringView EditLayerCreateTitle("Create Layer");
constexpr StringView EditLayerDeleteTitle("Delete Layer");
constexpr StringView EditLayerReorderTitle("Reorder Layer");
constexpr StringView EditLayerRenameTitle("Rename Edit Layer");
constexpr StringView EditLayerShowTitle("Set Layer Visibility");
constexpr StringView EditLayerLockTitle("Set Layer Locked");
constexpr StringView EditLayerAlphaTitle("Set Layer Alpha");
constexpr StringView EditLayerShowOnlyTitle("Show Only Selected Layer");
constexpr StringView EditLayerShowAllTitle("Show All Layers");
constexpr StringView EditLayerCollapseTitle("Collapse Layer");
constexpr StringView EditLayerCollapseAllTitle("Collapse All Layers");

TerrainEditLayerClearTargets EditLayerClearTargets(TerrainToolTargetType type) noexcept {
    switch (type) {
    case TerrainToolTargetType::Heightmap:
        return TerrainEditLayerClearTargets::Heightmap;
    case TerrainToolTargetType::Weightmap:
        return TerrainEditLayerClearTargets::Weightmap;
    case TerrainToolTargetType::Visibility:
        break;
    }

    return TerrainEditLayerClearTargets::Visibility;
}

// undo 메뉴에 보이는 이름이다.
StringView EditLayerClearTitle(TerrainToolTargetType type) noexcept {
    switch (type) {
    case TerrainToolTargetType::Heightmap:
        return "Clear Edit Layer Heightmap Data";
    case TerrainToolTargetType::Weightmap:
        return "Clear Edit Layer Weightmap Data";
    case TerrainToolTargetType::Visibility:
        break;
    }

    return "Clear Edit Layer Visibility Data";
}

// 목록에서 layer의 자리다. 맨 아래가 0이다(Terrain::editLayers의 번호).
Optional<usize> EditLayerIndex(const TerrainEditLayerList& list, const Guid& layer) noexcept {
    const Span<const TerrainEditLayerEntry> entries = list.Entries();
    for (usize index = 0; index < entries.Size(); ++index) {
        if (entries[index].layer == layer) {
            return entries.Size() - 1 - index;
        }
    }

    return {};
}

Guid EditLayerGuid(const TerrainEditLayerEntry* entry) noexcept {
    return entry != nullptr ? entry->layer : Guid{};
}

// 값이 없는 조작이 됐으면 바뀐 것이다.
Result<bool> EditLayerDone(const Result<void>& done) noexcept {
    return done ? Result<bool>::Success(true) : Result<bool>::Failure(done.Error());
}

} // namespace

TerrainEditLayerEditing::TerrainEditLayerEditing(TerrainToolTarget& target,
                                                 const TerrainToolPreferences& preferences,
                                                 TerrainEditorWorldService& service,
                                                 editor::EditorLevelSession& levels,
                                                 Queries&& queries,
                                                 TerrainEditRunner::Calls&& calls) noexcept
    : target_(target), preferences_(preferences), service_(service), queries_(Move(queries)),
      runner_(target, {.failed = &TerrainEditLayerFailedText, .busy = &TerrainEditLayerBusyText},
              Move(calls)),
      alphaDrag_(levels), defaults_(TerrainAllocator()) {
}

// --- 할 수 있는지

TerrainEditLayerCheck TerrainEditLayerEditing::Check(TerrainEditLayerAction action,
                                                     const Guid& layer) const noexcept {
    if (const TerrainEditBlock block = queries_.block.Execute(); block != TerrainEditBlock::None) {
        return {.isAllowed = false, .toolTip = TerrainEditBlockText(block)};
    }

    if (!target_.HasOwner()) {
        return {.isAllowed = false,
                .toolTip =
                    TerrainEditBlockText(target_.Info() != nullptr ? TerrainEditBlock::NoOwner
                                                                   : TerrainEditBlock::NoTerrain)};
    }

    const auto refusal = Refusal(action, layer);
    if (!refusal) {
        return {.isAllowed = false, .toolTip = TerrainEditLayerFailedText()};
    }

    if (action == TerrainEditLayerAction::Clear &&
        refusal.Value() != TerrainEditLayerRefusal::None) {
        return {.isAllowed = false,
                .toolTip = TerrainEditBlockText(TerrainLayerBlockOf(refusal.Value()))};
    }

    TerrainEditLayerList list(target_);
    Read(list);
    const TerrainEditLayerEntry* entry = list.Find(layer);
    if (refusal.Value() != TerrainEditLayerRefusal::None) {
        const bool isWhole = action == TerrainEditLayerAction::Create ||
                             action == TerrainEditLayerAction::CollapseAll;
        return {.isAllowed = false,
                .toolTip = TerrainEditLayerRefusalText(action, refusal.Value(), list,
                                                       isWhole ? nullptr : entry)};
    }

    return {.isAllowed = true,
            .toolTip = TerrainEditLayerActionText(
                action, queries_.target.Execute(), entry,
                action == TerrainEditLayerAction::Collapse ? list.Below(layer) : list.Bottom())};
}

Result<TerrainEditLayerRefusal> TerrainEditLayerEditing::Refusal(TerrainEditLayerAction action,
                                                                 const Guid& layer) const noexcept {
    World& world = target_.GetWorld();
    const ObjectHandle owner = Owner();
    switch (action) {
    case TerrainEditLayerAction::Create:
        // 여럿 둘 수 있는 종류로 물으면 layer의 수만 본다.
        return CanCreateTerrainEditLayer(world, owner, ObjectTypeIdOf<TerrainStandardLayer>(),
                                         Settings());
    case TerrainEditLayerAction::Delete:
        return CanDeleteTerrainEditLayer(world, owner, layer);
    case TerrainEditLayerAction::Rename:
        return RenameRefusal(layer);
    case TerrainEditLayerAction::Show:
        return CanSetTerrainEditLayerVisibility(world, owner, layer);
    case TerrainEditLayerAction::Alpha:
        return CanSetTerrainEditLayerAlpha(world, owner, layer, queries_.target.Execute());
    case TerrainEditLayerAction::Collapse:
        return CanCollapseTerrainEditLayer(world, owner, layer);
    case TerrainEditLayerAction::CollapseAll:
        return CanCollapseAllTerrainEditLayers(world, owner);
    case TerrainEditLayerAction::Clear:
        return CanClearTerrainEditLayer(world, owner, layer);
    case TerrainEditLayerAction::Reorder:
        break;
    }

    return CanReorderTerrainEditLayer(world, owner, layer);
}

Result<TerrainEditLayerRefusal>
TerrainEditLayerEditing::RenameRefusal(const Guid& layer) const noexcept {
    // 새 이름은 아직 모른다. 이름이 없는 layer가 또 있어 겹친다고 해도 바꿀 수는 있다.
    auto refusal = CanRenameTerrainEditLayer(target_.GetWorld(), Owner(), layer, Name{});
    return refusal && refusal.Value() == TerrainEditLayerRefusal::NameExists
               ? Result<TerrainEditLayerRefusal>::Success(TerrainEditLayerRefusal::None)
               : Move(refusal);
}

Text TerrainEditLayerEditing::NameProblem(StringView text, const Guid& layer) const noexcept {
    const StringView name = text.TrimAscii();
    if (name.IsEmpty()) {
        return TerrainEditLayerNameEmptyText();
    }

    NamePool* names = target_.GetWorld().Objects().Names();
    if (names == nullptr || !target_.HasOwner()) {
        return TerrainEditLayerFailedText();
    }

    // pool에 없는 이름은 어느 layer도 쓰지 않는다.
    auto found = names->TryFind(name);
    if (!found) {
        return found.Error() == ErrorCode::NotFound ? Text() : TerrainEditLayerNameInvalidText();
    }

    if (found.Value().IsNone()) {
        return TerrainEditLayerNameInvalidText();
    }

    auto refusal = CanRenameTerrainEditLayer(target_.GetWorld(), Owner(), layer, found.Value());
    if (!refusal) {
        return TerrainEditLayerFailedText();
    }

    // 이 까닭들의 글은 목록을 보지 않는다.
    return TerrainEditLayerRefusalText(TerrainEditLayerAction::Rename, refusal.Value(),
                                       TerrainEditLayerList(target_), nullptr);
}

Text TerrainEditLayerEditing::KindExistsText(TypeId kind) const noexcept {
    ObjectRegistry& objects = target_.GetWorld().Objects();
    auto lease = objects.Types().Acquire(kind);
    auto name =
        lease ? TypeDisplayName(lease.Value().Schema()) : Result<Text>::Failure(lease.Error());
    if (!name) {
        // 무효인 Text는 글의 인자로 쓸 수 없다.
        Log::Error(LogTerrainEditor, "The name of an edit layer type could not be read: {Error}",
                   ErrorCodeName(name.Error()));
        return TerrainEditLayerFailedText();
    }

    TerrainEditLayerList list(target_);
    Read(list);
    usize count = 0;
    for (const TerrainEditLayerEntry& entry : list.Entries()) {
        auto type = objects.AcquireType(target_.GetWorld().Access(), entry.object);
        count += type && type.Value().IsA(kind) ? 1 : 0;
    }

    return TerrainEditLayerKindExistsText(Move(name.Value()), count);
}

// --- 명령

Guid TerrainEditLayerEditing::Create(TypeId kind) noexcept {
    return CreateLayer(kind, NullOpt, true);
}

Guid TerrainEditLayerEditing::CreateNamed(TypeId kind, Name name) noexcept {
    return CreateLayer(kind, name, false);
}

Guid TerrainEditLayerEditing::CreateLayer(TypeId kind, const Optional<Name>& name,
                                          bool selects) noexcept {
    if (!Begin(EditLayerCreateTitle, TerrainEditLayerAction::Create, {})) {
        return {};
    }

    World& world = target_.GetWorld();
    auto refusal = CanCreateTerrainEditLayer(world, Owner(), kind, Settings());
    if (!refusal) {
        (void)End(runner_.Fail(EditLayerCreateTitle, refusal.Error()));
        return {};
    }

    if (refusal.Value() != TerrainEditLayerRefusal::None) {
        (void)End(runner_.Refuse(KindExistsText(kind)));
        return {};
    }

    Guid made{};
    const auto create = [&](TerrainChangeSink& sink) noexcept -> Result<bool> {
        auto created = CreateTerrainEditLayer(world, Owner(), kind, name, Settings(), sink);
        made = created ? created.Value() : Guid{};
        return created ? Result<bool>::Success(true) : Result<bool>::Failure(created.Error());
    };
    return Finish(EditLayerCreateTitle, Operation::CreateLambda(create), selects ? &made : nullptr)
               ? made
               : Guid{};
}

bool TerrainEditLayerEditing::Delete(const Guid& layer) noexcept {
    if (!Begin(EditLayerDeleteTitle, TerrainEditLayerAction::Delete, layer)) {
        return false;
    }

    TerrainEditLayerList list(target_);
    Read(list);
    Guid next{};
    if (target_.EditLayer() == layer) {
        next = EditLayerGuid(list.Below(layer));
        // 맨 아래였으면 바로 위 layer가 새 맨 아래다.
        const usize count = list.Entries().Size();
        if (next == Guid{} && count > 1) {
            next = list.Entries()[count - 2].layer;
        }
    }

    const auto erase = [&](TerrainChangeSink& sink) noexcept {
        return EditLayerDone(DeleteTerrainEditLayer(target_.GetWorld(), Owner(), layer, sink));
    };
    return Finish(EditLayerDeleteTitle, Operation::CreateLambda(erase), &next);
}

bool TerrainEditLayerEditing::Reorder(const Guid& layer, const Guid& target,
                                      bool selects) noexcept {
    if (!Begin(EditLayerReorderTitle, TerrainEditLayerAction::Reorder, layer)) {
        return false;
    }

    TerrainEditLayerList list(target_);
    Read(list);
    const Optional<usize> index = EditLayerIndex(list, target);
    if (!index) {
        return End(runner_.Fail(EditLayerReorderTitle, ErrorCode::NotFound));
    }

    if (layer == target) {
        return End(false);
    }

    if (!selects) {
        // 고르지 않아 맨 아래 layer를 쓰고 있었을 수 있다. 맨 아래가 바뀌어도 그 layer를 쓴다.
        target_.SetEditLayer(target_.EditLayer());
    }

    const auto move = [&](TerrainChangeSink&) noexcept {
        return ReorderTerrainEditLayer(target_.GetWorld(), Owner(), layer, *index);
    };
    return Finish(EditLayerReorderTitle, Operation::CreateLambda(move), selects ? &layer : nullptr);
}

bool TerrainEditLayerEditing::Rename(const Guid& layer, StringView text) noexcept {
    if (!Begin(EditLayerRenameTitle, TerrainEditLayerAction::Rename, layer)) {
        return false;
    }

    TerrainEditLayerList list(target_);
    Read(list);
    const TerrainEditLayerEntry* entry = list.Find(layer);
    const StringView name = text.TrimAscii();
    if (entry != nullptr && entry->nameText.View() == name) {
        return End(false);
    }

    if (Text problem = NameProblem(name, layer); !problem.IsEmpty()) {
        return End(runner_.Refuse(Move(problem)));
    }

    const auto rename = [&](TerrainChangeSink&) noexcept -> Result<bool> {
        // NameProblem이 이름 pool이 있음을 보았다.
        auto made = target_.GetWorld().Objects().Names()->TryIntern(name);
        return made ? RenameTerrainEditLayer(target_.GetWorld(), Owner(), layer, made.Value())
                    : Result<bool>::Failure(made.Error());
    };
    return Finish(EditLayerRenameTitle, Operation::CreateLambda(rename), &layer);
}

bool TerrainEditLayerEditing::SetVisible(const Guid& layer, bool isVisible) noexcept {
    if (!Begin(EditLayerShowTitle, TerrainEditLayerAction::Show, layer)) {
        return false;
    }

    const auto show = [&](TerrainChangeSink&) noexcept {
        return SetTerrainEditLayerVisible(target_.GetWorld(), Owner(), layer, isVisible);
    };
    return Finish(EditLayerShowTitle, Operation::CreateLambda(show), isVisible ? &layer : nullptr);
}

bool TerrainEditLayerEditing::SetLocked(const Guid& layer, bool isLocked) noexcept {
    if (!runner_.Begin()) {
        return false;
    }

    const auto lock = [&](TerrainChangeSink&) noexcept {
        return SetTerrainEditLayerLocked(target_.GetWorld(), Owner(), layer, isLocked);
    };
    return Finish(EditLayerLockTitle, Operation::CreateLambda(lock));
}

bool TerrainEditLayerEditing::SetAlpha(const Guid& layer, float alpha) noexcept {
    if (!math::IsFinite(alpha) ||
        !Begin(EditLayerAlphaTitle, TerrainEditLayerAction::Alpha, layer)) {
        return false;
    }

    const TerrainToolTargetType type = queries_.target.Execute();
    const Interval<float> range = TerrainEditLayer::AlphaRange(type);
    const float wanted = math::Clamp(alpha, range.min, range.max);
    const auto set = [&](TerrainChangeSink&) noexcept {
        return SetTerrainEditLayerAlpha(target_.GetWorld(), Owner(), layer, type, wanted);
    };
    return Finish(EditLayerAlphaTitle, Operation::CreateLambda(set));
}

bool TerrainEditLayerEditing::ShowOnly(const Guid& layer) noexcept {
    if (!runner_.Begin()) {
        return false;
    }

    const auto show = [&](TerrainChangeSink&) noexcept {
        return ShowOnlyTerrainEditLayer(target_.GetWorld(), Owner(), layer);
    };
    return Finish(EditLayerShowOnlyTitle, Operation::CreateLambda(show), &layer);
}

bool TerrainEditLayerEditing::ShowAll() noexcept {
    if (!runner_.Begin()) {
        return false;
    }

    const auto show = [&](TerrainChangeSink&) noexcept {
        return ShowAllTerrainEditLayers(target_.GetWorld(), Owner());
    };
    return Finish(EditLayerShowAllTitle, Operation::CreateLambda(show));
}

bool TerrainEditLayerEditing::Clear(const Guid& layer) noexcept {
    const TerrainToolTargetType type = queries_.target.Execute();
    if (!Begin(EditLayerClearTitle(type), TerrainEditLayerAction::Clear, layer)) {
        return false;
    }

    const auto clear = [&](TerrainChangeSink& sink) noexcept {
        return ClearTerrainEditLayer(target_.GetWorld(), Owner(), layer,
                                     EditLayerClearTargets(type), sink);
    };
    return Finish(EditLayerClearTitle(type), Operation::CreateLambda(clear), &layer);
}

bool TerrainEditLayerEditing::Collapse(const Guid& layer) noexcept {
    if (!Begin(EditLayerCollapseTitle, TerrainEditLayerAction::Collapse, layer) ||
        !FinishSplines(EditLayerCollapseTitle)) {
        return false;
    }

    TerrainEditLayerList list(target_);
    Read(list);
    const Guid base = EditLayerGuid(list.Below(layer));
    const auto collapse = [&](TerrainChangeSink& sink) noexcept {
        return EditLayerDone(CollapseTerrainEditLayer(target_.GetWorld(), Owner(), layer,
                                                      service_.PaintLayers(), sink));
    };
    return Finish(EditLayerCollapseTitle, Operation::CreateLambda(collapse), &base);
}

bool TerrainEditLayerEditing::CollapseAll() noexcept {
    if (!Begin(EditLayerCollapseAllTitle, TerrainEditLayerAction::CollapseAll, {}) ||
        !FinishSplines(EditLayerCollapseAllTitle)) {
        return false;
    }

    TerrainEditLayerList list(target_);
    Read(list);
    const Guid base = EditLayerGuid(list.Bottom());
    const auto collapse = [&](TerrainChangeSink& sink) noexcept {
        return EditLayerDone(CollapseAllTerrainEditLayers(target_.GetWorld(), Owner(),
                                                          service_.PaintLayers(), sink));
    };
    return Finish(EditLayerCollapseAllTitle, Operation::CreateLambda(collapse), &base);
}

// --- 알파 끌기

bool TerrainEditLayerEditing::BeginAlpha(const Guid& layer) noexcept {
    if (!Begin(EditLayerAlphaTitle, TerrainEditLayerAction::Alpha, layer)) {
        return false;
    }

    TerrainEditLayerList list(target_);
    Read(list);
    const TerrainEditLayerEntry* entry = list.Find(layer);
    const Result<void> begun = entry != nullptr
                                   ? alphaDrag_.Begin(entry->object, queries_.target.Execute())
                                   : Result<void>::Failure(ErrorCode::NotFound);
    return End(begun ? true : runner_.Fail(EditLayerAlphaTitle, begun.Error()));
}

bool TerrainEditLayerEditing::EndAlpha() noexcept {
    if (!alphaDrag_.IsActive()) {
        return false;
    }

    const Result<bool> ended = alphaDrag_.End();
    return End(ended ? ended.Value() : runner_.Fail(EditLayerAlphaTitle, ended.Error()));
}

void TerrainEditLayerEditing::CancelAlpha() noexcept {
    if (alphaDrag_.IsActive()) {
        alphaDrag_.Cancel();
        (void)End(false);
    }
}

// --- 바탕

bool TerrainEditLayerEditing::Begin(StringView title, TerrainEditLayerAction action,
                                    const Guid& layer) noexcept {
    if (!runner_.Begin()) {
        return false;
    }

    // 묻지 못했으면(없는 layer) 까닭이 아니라 실패다.
    if (const auto refusal = Refusal(action, layer); !refusal) {
        return End(runner_.Fail(title, refusal.Error()));
    }

    TerrainEditLayerCheck check = Check(action, layer);
    return check.isAllowed || End(runner_.Refuse(Move(check.toolTip)));
}

bool TerrainEditLayerEditing::FinishSplines(StringView title) noexcept {
    TerrainEditorMerge* const merge = target_.Merge();
    const TerrainInfo* const info = target_.Info();
    if (merge == nullptr || info == nullptr) {
        return true;
    }

    const Result<void> finished = merge->FinishSplineUpdate(info->TerrainGuid());
    return finished ||
           End(runner_.Fail(title, finished.Error(), TerrainEditLayerSplinesFailedText()));
}

bool TerrainEditLayerEditing::Finish(StringView title, const Operation& operation,
                                     const Guid* selected) noexcept {
    bool changed = false;
    const auto edit = [&](TerrainChangeSink& sink) noexcept -> Result<void> {
        const Result<bool> done = operation.Execute(sink);
        changed = done && done.Value();
        return done ? Result<void>::Success() : Result<void>::Failure(done.Error());
    };
    const bool isDone = runner_.Run(title, TerrainToolTransaction::Edit::CreateLambda(edit));
    if (isDone && selected != nullptr && *selected != Guid{}) {
        target_.SetEditLayer(*selected);
    }

    return End(isDone && changed);
}

bool TerrainEditLayerEditing::End(bool changed) noexcept {
    return runner_.End(changed);
}

void TerrainEditLayerEditing::Read(TerrainEditLayerList& out) const noexcept {
    (void)out.Refresh(queries_.target.Execute());
}

ObjectHandle TerrainEditLayerEditing::Owner() const noexcept {
    const TerrainInfo* info = target_.Info();
    return info != nullptr ? info->Owner() : ObjectHandle{};
}

const TerrainSettings& TerrainEditLayerEditing::Settings() const noexcept {
    const TerrainSettings* settings = preferences_.ProjectSettings();
    return settings != nullptr ? *settings : defaults_;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
