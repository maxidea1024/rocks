#include "../Private/Members/SoundGraphMemberRow.h"
#include "../Private/Members/SoundGraphMembersView.h"
#include "SoundGraphEditorTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedSet.h>
#include <GraphView/GraphNodeElement.h>
#include <SoundGraphTools/SoundGraphMembers.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>

// 핀 올리기 메뉴 시험이다(Docs/Design/AudioSystem 3.60a.8절): 핀마다 보이는 항목, 올린 뒤의 선택과
// 이름 편집과 되돌리기 한 번, 고른 노드 수에 따른 항목, 함께 쓰는 입력, 읽기 전용, 창을 닫은 뒤.
#if ROCKS_WITH_EDITOR_DATA

namespace sound_graph_editor_promote_tests_file {

using namespace rocks;
using namespace rocks::sound_graph_editor_test;
using nodegraph::PinDirection;
using soundgraph::SoundGraphMemberKind;

namespace {

constexpr StringView ToInput = "Promote To Graph Input";
constexpr StringView ToOutput = "Promote To Graph Output";
constexpr StringView ToVariable = "Promote To Graph Variable";
constexpr StringView ToDeferred = "Promote To Deferred Graph Variable";
constexpr StringView AllToInputs = "Promote All To Graph Input";
constexpr StringView AllToCommon = "Promote All To Common Graph Inputs";

struct PromoteScene : WindowScene {
    using WindowScene::WindowScene;

    // 새 SoundGraph에 Gain 노드를 count개 둔다.
    bool OpenWithGains(StringView path, usize count) noexcept {
        if (!ready || !Register() || !OpenNew(path)) {
            return false;
        }

        for (usize at = 0; at < count; ++at) {
            if (!AddFromMenu("Gain") || !Settle()) {
                return false;
            }

            // 새로 만든 노드가 골라져 있다.
            const OrderedSet<Guid>& made = Canvas().Selection();
            if (made.Count() != 1 || !gains.TryPushBack(*made.begin())) {
                return false;
            }
        }

        return true;
    }

    bool OpenPin(Guid node, StringView pin, PinDirection direction) noexcept {
        Canvas().CloseContextMenu();
        return Canvas()
                   .OpenPinContextMenu({node, preview.sounds.Intern(pin), direction}, {0, 0})
                   .IsOk() &&
               Paint();
    }

    // nodes를 고르고 첫 노드의 메뉴를 연다.
    bool OpenNodes(Span<const Guid> nodes) noexcept {
        Canvas().CloseContextMenu();
        Canvas().SetSelection(nodes);
        return Canvas().OpenNodeContextMenu(nodes[0], {0, 0}).IsOk() && Paint();
    }

    ui::MenuRow* Row(StringView label) noexcept {
        ui::MenuPanel* panel = Canvas().OpenedContextMenu();
        for (usize at = 0; panel != nullptr && at < panel->ChildCount(); ++at) {
            auto* row = ui::ElementCast<ui::MenuRow>(panel->ChildAt(at));
            if (row != nullptr && row->LabelText() == label) {
                return row;
            }
        }

        return nullptr;
    }

    bool Choose(StringView label) noexcept {
        ui::MenuRow* row = Row(label);
        if (row == nullptr) {
            return false;
        }

        row->Invoke();
        return Settle();
    }

    uint32 Inputs() noexcept {
        return window->Members()->Model().Count(SoundGraphMemberKind::Input);
    }

