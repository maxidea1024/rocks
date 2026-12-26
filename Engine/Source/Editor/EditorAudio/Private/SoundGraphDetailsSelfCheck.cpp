#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "Members/SoundGraphMemberRow.h"
#include "Members/SoundGraphMembersView.h"
#include "SoundGraphDetails.h"
#include "SoundGraphEditorSelfCheck.h"
#include "SoundGraphEditorWindow.h"

#include <Base/InitializerList.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphDetails.h>
#include <Inspector/FieldHandle.h>
#include <Inspector/InspectorView.h>
#include <Object/RuntimeTypeOps.h>
#include <SoundGraphTools/SoundGraphMembers.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>

// Details 탭의 셸 self-test 검사다(Docs/Design/AudioSystem 3.60a.9절): 멤버를 고른 화면과 배열
// 기본값을 펼친 화면을 남기고 그래프를 되돌린다.
namespace rocks::editor {

namespace {

constexpr StringView SelfCheckDetailsCapture = "SoundGraphMemberDetails.ppm";
constexpr StringView SelfCheckArrayCapture = "SoundGraphArrayDetails.ppm";
constexpr StringView SelfCheckMemberName = "Cutoff";
constexpr StringView DetailsTypeRow = "GraphNodeObject/General/Type";
constexpr StringView DetailsValueRow = "GraphNodeObject/Default Value/Value";
constexpr StringView DetailsElementRows[] = {"GraphNodeObject/Default Value/Value/0",
                                             "GraphNodeObject/Default Value/Value/1",
                                             "GraphNodeObject/Default Value/Value/2"};
constexpr StringView DetailsElementMember = "floatValue";
constexpr float SelfCheckElementStep = 0.25f;

} // namespace

bool SoundGraphEditorWindow::SelfCheckDetails(const PanelSelfCheckContext& context) noexcept {
    using soundgraph::SoundGraphMemberKind;
    const auto expect = &ExpectSoundGraphCheck;
    auto* inspector = ui::ElementCast<InspectorView>(details_.element.Get());
    GraphDetails* following = nodeDetails_.Following();
    if (!expect(inspector != nullptr && following != nullptr && members_,
                "the Details tab follows the selected node")) {
        return false;
    }

    usize before = 0;
    bool passed = expect(CountNodes(before), "the nodes can be counted");
    members_->AddMember(SoundGraphMemberKind::Input, 0);
    const uint64 key = members_->SelectedKey();
    if (!expect(key != NoSoundGraphMemberKey, "a member is added for the Details tab")) {
        return false;
    }

    // 첫 화면에서 이름 편집이 열린다. 닫고 이름을 준다.
    if (context.drawFrames.IsBound()) {
        (void)context.drawFrames.Execute();
    }

    if (SoundGraphMemberRow* row = members_->RowFor(key); row != nullptr) {
        row->Label()->CancelEditMode();
    }

    members_->CommitName(key, SelfCheckMemberName);
    const auto follow = [&]() noexcept {
        members_->Update();
        following->Flush();
        inspector->FlushPending();
    };
    follow();
    // Type은 필드가 없는 행이라 IsValid 대신 키로 찾는다.
    passed =
        expect(members_->Model().Find(key)->name.View() == SelfCheckMemberName &&
                   following->ShowsNodes() && inspector->FindField(DetailsTypeRow).Key() != 0 &&
                   inspector->FindField(DetailsValueRow).IsValid(),
               "the Details tab shows the type and default value of the selected member") &&
        passed;
    if (context.capture.IsBound()) {
        passed = expect(canvas_->FitAll() && context.capture.Execute(SelfCheckDetailsCapture),
                        "the details of a member are captured") &&
                 passed;
    }

    bool filled = nodeDetails_.ChangeType(soundgraph::SoundPinType::FloatArray);
    follow();
    float value = 0;
    for (const StringView element : DetailsElementRows) {
        auto added = inspector->FindField(DetailsValueRow).EditContainer(ContainerOp::Add);
        const bool made = added && added.Value().IsSuccess();
        follow();
        FieldValue number(allocator_);
        number.kind = ValueKind::Float32;
        value += SelfCheckElementStep;
        number.float32 = value;
        auto set = inspector->FindField(element).Child(DetailsElementMember).Set(number);
        const bool wrote = set && set.Value().IsSuccess();
        follow();
        filled = filled && made && wrote;
    }

    passed = expect(filled, "the Details tab edits the elements of an array value") && passed;
    if (filled && context.capture.IsBound()) {
        const bool expanded = inspector->Grid()
                                  ->SetExpanded(inspector->FindField(DetailsValueRow).Key(), true)
                                  .IsOk();
        passed = expect(expanded && context.capture.Execute(SelfCheckArrayCapture),
                        "the details of an array value are captured") &&
                 passed;
    }

    const bool undone = UndoToNodeCount(before);
    follow();
    return expect(undone && !following->ShowsNodes(),
                  "undo removes the member and the Details tab shows the asset") &&
           passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
