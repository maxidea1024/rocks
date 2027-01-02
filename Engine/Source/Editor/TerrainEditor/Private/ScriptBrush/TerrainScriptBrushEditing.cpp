// 스크립트 brush를 바꾸는 명령(Docs/Design/Terrain 18.10절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../EditLayers/TerrainEditLayerList.h"
#include "../Mode/TerrainEditText.h"
#include "../TerrainEditorLog.h"
#include "../Tools/TerrainToolTarget.h"
#include "../Tools/TerrainToolTransaction.h"
#include "TerrainScriptBrushEditing.h"
#include "TerrainScriptBrushLabel.h"
#include "TerrainScriptBrushText.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/Selection/SelectionTypes.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/ActorDuplicate.h>
#include <EditorBackend/WorldEditing/ActorLabels.h>
#include <EditorBackend/WorldEditing/PlacedPrefab.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <Terrain/Brushes/TerrainBrush.generated.h>
#include <Terrain/Brushes/TerrainBrush.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainEditor/TerrainEditorBrushes.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushBinding.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushChange.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushOrder.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushPlacement.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushProblem.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr StringView BrushCreateTitle("Create Script Brush");
constexpr StringView BrushDuplicateTitle("Duplicate Script Brush");
constexpr StringView BrushAssignTitle("Assign Script Brush");
constexpr StringView BrushMoveTitle("Move Brush to Layer");
constexpr StringView BrushReorderTitle("Reorder Layer Brush");
constexpr StringView BrushRemoveTitle("Remove Brush From Layer");
constexpr StringView BrushVisibleTitle("Set Brush Visibility");
constexpr StringView BrushHeightTitle("Set Brush Affects Height");
constexpr StringView BrushWeightsTitle("Set Brush Affects Weights");
constexpr StringView BrushHolesTitle("Set Brush Affects Visibility");
constexpr StringView BrushShowOnlyTitle("Show Only Selected Brush");
constexpr StringView BrushSelectTitle("Select Script Brush");

} // namespace

TerrainScriptBrushEditing::TerrainScriptBrushEditing(TerrainToolTarget& target,
                                                     editor::SelectionSet& selection,
                                                     TerrainEditRunner::Calls&& calls) noexcept
    : target_(target), selection_(selection),
      runner_(target,
              {.failed = &TerrainScriptBrushFailedChangeText, .busy = &TerrainScriptBrushBusyText},
              Move(calls)) {
}

ObjectHandle TerrainScriptBrushEditing::Place(TypeId type, const Vec3d& location) noexcept {
    if (!runner_.Begin()) {
        return {};
    }

    const Guid layer = target_.EditLayer();
    if (!CheckUnlocked(layer) || !CheckAccepts(layer)) {
        (void)runner_.End(false);
        return {};
    }

    ObjectHandle made{};
    bool changesNothing = false;
    const auto create = [&](TerrainChangeSink&) noexcept -> Result<void> {
        auto spawned = Spawn(type, location, changesNothing);
        made = spawned ? spawned.Value() : ObjectHandle{};
        return spawned ? Result<void>::Success() : Result<void>::Failure(spawned.Error());
    };

    TerrainToolTransaction transaction(target_, BrushCreateTitle);
    if (auto done = transaction.Run(TerrainToolTransaction::Edit::CreateLambda(create)); !done) {
        transaction.Cancel();
        if (changesNothing) {
            auto schema = target_.GetWorld().Objects().Types().Acquire(type);
            (void)runner_.Refuse(schema ? TerrainScriptBrushNothingText(
                                              TerrainShortTypeName(schema.Value().Schema()))
                                        : TerrainScriptBrushFailedChangeText());
        } else {
            (void)runner_.Fail(BrushCreateTitle, done.Error());
        }

        (void)runner_.End(false);
        return {};
    }

    transaction.Close();
    (void)runner_.End(true);
    return made;
}

