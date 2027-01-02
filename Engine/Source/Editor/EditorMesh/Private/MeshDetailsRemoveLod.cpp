#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorMeshLog.h"
#include "MeshDetailsLayout.h"
#include "Extensions/MeshEditorExtensions.h"

#include <EditorBackend/Documents/EditDocument.h>
#include <Inspector/InspectorLayoutBuilder.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshTools/MeshLodEditing.h>
#include <MeshTools/SkeletalMeshLodEditing.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Popups/TextToolTip.h>

// LOD 하나나 스킨 메시 LOD의 형상을 묻고 지운다(Docs/Design/MeshEditor 9.8·19.6절 — UE
// FLevelOfDetailSettingsLayout::OnRemoveLOD, FPersonaMeshDetails::RemoveOneLOD·
// RemoveGeometryFromLOD).
namespace rocks::editor {

namespace {

constexpr TextLiteral RemoveLodText = Loc("MeshEditor.Details.LodSettings.RemoveLod", "Remove LOD");
constexpr TextLiteral RemoveLodToolTipText =
    Loc("MeshEditor.Details.LodSettings.RemoveLodToolTip", "Removes this LOD from the Static Mesh");
constexpr TextLiteral RemoveLodQuestionText =
    Loc("MeshEditor.Details.LodSettings.RemoveLodQuestion",
        "Are you sure you want to remove LOD {Lod} from {Name}?");
constexpr TextLiteral RemoveSharedLodQuestionText =
    Loc("MeshEditor.Details.LodSettings.RemoveSharedLodQuestion",
        "The LOD settings asset ''{Asset}'' sets the values of the LODs after LOD {Lod}. When LOD "
        "{Lod} is removed, they get new numbers and new values from the asset, and are built "
        "again. To keep their values, clear the LOD settings asset first.\n\n"
        "Are you sure you want to remove LOD {Lod} from {Name}?");
constexpr TextLiteral RemoveGeometryQuestionText =
    Loc("MeshEditor.Details.LodSettings.RemoveGeometryQuestion",
        "Are you sure you want to remove all geometry from LOD {Lod} on {Name}?");

} // namespace

// ---- 행 ----

InspectorCustomRow MeshDetailsLayout::MakeRemoveLodRow(uint32 lod) noexcept {
    const WeakPtr<MeshDetailsLayout> weak = WeakFromThis();
    InspectorCustomRow row = MakeButtonRow("RemoveLOD", Text(RemoveLodText));
    row.enabled = Delegate<bool()>::CreateLambda([weak, lod]() noexcept {
        const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
        return layout && layout->CanEdit() && lod < layout->LodCount();
    });
    row.makeValue = InspectorRowFactory::CreateLambda([weak, lod](Allocator& allocator) noexcept {
        const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
        return layout ? layout->MakeRemoveLodCell(allocator, lod)
                      : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    });
    return row;
}

Result<SharedPtr<ui::Element>> MeshDetailsLayout::MakeRemoveLodCell(Allocator& allocator,
                                                                    uint32 lod) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!started_ || lod >= buildWidgets_.Size()) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    auto cell =
        MakeRemovalButton(allocator, LodRemoval::Lod, lod, RemoveLodText, &RemoveLodToolTipText);
    return cell ? ElementResult::Success(cell.Value().holder)
                : ElementResult::Failure(cell.Error());
}

