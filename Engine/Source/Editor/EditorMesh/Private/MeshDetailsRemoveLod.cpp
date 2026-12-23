#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorMeshLog.h"
#include "MeshDetailsLayout.h"

#include <EditorBackend/Documents/EditDocument.h>
#include <Inspector/InspectorLayoutBuilder.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshTools/MeshLodEditing.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Popups/TextToolTip.h>

// 정적 메시의 LOD 하나를 지운다(Docs/Design/MeshEditor 9.8절 — UE
// FLevelOfDetailSettingsLayout::OnRemoveLOD).
namespace rocks::editor {

namespace {

constexpr TextLiteral RemoveLodText = Loc("MeshEditor.Details.LodSettings.RemoveLod", "Remove LOD");
constexpr TextLiteral RemoveLodToolTipText =
    Loc("MeshEditor.Details.LodSettings.RemoveLodToolTip", "Removes this LOD from the Static Mesh");
constexpr TextLiteral RemoveLodQuestionText =
    Loc("MeshEditor.Details.LodSettings.RemoveLodQuestion",
        "Are you sure you want to remove LOD {Lod} from {Name}?");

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

    auto cell = MakeButtonCell(allocator, Text(RemoveLodText), {});
    if (!cell) {
        return ElementResult::Failure(cell.Error());
    }

    // 단추가 자기를 가리키는 동작을 쥐므로 만든 뒤에 건다(누르는 동안 단추는 살아 있다).
    ui::Button* button = cell.Value().button.Get();
    button->SetOnClicked(
        Delegate<void()>::CreateLambda([weak = WeakFromThis(), button, lod]() noexcept {
            if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                layout->PressRemoveLod(lod, button);
            }
        }));
    if (auto tip =
            ui::SetTextToolTip(*button, allocator, rowUi_.shaper, Text(RemoveLodToolTipText));
        !tip) {
        return ElementResult::Failure(tip.Error());
    }

    buildWidgets_[lod].removeLod = cell.Value().button;
    return ElementResult::Success(cell.Value().holder);
}

void MeshDetailsLayout::PressRemoveLod(uint32 lod, const ui::Button* pressed) noexcept {
    if (!started_ || lod >= buildWidgets_.Size() ||
        buildWidgets_[lod].removeLod.Lock().Get() != pressed) {
        return;
    }

    RemoveLod(lod);
}

// ---- 묻기와 쓰기 ----

void MeshDetailsLayout::RemoveLod(uint32 lod) noexcept {
    if (!started_) {
        return;
    }

    if (kind_ != MeshEditorKind::Static || lod == 0 || lod >= LodCount()) {
        Warn("remove the LOD", ErrorCode::InvalidArgument);
        return;
    }

    if (!CanEdit()) {
        Warn("remove the LOD", ErrorCode::PermissionDenied);
        return;
    }

    // 이미 묻고 있으면 그 답을 기다린다.
    if (closeReply_.IsBound() || (dialog_ && dialog_->IsOpen())) {
        return;
    }

    String name(allocator_);
    if (auto named = AssetNameOf(mesh_, name); !named) {
        Warn("ask before removing the LOD", named.Error());
        return;
    }

    Text message =
        Text::Format(RemoveLodQuestionText, {{"Lod", lod}, {"Name", Text::FromValue(name.View())}});
    ConfirmReply reply = ConfirmReply::CreateLambda(
        [weak = WeakFromThis(), lod, revision = document_->Revision()](bool accepted) noexcept {
            if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                layout->AnswerRemoveLod(lod, revision, accepted);
            }
        });
    if (removeLodHook_.IsBound()) {
        removeLodHook_.Execute(message, Move(reply));
        return;
    }

    const SharedPtr<ui::Button> from =
        lod < buildWidgets_.Size() ? buildWidgets_[lod].removeLod.Lock() : SharedPtr<ui::Button>();
    if (!from || !rowUi_.shaper) {
        Warn("ask before removing the LOD", ErrorCode::NotReady);
        return;
    }

    auto dialog = SharedPtr<ui::MessageDialog>::TryMake(allocator_, allocator_, rowUi_.shaper,
                                                        rowUi_.platform);
    if (!dialog) {
        Warn("ask before removing the LOD", dialog.Error());
        return;
    }

    auto opened =
        dialog.Value()->Initialize({.type = ui::AppMessageType::YesNo, .message = Move(message)});
    if (opened) {
        // Delegate를 품은 람다는 인라인 저장소보다 커서 allocator에 둔다.
        auto answered = ui::MessageDialog::ResultCallback::TryCreateLambda(
            allocator_, [reply = Move(reply)](ui::AppReturnType result) mutable noexcept {
                reply.Execute(result == ui::AppReturnType::Yes);
            });
        opened = answered ? dialog.Value()->Show(*from, Move(answered.Value()))
                          : Result<void>::Failure(answered.Error());
    }

    if (!opened) {
        Warn("ask before removing the LOD", opened.Error());
        return;
    }

    dialog_ = dialog.Value();
}

void MeshDetailsLayout::AnswerRemoveLod(uint32 lod, uint64 revision, bool accepted) noexcept {
    dialog_.Reset();
    if (!accepted || !started_) {
        return;
    }

    // 묻는 동안 실행 취소·다시 가져오기로 문서가 바뀌었으면 같은 번호가 다른 LOD일 수 있다.
    if (document_->Revision() != revision) {
        Log::Warning(LogEditorMesh,
                     "The mesh changed while the question was open; LOD {Lod} was "
                     "not removed",
                     lod);
        return;
    }

    StringBuilder<> title(allocator_);
    if (auto written = title.TryAppendFormat("Staticmesh editor: Remove LOD {}", lod); !written) {
        Warn("remove the LOD", written.Error());
        return;
    }

    const StringView fields[] = {"sourceLods", "sectionInfo"};
    const bool removed =
        Edit(fields, title.View(),
             MeshVisitor::CreateLambda([lod](const MeshView& view) noexcept -> Result<bool> {
                 if (auto done = RemoveStaticMeshLod(*view.staticMesh, lod); !done) {
                     return Result<bool>::Failure(done.Error());
                 }

                 return Result<bool>::Success(true);
             }));

    // Custom의 LOD 체크도 번호를 따라간다. 다시 짓기는 문서 알림이 이미 요청했을 수 있다.
    if (removed && lod < lodUnchecked_.Size()) {
        (void)lodUnchecked_.TryRemoveAt(lod);
        refresh_.Request();
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