Result<ObjectHandle> TerrainScriptBrushEditing::Spawn(TypeId type, const Vec3d& location,
                                                      bool& changesNothing) noexcept {
    World& world = target_.GetWorld();
    auto level = world.GetActorLevel(Owner());
    if (!level) {
        return level;
    }

    const Transform place(Quatd::Identity(), location, Vec3d::One());
    auto made = editor::SpawnActorRecorded(target_.History(), world, type,
                                           SpawnParams::At(place, level.Value()));
    if (!made) {
        return made;
    }

    const ObjectHandle brush = made.Value();
    NameBrush(brush, type);
    // 닫을 때의 훅은 이미 놓인 brush로 본다.
    auto placed = TerrainScriptBrushPlacement::PlaceCreated(
        world, Span<const ObjectHandle>(&brush, 1),
        {.terrain = Owner(), .layer = target_.EditLayer()});
    if (!placed) {
        return Result<ObjectHandle>::Failure(placed.Error());
    }

    const auto affects = world.With<TerrainBrush>(
        brush, [](TerrainBrush& value) noexcept { return value.AffectsAnything(); });
    if (!affects) {
        return Result<ObjectHandle>::Failure(affects.Error());
    }

    if (!affects.Value()) {
        changesNothing = true;
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    auto problem = TerrainScriptBrushBinding::Check(world, brush);
    if (!problem) {
        return Result<ObjectHandle>::Failure(problem.Error());
    }

    if (IsTerrainScriptBrushBindingProblem(problem.Value())) {
        Log::Warning(LogTerrainEditor, "A new script brush could not be bound: {Reason}",
                     TerrainScriptBrushProblemReason(problem.Value()));
        return Result<ObjectHandle>::Failure(ErrorCode::DependencyFailed);
    }

    auto selected = selection_.Apply(
        {.mode = editor::SelectionMode::Replace, .handles = Span<const ObjectHandle>(&brush, 1)});
    return selected ? Result<ObjectHandle>::Success(brush)
                    : Result<ObjectHandle>::Failure(selected.Error());
}

void TerrainScriptBrushEditing::NameBrush(ObjectHandle brush, TypeId type) noexcept {
    World& world = target_.GetWorld();
    String base(TerrainAllocator());
    String label(TerrainAllocator());
    auto named = ReadTerrainActorLabel(world, Owner(), base);
    if (named) {
        auto schema = world.Objects().Types().Acquire(type);
        named = schema ? base.TryAppend("_") : Result<void>::Failure(schema.Error());
        if (named) {
            named = base.TryAppend(TerrainShortTypeName(schema.Value().Schema()));
        }
    }

    if (named) {
        named = editor::MakeUniqueActorLabel(world, base.View(), brush, label);
    }

    if (named) {
        Result<void> set = Result<void>::Success();
        auto written = world.With<Actor>(
            brush, [&](Actor& value) noexcept { set = value.SetLabel(label.View()); });
        named = written ? Move(set) : Result<void>::Failure(written.Error());
    }

    if (!named) {
        Log::Warning(LogTerrainEditor, "A new script brush could not be named: {Error}",
                     ErrorCodeName(named.Error()));
    }
}

ObjectHandle TerrainScriptBrushEditing::Duplicate(ObjectHandle brush) noexcept {
    if (!Begin(LayerOf(brush))) {
        return {};
    }

    // 읽지 못한 것(사라진 brush)은 복제가 실패로 알린다.
    const auto refusal = editor::CheckActorDuplicate(target_.GetWorld(), brush);
    // 인스턴스의 brush를 복제하면 인스턴스가 통째로 하나 더 생긴다. brush를 더하는 명령이 할 일이
    // 아니다.
    if (editor::IsPlacedPrefabObject(target_.GetWorld(), brush) ||
        (refusal && refusal.Value() != editor::ActorDuplicateRefusal::None)) {
        (void)runner_.End(runner_.Refuse(TerrainScriptBrushNotCopiedText()));
        return {};
    }

    ObjectHandle made{};
    const auto copy = [&](TerrainChangeSink&) noexcept -> Result<void> {
        auto copied = Copy(brush);
        made = copied ? copied.Value() : ObjectHandle{};
        return copied ? Result<void>::Success() : Result<void>::Failure(copied.Error());
    };
    const bool isDone =
        runner_.Run(BrushDuplicateTitle, TerrainToolTransaction::Edit::CreateLambda(copy));
    return runner_.End(isDone) ? made : ObjectHandle{};
}

Result<ObjectHandle> TerrainScriptBrushEditing::Copy(ObjectHandle brush) noexcept {
    World& world = target_.GetWorld();
    ObjectHandle copy{};
    if (auto copied = editor::DuplicateActorsRecorded(target_.History(), world,
                                                      Span<const ObjectHandle>(&brush, 1), {},
                                                      Span<ObjectHandle>(&copy, 1));
        !copied) {
        return Result<ObjectHandle>::Failure(copied.Error());
    }

    // 사본은 이미 놓인 brush라 원본의 layer 끝에 붙는다. 닫을 때의 훅은 붙은 것을 그대로 둔다.
    auto placed =
        TerrainScriptBrushPlacement::PlaceCreated(world, Span<const ObjectHandle>(&copy, 1), {});
    if (!placed) {
        return Result<ObjectHandle>::Failure(placed.Error());
    }

    auto selected = selection_.Apply(
        {.mode = editor::SelectionMode::Replace, .handles = Span<const ObjectHandle>(&copy, 1)});
    return selected ? Result<ObjectHandle>::Success(copy)
                    : Result<ObjectHandle>::Failure(selected.Error());
}

bool TerrainScriptBrushEditing::Assign(ObjectHandle brush, const Guid& layer) noexcept {
    return BindTo(BrushAssignTitle, brush, layer);
}

bool TerrainScriptBrushEditing::MoveToLayer(ObjectHandle brush, const Guid& layer) noexcept {
    return BindTo(BrushMoveTitle, brush, layer);
}

bool TerrainScriptBrushEditing::BindTo(StringView title, ObjectHandle brush,
                                       const Guid& layer) noexcept {
    if (!Begin(LayerOf(brush))) {
        return false;
    }

    if (!CheckUnlocked(layer) || !CheckAccepts(layer)) {
        return runner_.End(false);
    }

    const auto bind = [&](TerrainChangeSink&) noexcept -> Result<void> {
        auto bound = TerrainScriptBrushBinding::Bind(target_.GetWorld(), brush,
                                                     {.terrain = Owner(), .layer = layer});
        if (!bound) {
            return Result<void>::Failure(bound.Error());
        }

        if (bound.Value() != TerrainScriptBrushProblem::None) {
            Log::Warning(LogTerrainEditor, "The script brush could not be bound: {Reason}",
                         TerrainScriptBrushProblemReason(bound.Value()));
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        return Result<void>::Success();
    };
    const bool isDone = runner_.Run(title, TerrainToolTransaction::Edit::CreateLambda(bind));
    if (isDone) {
        target_.SetEditLayer(layer);
    }

    return runner_.End(isDone);
}

bool TerrainScriptBrushEditing::Reorder(ObjectHandle brush, usize index) noexcept {
    if (!Begin(LayerOf(brush))) {
        return false;
    }

    bool changed = false;
    const auto move = [&](TerrainChangeSink&) noexcept -> Result<void> {
        auto moved = TerrainScriptBrushOrder::Move(target_.GetWorld(), brush, index);
        changed = moved && moved.Value();
        return moved ? Result<void>::Success() : Result<void>::Failure(moved.Error());
    };
    const bool isDone =
        runner_.Run(BrushReorderTitle, TerrainToolTransaction::Edit::CreateLambda(move));
    return runner_.End(isDone && changed);
}

bool TerrainScriptBrushEditing::Remove(ObjectHandle brush) noexcept {
    if (!Begin(LayerOf(brush))) {
        return false;
    }

    const auto detach = [&](TerrainChangeSink&) noexcept {
        return TerrainScriptBrushBinding::Detach(target_.GetWorld(), brush);
    };
    return runner_.End(
        runner_.Run(BrushRemoveTitle, TerrainToolTransaction::Edit::CreateLambda(detach)));
}

bool TerrainScriptBrushEditing::SetVisible(ObjectHandle brush, bool isVisible) noexcept {
    TerrainScriptBrushChange change;
    change.isVisible = isVisible;
    return Write(BrushVisibleTitle, brush, change);
}

bool TerrainScriptBrushEditing::SetAffects(ObjectHandle brush, TerrainBrushTarget target,
                                           bool affects) noexcept {
    TerrainScriptBrushChange change;
    switch (target) {
    case TerrainBrushTarget::Height:
        change.affectsHeight = affects;
        return Write(BrushHeightTitle, brush, change);
    case TerrainBrushTarget::Weight:
        change.affectsWeights = affects;
        return Write(BrushWeightsTitle, brush, change);
    case TerrainBrushTarget::Visibility:
        break;
    }

    change.affectsVisibility = affects;
    return Write(BrushHolesTitle, brush, change);
}

bool TerrainScriptBrushEditing::ToggleVisible(ObjectHandle brush) noexcept {
    // 사라진 brush는 쓰기가 실패로 알린다.
    const auto now = target_.GetWorld().With<TerrainBrush>(
        brush, [](TerrainBrush& value) noexcept { return value.IsBrushVisible(); });
    return SetVisible(brush, now && !now.Value());
}

bool TerrainScriptBrushEditing::ToggleAffects(ObjectHandle brush,
                                              TerrainBrushTarget target) noexcept {
    const auto now =
        target_.GetWorld().With<TerrainBrush>(brush, [target](TerrainBrush& value) noexcept {
            switch (target) {
            case TerrainBrushTarget::Height:
                return value.AffectsHeight();
            case TerrainBrushTarget::Weight:
                return value.AffectsWeights();
            case TerrainBrushTarget::Visibility:
                break;
            }

            return value.AffectsVisibility();
        });
    return SetAffects(brush, target, now && !now.Value());
}

bool TerrainScriptBrushEditing::Write(StringView title, ObjectHandle brush,
                                      const TerrainScriptBrushChange& change) noexcept {
    if (!runner_.Begin()) {
        return false;
    }

    const auto write = [&](TerrainChangeSink&) noexcept {
        return WriteTerrainScriptBrush(target_.GetWorld(), brush, change);
    };
    return runner_.End(runner_.Run(title, TerrainToolTransaction::Edit::CreateLambda(write)));
}

bool TerrainScriptBrushEditing::ShowOnly(ObjectHandle brush) noexcept {
    if (!runner_.Begin()) {
        return false;
    }

    const auto show = [&](TerrainChangeSink&) noexcept -> Result<void> {
        World& world = target_.GetWorld();
        Array<ObjectHandle> brushes(TerrainAllocator());
        // 메뉴가 열린 동안 고른 layer가 바뀌었을 수 있다.
        auto done = TerrainScriptBrushOrder::List(world, Owner(), LayerOf(brush), brushes);
        if (done && !brushes.Contains(brush)) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        for (usize index = 0; done && index < brushes.Size(); ++index) {
            TerrainScriptBrushChange change;
            change.isVisible = brushes[index] == brush;
            done = WriteTerrainScriptBrush(world, brushes[index], change);
        }

        return done;
    };
    return runner_.End(
        runner_.Run(BrushShowOnlyTitle, TerrainToolTransaction::Edit::CreateLambda(show)));
}

void TerrainScriptBrushEditing::Update(ObjectHandle brush) noexcept {
    if (TerrainEditorMerge* const merge = target_.Merge()) {
        merge->Brushes().RequestStage(target_.TerrainGuid(), LayerOf(brush));
    }
}

void TerrainScriptBrushEditing::Select(ObjectHandle brush) noexcept {
    const editor::SelectionEdit edit{.mode = editor::SelectionMode::Replace,
                                     .handles = Span<const ObjectHandle>(&brush, 1)};
    // 바뀌지 않는 선택이 undo에 빈 단계를 남기지 않게 한다.
    const auto changes = selection_.WouldChange(edit);
    if (changes && !changes.Value()) {
        return;
    }

    const editor::TransactionScope scope(target_.History(), BrushSelectTitle);
    if (!scope.IsOpen()) {
        return;
    }

    if (auto selected = selection_.Apply(edit); !selected) {
        Log::Warning(LogTerrainEditor, "The script brush could not be selected: {Error}",
                     ErrorCodeName(selected.Error()));
    }
}

bool TerrainScriptBrushEditing::Begin(const Guid& layer) noexcept {
    return runner_.Begin() && (CheckUnlocked(layer) || runner_.End(false));
}

bool TerrainScriptBrushEditing::CheckUnlocked(const Guid& layer) noexcept {
    TerrainEditLayerList list(target_);
    if (!list.Refresh(TerrainToolTargetType::Heightmap)) {
        return runner_.Refuse(TerrainScriptBrushFailedChangeText());
    }

    const TerrainEditLayerEntry* const entry = list.Find(layer);
    return entry == nullptr || !entry->isLocked ||
           runner_.Refuse(TerrainScriptBrushLayerLockedText());
}

bool TerrainScriptBrushEditing::CheckAccepts(const Guid& layer) noexcept {
    TerrainEditLayerList list(target_);
    if (!list.Refresh(TerrainToolTargetType::Heightmap)) {
        return runner_.Refuse(TerrainScriptBrushFailedChangeText());
    }

    const TerrainEditLayerEntry* const entry = list.Find(layer);
    if (entry == nullptr) {
        return runner_.Refuse(TerrainEditBlockText(TerrainEditBlock::NoLayer));
    }

    return entry->acceptsBrushes ||
           runner_.Refuse(TerrainScriptBrushLayerRefusedText(entry->kindName));
}

Guid TerrainScriptBrushEditing::LayerOf(ObjectHandle brush) const noexcept {
    // 붙지 않았거나 사라진 brush는 잠글 layer가 없다. 사라진 것은 명령이 실패로 알린다.
    const auto layer = target_.GetWorld().With<TerrainBrush>(
        brush, [](TerrainBrush& value) noexcept { return value.EditLayer(); });
    return layer ? layer.Value() : Guid{};
}

ObjectHandle TerrainScriptBrushEditing::Owner() const noexcept {
    const TerrainInfo* const info = target_.Info();
    return info != nullptr ? info->Owner() : ObjectHandle{};
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