Result<MeshDetailsLayout::ButtonCell>
MeshDetailsLayout::MakeRemovalButton(Allocator& allocator, LodRemoval what, uint32 lod,
                                     const TextLiteral& label,
                                     const TextLiteral* toolTip) noexcept {
    auto cell = MakeButtonCell(allocator, Text(label), {});
    if (!cell) {
        return cell;
    }

    // 단추가 자기를 가리키는 동작을 쥐므로 만든 뒤에 건다(누르는 동안 단추는 살아 있다).
    ui::Button* button = cell.Value().button.Get();
    button->SetOnClicked(
        Delegate<void()>::CreateLambda([weak = WeakFromThis(), button, what, lod]() noexcept {
            if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                layout->PressRemoval(what, lod, button);
            }
        }));
    if (toolTip != nullptr) {
        if (auto tip = ui::SetTextToolTip(*button, allocator, rowUi_.shaper, Text(*toolTip));
            !tip) {
            return Result<ButtonCell>::Failure(tip.Error());
        }
    }

    RemovalButton(what, lod) = cell.Value().button;
    return cell;
}

WeakPtr<ui::Button>& MeshDetailsLayout::RemovalButton(LodRemoval what, uint32 lod) noexcept {
    BuildWidgets& widgets = buildWidgets_[lod];
    return what == LodRemoval::Lod ? widgets.removeLod : widgets.removeGeometry;
}

void MeshDetailsLayout::PressRemoval(LodRemoval what, uint32 lod,
                                     const ui::Button* pressed) noexcept {
    if (started_ && lod < buildWidgets_.Size() &&
        RemovalButton(what, lod).Lock().Get() == pressed) {
        AskRemoval(what, lod);
    }
}

// ---- 묻기와 쓰기 ----

void MeshDetailsLayout::RemoveLod(uint32 lod) noexcept {
    if (!started_) {
        return;
    }

    if (lod == 0 || lod >= LodCount()) {
        Warn("remove the LOD", ErrorCode::InvalidArgument);
        return;
    }

    AskRemoval(LodRemoval::Lod, lod);
}

void MeshDetailsLayout::RemoveLodGeometry(uint32 lod) noexcept {
    if (!started_) {
        return;
    }

    // 축소기가 없으면 지운 LOD를 다시 만들 수 없다.
    if (kind_ != MeshEditorKind::Skeletal || !reductionAvailable_ || lod == 0 ||
        lod >= LodCount() || !shape_.lods[lod].hasGeometry) {
        Warn("remove the geometry of the LOD", ErrorCode::InvalidArgument);
        return;
    }

    AskRemoval(LodRemoval::Geometry, lod);
}

void MeshDetailsLayout::AskRemoval(LodRemoval what, uint32 lod) noexcept {
    const bool whole = what == LodRemoval::Lod;
    const StringView action = whole ? "remove the LOD" : "remove the geometry of the LOD";
    if (!CanEdit()) {
        Warn(action, ErrorCode::PermissionDenied);
        return;
    }

    // 이미 묻고 있으면 그 답을 기다린다.
    if (closeReply_.IsBound() || (dialog_ && dialog_->IsOpen())) {
        return;
    }

    // 답은 물을 때의 문서에만 쓰므로 묻기 전에 적용한다.
    if (extensions_ != nullptr && !extensions_->BeforeMeshEdit("Remove LOD")) {
        return;
    }

    String name(allocator_);
    if (auto named = AssetNameOf(mesh_, name); !named) {
        Warn(action, named.Error());
        return;
    }

    // 뒤 LOD의 번호가 당겨지면 에셋이 그 번호의 값을 다시 쓴다.
    String asset(allocator_);
    const bool shared = whole && lod + 1 < LodCount() && IsLodLocked(lod);
    if (shared) {
        if (auto named = AssetNameOf(LodSettingsAsset(), asset); !named) {
            Warn(action, named.Error());
            return;
        }
    }

    // 패턴이 쓰지 않는 인자를 넘기면 Text::Format이 멈춘다. Asset은 공유 물음에만 넘긴다.
    Text message = shared ? Text::Format(RemoveSharedLodQuestionText,
                                         {{"Lod", lod},
                                          {"Name", Text::FromValue(name.View())},
                                          {"Asset", Text::FromValue(asset.View())}})
                          : Text::Format(whole ? RemoveLodQuestionText : RemoveGeometryQuestionText,
                                         {{"Lod", lod}, {"Name", Text::FromValue(name.View())}});
    ConfirmReply reply =
        ConfirmReply::CreateLambda([weak = WeakFromThis(), what, lod,
                                    revision = document_->Revision()](bool accepted) noexcept {
            if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                layout->AnswerRemoval(what, lod, revision, accepted);
            }
        });
    if (removeLodHook_.IsBound()) {
        removeLodHook_.Execute(message, Move(reply));
        return;
    }

    const SharedPtr<ui::Button> from =
        lod < buildWidgets_.Size() ? RemovalButton(what, lod).Lock() : SharedPtr<ui::Button>();
    if (!from) {
        Warn(action, ErrorCode::NotReady);
        return;
    }

    auto dialog = OpenMeshDialog(allocator_,
                                 {.from = *from,
                                  .shaper = rowUi_.shaper,
                                  .platform = rowUi_.platform,
                                  .type = ui::AppMessageType::YesNo,
                                  .message = Move(message)},
                                 Move(reply));
    if (!dialog) {
        Warn(action, dialog.Error());
        return;
    }

    dialog_ = Move(dialog.Value());
}