    Array<Guid> gains{allocator};
};

} // namespace

// 핀 메뉴는 그 핀을 올릴 수 있는 것만 보인다: 입력 핀은 입력·변수·미룬 변수, 출력 핀은
// 출력·변수다. 그 타입의 노드 종류가 없는 항목은 없다.
TEST(EditorAudio_SoundGraphPromotePinItems) {
    PromoteScene scene("sound-promote-items", "sound-promote-items-engine");
    REQUIRE(scene.OpenWithGains("/Game/Sounds/SG_PromoteItems", 1));
    REQUIRE(scene.OpenPin(scene.gains[0], "Gain", PinDirection::Input));
    CHECK(scene.Row(ToInput) != nullptr && scene.Row(ToVariable) != nullptr);
    CHECK(scene.Row(ToDeferred) != nullptr);
    CHECK(scene.Row(ToOutput) == nullptr && scene.Row(AllToInputs) == nullptr);

    // Audio의 입력과 출력은 Patch에만 있어 SoundGraph에서는 변수로만 올린다.
    REQUIRE(scene.OpenPin(scene.gains[0], "Out", PinDirection::Output));
    CHECK(scene.Row(ToOutput) == nullptr && scene.Row(ToVariable) != nullptr);
    CHECK(scene.Row(ToInput) == nullptr && scene.Row(ToDeferred) == nullptr);
    REQUIRE(scene.OpenPin(scene.gains[0], "In", PinDirection::Input));
    CHECK(scene.Row(ToInput) == nullptr && scene.Row(ToVariable) != nullptr);

    REQUIRE(scene.AddFromMenu("Multiply (Float)") && scene.Settle());
    const Guid multiply = *scene.Canvas().Selection().begin();
    REQUIRE(scene.OpenPin(multiply, "Out", PinDirection::Output));
    CHECK(scene.Row(ToOutput) != nullptr && scene.Row(ToVariable) != nullptr);
}

// 올리면 새 노드가 골라지고 Members 탭에서 그 멤버의 이름 편집이 열린다. 이름은 핀 이름이다.
// 되돌리기 한 번으로 모두 돌아온다.
TEST(EditorAudio_SoundGraphPromotePinToInput) {
    PromoteScene scene("sound-promote-input", "sound-promote-input-engine");
    REQUIRE(scene.OpenWithGains("/Game/Sounds/SG_PromoteInput", 1));
    const usize nodes = scene.NodeCount();
    const usize edges = scene.EdgeCount();
    REQUIRE(scene.Inputs() == 0 && scene.OpenPin(scene.gains[0], "Gain", PinDirection::Input) &&
            scene.Choose(ToInput));
    CHECK(!scene.Canvas().ContextMenuOpen());
    CHECK(scene.NodeCount() == nodes + 1 && scene.EdgeCount() == edges + 1);
    editor::SoundGraphMembersView& members = *scene.window->Members();
    REQUIRE(scene.Inputs() == 1);
    const uint64 key = members.Model().KeyAt(SoundGraphMemberKind::Input, 0);
    CHECK(members.Model().Find(key)->name.View() == "Gain");
    const Guid made = members.Model().NodesOf(key)[0].node;
    CHECK(scene.Canvas().Selection().Count() == 1 && scene.Canvas().Selection().Contains(made));
    editor::SoundGraphMemberRow* row = members.RowFor(key);
    REQUIRE(row != nullptr);
    CHECK(row->Label()->IsInEditMode());
    row->Label()->CancelEditMode();

    REQUIRE(scene.Canvas().UndoEdit() && scene.Settle());
    CHECK(scene.NodeCount() == nodes && scene.EdgeCount() == edges && scene.Inputs() == 0);
}

// 변수와 출력도 올린 뒤 그 멤버의 이름 편집이 열린다.
TEST(EditorAudio_SoundGraphPromoteOpensRename) {
    PromoteScene scene("sound-promote-rename", "sound-promote-rename-engine");
    REQUIRE(scene.OpenWithGains("/Game/Sounds/SG_PromoteRename", 1));
    REQUIRE(scene.AddFromMenu("Multiply (Float)") && scene.Settle());
    const Guid multiply = *scene.Canvas().Selection().begin();
    editor::SoundGraphMembersView& members = *scene.window->Members();
    const auto renames = [&scene, &members](SoundGraphMemberKind kind) noexcept {
        if (members.Model().Count(kind) != 1) {
            return false;
        }

        editor::SoundGraphMemberRow* row = members.RowFor(members.Model().KeyAt(kind, 0));
        if (row == nullptr || !row->Label()->IsInEditMode()) {
            return false;
        }

        row->Label()->CancelEditMode();
        return scene.Settle();
    };
    REQUIRE(scene.OpenPin(scene.gains[0], "Gain", PinDirection::Input) && scene.Choose(ToVariable));
    CHECK(renames(SoundGraphMemberKind::Variable));
    REQUIRE(scene.OpenPin(multiply, "Out", PinDirection::Output) && scene.Choose(ToOutput));
    CHECK(renames(SoundGraphMemberKind::Output));
}

// 노드 하나면 하나씩 올리기만, 둘 이상이면 함께 쓰는 입력도 보인다. 함께 올리면 이름과 타입이 같은
// 핀이 입력 하나를 쓴다. 남은 핀이 없으면 항목도 없다.
TEST(EditorAudio_SoundGraphPromoteNodeInputs) {
    PromoteScene scene("sound-promote-nodes", "sound-promote-nodes-engine");
    REQUIRE(scene.OpenWithGains("/Game/Sounds/SG_PromoteNodes", 2));
    const usize nodes = scene.NodeCount();
    const Guid one[] = {scene.gains[0]};
    REQUIRE(scene.OpenNodes(one));
    CHECK(scene.Row(AllToInputs) != nullptr && scene.Row(AllToCommon) == nullptr);
    CHECK(scene.Row(ToInput) == nullptr);

    REQUIRE(scene.OpenNodes(scene.gains.View()));
    CHECK(scene.Row(AllToInputs) != nullptr);
    REQUIRE(scene.Choose(AllToCommon));
    // 두 노드의 Gain 핀이 입력 하나를 쓴다. Audio 핀 In은 올릴 수 없어 건너뛴다.
    CHECK(scene.NodeCount() == nodes + 1 && scene.Inputs() == 1);
    CHECK(scene.EdgeCount() == 2 && scene.Canvas().Selection().Count() == 1);
    REQUIRE(scene.OpenNodes(scene.gains.View()));
    CHECK(scene.Row(AllToInputs) == nullptr && scene.Row(AllToCommon) == nullptr);

    scene.Canvas().CloseContextMenu();
    REQUIRE(scene.Canvas().UndoEdit() && scene.Settle());
    CHECK(scene.NodeCount() == nodes && scene.EdgeCount() == 0);
    REQUIRE(scene.OpenNodes(scene.gains.View()) && scene.Choose(AllToInputs));
    CHECK(scene.NodeCount() == nodes + 2 && scene.Inputs() == 2);
    CHECK(scene.EdgeCount() == 2 && scene.Canvas().Selection().Count() == 2);
}

// 읽기 전용이면 항목이 없다. 메뉴를 연 뒤 읽기 전용이 되면 골라도 문서가 그대로다.
TEST(EditorAudio_SoundGraphPromoteReadOnly) {
    PromoteScene scene("sound-promote-read", "sound-promote-read-engine");
    REQUIRE(scene.OpenWithGains("/Game/Sounds/SG_PromoteRead", 2));
    const usize nodes = scene.NodeCount();
    REQUIRE(scene.OpenPin(scene.gains[0], "Gain", PinDirection::Input));
    ui::MenuRow* row = scene.Row(ToInput);
    REQUIRE(row != nullptr);
    auto document = scene.editing.OpenDocument(scene.asset);
    REQUIRE(document);
    document.Value()->SetReadOnly(true);
    row->Invoke();
    REQUIRE(scene.Settle());
    CHECK(scene.NodeCount() == nodes);

    // 남는 항목이 없으면 메뉴가 열리지 않는다.
    (void)scene.OpenPin(scene.gains[0], "Gain", PinDirection::Input);
    CHECK(scene.Row(ToInput) == nullptr && scene.Row(ToVariable) == nullptr);
    REQUIRE(scene.OpenNodes(scene.gains.View()));
    CHECK(scene.Row(AllToInputs) == nullptr && scene.Row(AllToCommon) == nullptr);
    scene.Canvas().CloseContextMenu();
    document.Value()->SetReadOnly(false);
    REQUIRE(scene.Settle());
}

// 창 내용을 놓은 뒤 남은 캔버스의 메뉴에는 올리기 항목이 없다.
TEST(EditorAudio_SoundGraphPromoteAfterRelease) {
    PromoteScene scene("sound-promote-release", "sound-promote-release-engine");
    REQUIRE(scene.OpenWithGains("/Game/Sounds/SG_PromoteRelease", 1));
    const SharedPtr<ui::Element> kept = scene.content.element;
    editor::GraphCanvas* canvas = scene.window->Canvas();
    REQUIRE(canvas != nullptr);
    scene.content.release.Execute();
    scene.content.release = {};
    editor::GraphCanvas* left = EditorScene::FindCanvas(kept.Get());
    REQUIRE(left == nullptr || left == canvas);
    if (left != nullptr) {
        const Name pin = scene.preview.sounds.Intern("Gain");
        (void)left->OpenPinContextMenu({scene.gains[0], pin, PinDirection::Input}, {0, 0});
        CHECK(scene.Row(ToInput) == nullptr);
    }
}

} // namespace sound_graph_editor_promote_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