void MeshDetailsLayout::AnswerRemoval(LodRemoval what, uint32 lod, uint64 revision,
                                      bool accepted) noexcept {
    dialog_.Reset();
    if (!accepted || !started_) {
        return;
    }

    // 묻는 동안 실행 취소·다시 가져오기로 문서가 바뀌었으면 같은 번호가 다른 LOD일 수 있다.
    if (document_->Revision() != revision) {
        Log::Warning(LogEditorMesh,
                     "The mesh changed while the question was open; nothing was removed from LOD "
                     "{Lod}",
                     lod);
        return;
    }

    const bool whole = what == LodRemoval::Lod;
    const bool skeletal = kind_ == MeshEditorKind::Skeletal;
    StringBuilder<> title(allocator_);
    if (auto written = title.TryAppendFormat(!whole     ? "Remove geometry from LOD {}"
                                             : skeletal ? "Persona editor: Remove LOD {}"
                                                        : "Staticmesh editor: Remove LOD {}",
                                             lod);
        !written) {
        Warn("remove the LOD", written.Error());
        return;
    }

    const auto changed = [](const Result<void>& done) noexcept {
        return done ? Result<bool>::Success(true) : Result<bool>::Failure(done.Error());
    };
    const int32 shown = SelectedLod();
    const StringView fields[] = {"sourceLods", "sectionInfo"};
    const bool removed =
        skeletal
            ? EditSkeletalLods(
                  title.View(),
                  SkeletalLodWrite::CreateLambda([&](SkeletalMesh& mesh,
                                                     Span<const SkeletalLodGroupNames> groups,
                                                     Array<LostClothBinding>& lost) noexcept {
                      return changed(whole
                                         ? RemoveSkeletalMeshLod(mesh, lod, groups, lost)
                                         : RemoveSkeletalMeshLodGeometry(mesh, lod, groups, lost));
                  }))
            : Edit(fields, title.View(),
                   MeshVisitor::CreateLambda([&](const MeshView& view) noexcept {
                       return changed(RemoveStaticMeshLod(*view.staticMesh, lod));
                   }));

    // Custom의 LOD 체크도 번호를 따라간다. 다시 짓기는 문서 알림이 이미 요청했을 수 있다.
    if (removed && whole && lod < lodUnchecked_.Size()) {
        (void)lodUnchecked_.TryRemoveAt(lod);
        refresh_.Request();
    }

    // 미리보기는 보던 LOD를 따라가고, 그 LOD를 지웠으면 Auto로 돌아간다(UE RemoveLOD의 ForcedLOD).
    const auto gone = static_cast<int32>(lod);
    if (removed && whole && preview_ != nullptr && shown >= gone) {
        preview_->SetLod(shown == gone ? AutoLod : shown - 1);
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
