#include "../Private/Members/SoundGraphMemberDragOperation.h"
#include "../Private/Members/SoundGraphMemberRow.h"
#include "../Private/Members/SoundGraphMembersSectionRow.h"
#include "../Private/Members/SoundGraphMembersView.h"
#include "SoundGraphEditorTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Text/String.h>
#include <GraphView/GraphCanvasClipboard.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphSessionModel.h>
#include <NodeGraphTools/GraphText.h>
#include <SoundGraphTools/SoundDocumentNodeType.h>
#include <SoundGraphTools/SoundGraphCompiler.h>
#include <SoundGraphTools/SoundGraphNodeRegistry.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/DragEvent.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>

// Members 탭 시험이다(Docs/Design/AudioSystem 3.60a.7절): 목록과 문서, 더하기와 이름 편집, 지운
// 뒤의 선택, 메뉴와 키, 읽기 전용, 그래프에 끌어 놓기, 노드 메뉴 거르기, 붙여넣기 이름, 창을 닫은
// 뒤.
#if ROCKS_WITH_EDITOR_DATA

namespace sound_graph_members_tests_file {

using namespace rocks;
using namespace rocks::sound_graph_editor_test;
using editor::NoSoundGraphMemberKey;
using editor::SoundGraphMemberDragOperation;
using editor::SoundGraphMembersModel;
using editor::SoundGraphMembersView;
using soundgraph::SoundDocumentRole;
using soundgraph::SoundGraphMember;
using soundgraph::SoundGraphMemberKind;

namespace {

constexpr SoundGraphMemberKind Kinds[] = {SoundGraphMemberKind::Input, SoundGraphMemberKind::Output,
                                          SoundGraphMemberKind::Variable};
// 노드가 없는 그래프 자리다.
constexpr Vec2 EmptySpot{4000, 4000};
// 메뉴 거르기 시험 문서의 노드 id 상위 값이다.
constexpr uint64 ProbeIdHigh = 0x534e444d454e5531ull;
constexpr usize ClipboardCapacity = 64 * 1024;

// 메모리 클립보드다(함수가 함수 포인터라 파일 정적 버퍼다). 다른 시험 프로세스의 OS 클립보드와
// 섞이지 않는다.
char ClipboardBytes[ClipboardCapacity];
usize ClipboardSize = 0;

Result<void> ReadMemory(String& output) noexcept {
    output.Clear();
    return output.TryAppend(StringView(ClipboardBytes, ClipboardSize));
}

Result<void> WriteMemory(StringView text) noexcept {
    if (text.ByteCount() > ClipboardCapacity) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (usize at = 0; at < text.ByteCount(); ++at) {
        ClipboardBytes[at] = text.Data()[at];
    }

    ClipboardSize = text.ByteCount();
    return Result<void>::Success();
}

usize CountMenuRows(const ui::Element& element) noexcept {
    usize count = ui::ElementCast<ui::MenuRow>(&element) != nullptr ? 1 : 0;
    for (usize at = 0; at < element.ChildCount(); ++at) {
        count += CountMenuRows(*element.ChildAt(at));
    }

    return count;
}

struct MembersScene : WindowScene {
    using WindowScene::WindowScene;

    bool OpenMembers(StringView path, TypeId type = ObjectTypeIdOf<SoundGraph>()) noexcept {
        if (!ready || !Register() || !OpenNew(path, type)) {
            return false;
        }

        ClipboardSize = 0;
        editor::GraphCanvasClipboard clipboard = Canvas().Clipboard();
        clipboard.platform = {.readClipboardText = &ReadMemory, .writeClipboardText = &WriteMemory};
        Canvas().SetClipboard(clipboard);
        return Settle();
    }

    SoundGraphMembersView& Members() noexcept {
        return *window->Members();
    }

    const SoundGraphMembersModel& Model() noexcept {
        return Members().Model();
    }

    uint64 KeyOf(StringView name) noexcept {
        for (const SoundGraphMemberKind kind : Kinds) {
            for (uint32 at = 0; at < Model().Count(kind); ++at) {
                const uint64 key = Model().KeyAt(kind, at);
                if (Model().Find(key)->name.View() == name) {
                    return key;
                }
            }
        }

        return NoSoundGraphMemberKey;
    }

    // 새 멤버를 만들고 name으로 이름을 확정한다. 돌려주는 값은 그 키다.
    uint64 Add(SoundGraphMemberKind kind, StringView name) noexcept {
        Members().AddMember(kind, 0);
        const uint64 key = Members().SelectedKey();
        if (!Settle() || key == NoSoundGraphMemberKey) {
            return NoSoundGraphMemberKey;
        }

        editor::SoundGraphMemberRow* row = Members().RowFor(key);
        if (row == nullptr || !row->Label()->IsInEditMode()) {
            return NoSoundGraphMemberKey;
        }

        row->Label()->CancelEditMode();
        Members().CommitName(key, name);
        return Settle() && Model().Find(key)->name.View() == name ? key : NoSoundGraphMemberKey;
    }

    bool Key(input::Key key, bool control = false) noexcept {
        ui::KeyChord chord;
        chord.key = key;
        chord.control = control;
        return Members().SendKey(0, input::InputEvent::KeyDown(key), chord).IsHandled() && Settle();
    }

    SharedPtr<SoundGraphMemberDragOperation> Drag(uint64 key, AssetId from) noexcept {
        auto drag = SharedPtr<SoundGraphMemberDragOperation>::TryMake(
            allocator, SharedPtr<ui::TextShaper>(shaper), from, Model().NodesOf(key)[0].node);
        return drag ? drag.Value() : SharedPtr<SoundGraphMemberDragOperation>();
    }

    // 그래프 점을 가리키는 끌기 사건이다.
    ui::DragEvent EventAt(const SharedPtr<SoundGraphMemberDragOperation>& drag, Vec2 graph,
                          ui::KeyChord modifiers) noexcept {
        const Vec2 local = Canvas().View().GraphToPanel(graph);
        ui::PointerEvent pointer{ui::PointerEventType::Move,
                                 Canvas().GetGeometry().render.Apply(local)};
        return {.pointer = pointer, .modifiers = modifiers, .operation = drag};
    }

    // key를 graph 점에 놓는다. 판정이 Accept이고 처리됐으면 참이다.
    bool Drop(uint64 key, Vec2 graph, ui::KeyChord modifiers = {}) noexcept {
        const auto drag = Drag(key, asset);
        if (!drag) {
            return false;
        }

        const ui::DragEvent event = EventAt(drag, graph, modifiers);
        return Canvas().OnDragOver(event) == ui::DragOverReply::Accept && Canvas().OnDrop(event) &&
               Settle();
    }

    // role을 가진 key의 노드 수다.
    usize RoleCount(uint64 key, SoundDocumentRole role) noexcept {
        usize count = 0;
        for (const soundgraph::SoundGraphMemberNode& node : Model().NodesOf(key)) {
            count += node.role == role ? 1 : 0;
        }

        return count;
    }
};

} // namespace

// 구역 셋이 늘 있고 멤버는 문서와 같다. 노드 메뉴로 만든 노드와 되돌리기도 따라간다.
TEST(EditorAudio_SoundGraphMembersFollowDocument) {
    MembersScene scene("sound-members-list", "sound-members-list-engine");
    REQUIRE(scene.OpenMembers("/Game/Sounds/SG_Members"));
    ui::TreeView* tree = scene.Members().Tree();
    REQUIRE(tree != nullptr);
    for (const SoundGraphMemberKind kind : Kinds) {
        CHECK(scene.Model().Count(kind) == 0);
        CHECK(tree->FindIndex(SoundGraphMembersModel::SectionKey(kind)));
    }

    REQUIRE(scene.AddFromMenu("Float Input"));
    CHECK(scene.registration.NeedsFrames());
    REQUIRE(scene.Settle());
    REQUIRE(scene.Model().Count(SoundGraphMemberKind::Input) == 1);
    const uint64 key = scene.Model().KeyAt(SoundGraphMemberKind::Input, 0);
    CHECK(scene.Model().Find(key)->name.View() == "Input");
    CHECK(scene.Members().RowFor(key) != nullptr);

    REQUIRE(scene.Canvas().UndoEdit() && scene.Settle());
    CHECK(scene.Model().Count(SoundGraphMemberKind::Input) == 0);
    CHECK(scene.Members().RowFor(key) == nullptr);
    REQUIRE(scene.Canvas().RedoEdit() && scene.Settle());
    CHECK(scene.Model().Count(SoundGraphMemberKind::Input) == 1);
}

// 더하기는 보기 안에 노드를 만들고 그 멤버를 골라 이름 편집을 연다. 이름 규칙을 지키고, 고친 뒤에도
// 고른 멤버는 그대로다. 되돌리기는 편집마다 한 번이다.
TEST(EditorAudio_SoundGraphMembersAddAndRename) {
    MembersScene scene("sound-members-add", "sound-members-add-engine");
    REQUIRE(scene.OpenMembers("/Game/Sounds/SG_MembersAdd"));
    const usize before = scene.NodeCount();
    auto* section =
        ui::ElementCast<editor::SoundGraphMembersSectionRow>(scene.Members().Tree()->ChildAt(0));
    REQUIRE(section != nullptr && section->AddButton()->GetVisibility() == ui::Visibility::Visible);

    const uint64 first = scene.Add(SoundGraphMemberKind::Input, "Speed");
    const uint64 second = scene.Add(SoundGraphMemberKind::Input, "Angle");
    REQUIRE(first != NoSoundGraphMemberKey && second != NoSoundGraphMemberKey);
    CHECK(scene.NodeCount() == before + 2);
    CHECK(scene.Members().SelectedKey() == second);
    // 이름 순서다.
    CHECK(scene.Model().KeyAt(SoundGraphMemberKind::Input, 0) == second);
    // 새 노드는 보기 안에 있고 서로 겹치지 않는다.
    const auto at = [&scene](uint64 key) noexcept {
        const editor::GraphNodeElement* node =
            scene.Canvas().FindNodeElement(scene.Model().NodesOf(key)[0].node);
        return node != nullptr ? node->GraphPosition() : Vec2{};
    };
    CHECK(!(at(first) == at(second)));
    const Vec2 shown = scene.Canvas().View().GraphToPanel(at(first));
    const Vec2 size = scene.Canvas().GetGeometry().size;
    CHECK(shown.x >= 0 && shown.y >= 0 && shown.x < size.x && shown.y < size.y);

    Text error;
    CHECK(scene.Members().VerifyName(first, "Speed", error));
    CHECK(scene.Members().VerifyName(first, "SPEED", error));
    CHECK(!scene.Members().VerifyName(first, "angle", error));
    CHECK(error.SourcePattern() == "Another member already uses this name");
    CHECK(!scene.Members().VerifyName(first, "", error));
    CHECK(error.SourcePattern() == "The name cannot be empty");

    // 같은 이름을 확정하면 편집이 남지 않는다.
    scene.Members().CommitName(first, "Speed");
    REQUIRE(scene.Settle());
    REQUIRE(scene.Canvas().UndoEdit() && scene.Settle());
    CHECK(scene.KeyOf("Angle") == NoSoundGraphMemberKey);
    CHECK(scene.Model().Find(second)->name.View() == "Input");
    CHECK(scene.Members().SelectedKey() == second);
}

// 지우면 같은 구역의 다음, 없으면 앞 멤버를 고른다. 잘라 붙이면 노드가 돌아온다. 복제는 새
// 이름이다.
TEST(EditorAudio_SoundGraphMembersKeys) {
    MembersScene scene("sound-members-keys", "sound-members-keys-engine");
    REQUIRE(scene.OpenMembers("/Game/Sounds/SG_MembersKeys"));
    const uint64 a = scene.Add(SoundGraphMemberKind::Variable, "A");
    const uint64 b = scene.Add(SoundGraphMemberKind::Variable, "B");
    const uint64 c = scene.Add(SoundGraphMemberKind::Variable, "C");
    REQUIRE(a != 0 && b != 0 && c != 0);

    scene.Members().SelectMember(b);
    CHECK(scene.Key(input::Key::Delete));
    CHECK(scene.KeyOf("B") == NoSoundGraphMemberKey && scene.Members().SelectedKey() == c);
    CHECK(scene.Key(input::Key::Delete));
    CHECK(scene.Members().SelectedKey() == a);

    CHECK(scene.Key(input::Key::D, true));
    const uint64 copy = scene.KeyOf("A_1");
    REQUIRE(copy != NoSoundGraphMemberKey);
    CHECK(scene.Members().SelectedKey() == copy);

    CHECK(scene.Key(input::Key::X, true));
    CHECK(scene.KeyOf("A_1") == NoSoundGraphMemberKey && scene.Members().SelectedKey() == a);
    CHECK(scene.Key(input::Key::V, true));
    CHECK(scene.KeyOf("A_1") != NoSoundGraphMemberKey);
    // 붙인 노드가 골라져 멤버 선택은 풀린다.
    CHECK(scene.Canvas().Selection().Count() == 1);
    CHECK(scene.Members().SelectedKey() == NoSoundGraphMemberKey);

    // F2는 고른 멤버의 이름 편집을 연다. 고른 것이 없으면 키를 받지 않는다.
    CHECK(!scene.Key(input::Key::F2));
    scene.Members().SelectMember(a);
    CHECK(scene.Canvas().Selection().IsEmpty());
    CHECK(scene.Key(input::Key::F2));
    REQUIRE(scene.Members().RowFor(a) != nullptr);
    CHECK(scene.Members().RowFor(a)->Label()->IsInEditMode());
}

// 멤버의 노드를 모두 고르고 보인다. 멤버 선택은 남는다. 그래프에서 고르면 멤버 선택이 풀린다.
TEST(EditorAudio_SoundGraphMembersShowNodes) {
    MembersScene scene("sound-members-show", "sound-members-show-engine");
    REQUIRE(scene.OpenMembers("/Game/Sounds/SG_MembersShow"));
    const uint64 speed = scene.Add(SoundGraphMemberKind::Input, "Speed");
    REQUIRE(speed != 0 && scene.Drop(speed, EmptySpot));
    CHECK(scene.Model().NodesOf(speed).Size() == 2);
    scene.Members().SelectMember(speed);
    CHECK(scene.Canvas().Selection().IsEmpty());
    scene.Members().ShowMember(speed);
    REQUIRE(scene.Settle());
    CHECK(scene.Canvas().Selection().Count() == 2);
    CHECK(scene.Members().SelectedKey() == speed);

    const Guid one[] = {scene.Model().NodesOf(speed)[0].node};
    scene.Canvas().SetSelection(one);
    CHECK(scene.Members().SelectedKey() == NoSoundGraphMemberKey);
}

// 문맥 메뉴와 쓰지 않는 멤버 지우기다. 이어진 멤버는 남는다.
TEST(EditorAudio_SoundGraphMembersMenu) {
    MembersScene scene("sound-members-menu", "sound-members-menu-engine");
    REQUIRE(scene.OpenMembers("/Game/Sounds/SG_MembersMenu"));
    REQUIRE(scene.AddFromMenu("Gain"));
    REQUIRE(scene.Settle());
    const uint64 used = scene.Add(SoundGraphMemberKind::Input, "Used");
    REQUIRE(used != 0 && scene.Add(SoundGraphMemberKind::Input, "Idle") != 0 &&
            scene.Add(SoundGraphMemberKind::Variable, "Kept") != 0);
    CHECK(scene.Members().HasUnused(SoundGraphMemberKind::Input));
    CHECK(!scene.Members().HasUnused(SoundGraphMemberKind::Output));

    // Used를 Gain의 핀에 하나 더 놓아 잇는다.
    Guid gain{};
    for (usize at = 0; at < scene.Canvas().NodeElementCount(); ++at) {
        const editor::GraphNodeElement* node = scene.Canvas().NodeElementAt(at);
        gain = node->Content().title.SourcePattern() == "Gain" ? node->Content().node : gain;
    }

    const Name pin = scene.preview.sounds.Intern("Gain");
    const auto end = scene.Canvas().PinEndpoint({gain, pin, nodegraph::PinDirection::Input});
    REQUIRE(end);
    REQUIRE(scene.Drop(used, scene.Canvas().View().PanelToGraph(*end)));
    CHECK(scene.Model().NodesOf(used).Size() == 2 && scene.EdgeCount() >= 1);

    const auto openAt = [&scene](uint64 key) noexcept {
        ui::TreeView* tree = scene.Members().Tree();
        for (usize at = 0; at < tree->ChildCount(); ++at) {
            const auto* member = ui::ElementCast<editor::SoundGraphMemberRow>(tree->ChildAt(at));
            const auto* section =
                ui::ElementCast<editor::SoundGraphMembersSectionRow>(tree->ChildAt(at));
            if ((member != nullptr && member->Key() == key) ||
                (section != nullptr && section->Key() == key)) {
                const Vec2 point =
                    tree->ChildAt(at)->GetGeometry().render.Apply(Vec2{40.0f, 10.0f});
                for (const auto type : {ui::PointerEventType::Down, ui::PointerEventType::Up}) {
                    ui::PointerEvent event{type, point};
                    event.button = input::MouseButton::Right;
                    if (!scene.app.RoutePointer(event)) {
                        return false;
                    }
                }

                return scene.Paint() && scene.Members().ContextMenu()->IsOpen();
            }
        }

        return false;
    };
    const auto rows = [&scene]() noexcept {
        const ui::Element* menu = scene.Members().ContextMenu()->MenuContent();
        return menu != nullptr ? CountMenuRows(*menu) : usize{0};
    };
    REQUIRE(openAt(used));
    CHECK(scene.Members().SelectedKey() == used);
    CHECK(rows() == 7);
    scene.Members().ContextMenu()->Close();
    REQUIRE(openAt(SoundGraphMembersModel::SectionKey(SoundGraphMemberKind::Input)));
    CHECK(rows() == 2);
    scene.Members().ContextMenu()->Close();

    scene.Members().RemoveUnused(SoundGraphMemberKind::Input);
    REQUIRE(scene.Settle());
    CHECK(scene.KeyOf("Idle") == NoSoundGraphMemberKey && scene.KeyOf("Used") == used);
    CHECK(scene.KeyOf("Kept") != NoSoundGraphMemberKey);
    CHECK(!scene.Members().HasUnused(SoundGraphMemberKind::Input));
}

// 읽기 전용이면 더하기 단추가 없고 편집 명령이 꺼진다. 복사와 이동은 된다.
TEST(EditorAudio_SoundGraphMembersReadOnly) {
    MembersScene scene("sound-members-read", "sound-members-read-engine");
    REQUIRE(scene.OpenMembers("/Game/Sounds/SG_MembersRead"));
    const uint64 speed = scene.Add(SoundGraphMemberKind::Input, "Speed");
    REQUIRE(speed != 0);
    auto document = scene.editing.OpenDocument(scene.asset);
    REQUIRE(document);
    document.Value()->SetReadOnly(true);
    CHECK(scene.registration.NeedsFrames());
    REQUIRE(scene.Settle());
    auto* section =
        ui::ElementCast<editor::SoundGraphMembersSectionRow>(scene.Members().Tree()->ChildAt(0));
    REQUIRE(section != nullptr);
    CHECK(section->AddButton()->GetVisibility() == ui::Visibility::Collapsed);
    REQUIRE(scene.Members().RowFor(speed) != nullptr);
    CHECK(scene.Members().RowFor(speed)->Label()->IsReadOnly());

    scene.Members().SelectMember(speed);
    const ui::CommandList& commands = *scene.Members().Commands();
    for (const Guid id :
         {editor::GenericRenameCommand, editor::GenericDeleteCommand, editor::GenericCutCommand,
          editor::GenericDuplicateCommand, editor::GenericPasteCommand}) {
        CHECK(!commands.IsEnabled(id));
    }

    CHECK(commands.IsEnabled(editor::GenericCopyCommand));
    const usize nodes = scene.NodeCount();
    scene.Members().AddMember(SoundGraphMemberKind::Input, 0);
    scene.Members().CommitName(speed, "Other");
    scene.Members().RemoveUnused(SoundGraphMemberKind::Input);
    CHECK(scene.NodeCount() == nodes && scene.KeyOf("Speed") == speed);
    CHECK(!scene.Drop(speed, EmptySpot));
    scene.Members().ShowMember(speed);
    CHECK(scene.Canvas().Selection().Count() == 1);

    document.Value()->SetReadOnly(false);
    REQUIRE(scene.Settle());
    CHECK(section->AddButton()->GetVisibility() == ui::Visibility::Visible);
}

// 끌어 놓기: 변수는 수식키마다 다른 일을 하고, 출력은 그 노드로 간다. 노드 몸통과 다른 그래프의
// 멤버는 받지 않는다.
TEST(EditorAudio_SoundGraphMembersDrop) {
    MembersScene scene("sound-members-drop", "sound-members-drop-engine");
    REQUIRE(scene.OpenMembers("/Game/Sounds/SG_MembersDrop", ObjectTypeIdOf<SoundGraphPatch>()));
    const uint64 speed = scene.Add(SoundGraphMemberKind::Variable, "Speed");
    const uint64 result = scene.Add(SoundGraphMemberKind::Output, "Result");
    REQUIRE(speed != 0 && result != 0);
    constexpr ui::KeyChord Shift{.shift = true};
    constexpr ui::KeyChord Control{.control = true};
    constexpr ui::KeyChord Alt{.alt = true};

    CHECK(scene.Drop(speed, EmptySpot));
    CHECK(scene.RoleCount(speed, SoundDocumentRole::VariableGet) == 2);
    CHECK(scene.Canvas().Selection().Count() == 1);
    CHECK(scene.Drop(speed, {EmptySpot.x, EmptySpot.y + 400}, Alt));
    CHECK(scene.RoleCount(speed, SoundDocumentRole::VariableGetDelayed) == 1);
    CHECK(scene.Drop(speed, {EmptySpot.x, EmptySpot.y + 800}, Shift));
    CHECK(scene.RoleCount(speed, SoundDocumentRole::VariableSet) == 1);
    // Set은 하나다. 두 번째는 그 노드로 간다.
    const usize nodes = scene.NodeCount();
    scene.Canvas().ClearSelection();
    CHECK(scene.Drop(speed, {EmptySpot.x + 900, EmptySpot.y}, Shift));
    CHECK(scene.NodeCount() == nodes && scene.Canvas().Selection().Count() == 1);
    CHECK(scene.Drop(speed, {EmptySpot.x + 900, EmptySpot.y}, Control));
    CHECK(scene.NodeCount() == nodes && scene.Canvas().Selection().Count() == 3);
    // 함께 누르면 Shift가 먼저다.
    CHECK(scene.Drop(speed, {EmptySpot.x + 900, EmptySpot.y}, {.shift = true, .control = true}));
    CHECK(scene.NodeCount() == nodes && scene.Canvas().Selection().Count() == 1);
    CHECK(scene.Drop(result, {EmptySpot.x + 900, EmptySpot.y}));
    CHECK(scene.NodeCount() == nodes);
    CHECK(scene.Canvas().IsSelected(scene.Model().NodesOf(result)[0].node));

    // 읽는 노드가 없는 변수는 Ctrl로 받지 않고 까닭을 보인다.
    const uint64 unread = scene.Add(SoundGraphMemberKind::Variable, "Unread");
    REQUIRE(unread != 0 && scene.Drop(unread, {EmptySpot.x, EmptySpot.y + 1200}, Shift));
    const Guid reader[] = {scene.Model().NodesOf(unread)[0].role == SoundDocumentRole::VariableGet
                               ? scene.Model().NodesOf(unread)[0].node
                               : scene.Model().NodesOf(unread)[1].node};
    scene.Canvas().SetSelection(reader);
    REQUIRE(scene.Canvas().DeleteSelection().IsSuccess() && scene.Settle());
    const uint64 written = scene.KeyOf("Unread");
    REQUIRE(written != NoSoundGraphMemberKey);
    const auto unreadDrag = scene.Drag(written, scene.asset);
    REQUIRE(unreadDrag);
    const ui::DragEvent toReaders =
        scene.EventAt(unreadDrag, {EmptySpot.x + 900, EmptySpot.y}, Control);
    CHECK(scene.Canvas().OnDragOver(toReaders) == ui::DragOverReply::Reject);
    CHECK(unreadDrag->ShownText().SourcePattern() == "No node reads {Name}");
    CHECK(!scene.Canvas().OnDrop(toReaders));
    CHECK(scene.NodeCount() == nodes + 1);

    const auto drag = scene.Drag(speed, scene.asset);
    const auto other = scene.Drag(speed, FixedId(1));
    REQUIRE(drag && other);
    const editor::GraphNodeElement* body =
        scene.Canvas().FindNodeElement(scene.Model().NodesOf(result)[0].node);
    REQUIRE(body != nullptr);
    const ui::DragEvent onBody = scene.EventAt(drag, body->GraphPosition() + Vec2{12, 6}, {});
    CHECK(scene.Canvas().OnDragOver(onBody) == ui::DragOverReply::Unhandled);
    CHECK(!scene.Canvas().OnDrop(onBody));
    CHECK(drag->Verdict() == ui::DragOverReply::Unhandled);
    const ui::DragEvent foreign = scene.EventAt(other, {EmptySpot.x + 900, EmptySpot.y}, {});
    CHECK(scene.Canvas().OnDragOver(foreign) == ui::DragOverReply::Reject);
    CHECK(other->ShownText().SourcePattern() == "Members cannot be placed in another graph");
    CHECK(!scene.Canvas().OnDrop(foreign));
    CHECK(scene.NodeCount() == nodes + 1);

    // 끄는 사이 지운 멤버는 받지 않는다.
    scene.Members().SelectMember(speed);
    REQUIRE(scene.Key(input::Key::Delete));
    const ui::DragEvent gone = scene.EventAt(drag, {EmptySpot.x + 900, EmptySpot.y}, {});
    CHECK(scene.Canvas().OnDragOver(gone) == ui::DragOverReply::Reject);
    CHECK(!scene.Canvas().OnDrop(gone));
}

// 노드 메뉴에는 컴파일러가 이 문서에 둘 수 없다고 하는 종류와 문서에 이미 있는 하나뿐인 종류가
// 없고, 그 밖의 종류는 모두 있다. 기준은 종류마다 노드 하나를 둔 문서의 컴파일 진단이다.
TEST(EditorAudio_SoundGraphMenuHidesMisplacedTypes) {
    for (const bool patch : {false, true}) {
        MembersScene scene("sound-members-filter", "sound-members-filter-engine");
        REQUIRE(scene.OpenMembers("/Game/Sounds/SG_Filter", patch
                                                                ? ObjectTypeIdOf<SoundGraphPatch>()
                                                                : ObjectTypeIdOf<SoundGraph>()));
        const soundgraph::SoundGraphCatalog& catalog = scene.Members().Catalog();
        const Span<const soundgraph::SoundDocumentNodeType> types =
            soundgraph::SoundDocumentNodeTypes();
        NamePool* names = scene.preview.sounds.Packages().Registry().Names();
        REQUIRE(names != nullptr);
        nodegraph::GraphDocument document(scene.allocator);
        nodegraph::Graph graph(scene.allocator);
        graph.id = Guid{ProbeIdHigh, 0};
        for (usize at = 0; at < types.Size(); ++at) {
            // 부를 Patch가 없는 Patch 노드는 펼칠 수 없다. 두 문서에 모두 둘 수 있는 종류다.
            if (types[at].role == SoundDocumentRole::Patch) {
                continue;
            }

            nodegraph::GraphNode node(scene.allocator);
            node.id = Guid{ProbeIdHigh, at + 1};
            node.type = catalog.FindName(types[at]).Value();
            node.typeSchemaVersion = soundgraph::SoundDocumentNodeVersion;
            auto read = scene.Canvas().Model()->Read();
            REQUIRE(read);
            const nodegraph::RegisteredNodeType* registered =
                read.Value().Registry().FindNodeType(catalog.Domain(), node.type);
            REQUIRE(registered != nullptr);
            REQUIRE(catalog.Schema().WriteNewNodeProperties(
                read.Value().View(), registered->descriptor, nullptr, scene.allocator,
                node.properties.bytes));
            REQUIRE(graph.nodes.TryPushBack(Move(node)));
        }

        nodegraph::GraphDiagnosticList diagnostics(scene.allocator);
        {
            auto read = scene.Canvas().Model()->Read();
            REQUIRE(read);
            document.domain = read.Value().Document().domain;
            document.mainGraph = graph.id;
            REQUIRE(document.graphs.TryPushBack(Move(graph)));
            const soundgraph::SoundGraphCompileInput input{document, read.Value().Registry(),
                                                           catalog,  *names,
                                                           {},       scene.asset.value,
                                                           false,    {},
                                                           {},       {},
                                                           nullptr};
            if (patch) {
                (void)soundgraph::CheckSoundGraphPatch(input, scene.allocator, diagnostics);
            } else {
                (void)soundgraph::CompileSoundGraph(input, scene.allocator, diagnostics);
            }
        }

        const auto refused = [&diagnostics](Guid node) noexcept {
            for (const nodegraph::GraphDiagnostic& each : diagnostics.items) {
                const auto code = static_cast<soundgraph::SoundGraphDiagnosticCode>(each.code);
                if (each.node == node &&
                    (code == soundgraph::SoundGraphDiagnosticCode::PatchOnlyNode ||
                     code == soundgraph::SoundGraphDiagnosticCode::SourceOnlyNode)) {
                    return true;
                }
            }

            return false;
        };
        // 출력과 입력 형식은 문서에 하나뿐이다. 새 문서에는 모노 출력이 이미 있다.
        const auto taken = [&scene](const soundgraph::SoundDocumentNodeType& found,
                                    Name type) noexcept {
            if (found.role != SoundDocumentRole::Output &&
                found.role != SoundDocumentRole::InputFormat) {
                return false;
            }

            auto read = scene.Canvas().Model()->Read();
            if (!read) {
                return false;
            }

            for (const nodegraph::Graph& each : read.Value().Document().graphs) {
                for (const nodegraph::GraphNode& node : each.nodes) {
                    if (node.type == type) {
                        return true;
                    }
                }
            }

            return false;
        };
        REQUIRE(scene.Canvas().OpenActionMenu({400, 300}, {}));
        const editor::GraphActionMenu* menu = scene.Canvas().OpenedActionMenu();
        REQUIRE(menu != nullptr);
        usize hidden = 0;
        for (usize at = 0; at < types.Size(); ++at) {
            const Name type = catalog.FindName(types[at]).Value();
            bool listed = false;
            for (usize entry = 0; entry < menu->EntryCount() && !listed; ++entry) {
                listed = menu->EntryAt(entry).nodeType == type;
            }

            const bool misplaced = refused(Guid{ProbeIdHigh, at + 1});
            CHECK(listed == !(misplaced || taken(types[at], type)));
            hidden += misplaced ? 1 : 0;
        }

        CHECK(hidden > 0 && hidden < types.Size());
        scene.Canvas().CloseActionMenu();
    }
}

// 값 출력을 복사해 붙이면 새 이름을 받고, 입력을 붙이면 같은 입력의 노드가 하나 더 생긴다.
TEST(EditorAudio_SoundGraphMembersPasteNames) {
    MembersScene scene("sound-members-paste", "sound-members-paste-engine");
    REQUIRE(scene.OpenMembers("/Game/Sounds/SG_MembersPaste", ObjectTypeIdOf<SoundGraphPatch>()));
    const uint64 result = scene.Add(SoundGraphMemberKind::Output, "Result");
    const uint64 speed = scene.Add(SoundGraphMemberKind::Input, "Speed");
    REQUIRE(result != 0 && speed != 0);
    scene.Members().SelectMember(result);
    REQUIRE(scene.Key(input::Key::C, true) && scene.Key(input::Key::V, true));
    CHECK(scene.KeyOf("Result") == result && scene.KeyOf("Result_1") != NoSoundGraphMemberKey);
    scene.Members().SelectMember(speed);
    REQUIRE(scene.Key(input::Key::C, true) && scene.Key(input::Key::V, true));
    CHECK(scene.Model().NodesOf(speed).Size() == 2);
    CHECK(scene.KeyOf("Speed_1") == NoSoundGraphMemberKey);
}

// Set 노드를 복제하면 새 Set은 생기지 않고 알림이 뜬다. Get은 하나 더 생긴다.
TEST(EditorAudio_SoundGraphMembersKeepOneSetter) {
    MembersScene scene("sound-members-setter", "sound-members-setter-engine");
    REQUIRE(scene.OpenMembers("/Game/Sounds/SG_MembersSetter"));
    const uint64 speed = scene.Add(SoundGraphMemberKind::Variable, "Speed");
    REQUIRE(speed != 0 && scene.Drop(speed, EmptySpot, {.shift = true}));
    Array<Guid> both(scene.allocator);
    for (const soundgraph::SoundGraphMemberNode& node : scene.Model().NodesOf(speed)) {
        REQUIRE(both.TryPushBack(node.node));
    }

    REQUIRE(both.Size() == 2);
    scene.Canvas().SetSelection(both.View());
    const usize notices = scene.list->Count();
    REQUIRE(scene.Canvas().DuplicateSelection() && scene.Settle());
    CHECK(scene.RoleCount(speed, SoundDocumentRole::VariableSet) == 1);
    CHECK(scene.RoleCount(speed, SoundDocumentRole::VariableGet) == 2);
    REQUIRE(scene.list->Count() == notices + 1);
    CHECK(scene.list->Item(notices)->TextElement()->GetText() ==
          "A variable can have only one Set node. The extra Set nodes were not pasted.");
}

// 이름 칸에 쓰고 확정하면 멤버의 이름이 바뀐다. 겹치는 이름은 칸의 검사가 막는다.
TEST(EditorAudio_SoundGraphMembersNameField) {
    MembersScene scene("sound-members-field", "sound-members-field-engine");
    REQUIRE(scene.OpenMembers("/Game/Sounds/SG_MembersField"));
    const uint64 speed = scene.Add(SoundGraphMemberKind::Input, "Speed");
    const uint64 angle = scene.Add(SoundGraphMemberKind::Input, "Angle");
    REQUIRE(speed != 0 && angle != 0);
    ui::InlineEditableText* label = scene.Members().RowFor(speed)->Label();
    const auto type = [&](StringView text) noexcept {
        label->EnterEditingMode(0);
        if (!scene.Paint() || !label->IsInEditMode() || !label->Box()->Editor().SetText(text)) {
            return false;
        }

        (void)label->Box()->Editor().SendKey(0, input::InputEvent::KeyDown(input::Key::Enter),
                                             {.key = input::Key::Enter});
        return scene.Settle();
    };
    REQUIRE(type("Pace"));
    CHECK(scene.KeyOf("Pace") == speed);
    label = scene.Members().RowFor(speed)->Label();
    (void)type("Angle");
    CHECK(scene.Model().Find(speed)->name.View() == "Pace");
}

// 창을 닫은 뒤에는 목록이 비고 남은 요소의 조작은 아무 일도 하지 않는다.
TEST(EditorAudio_SoundGraphMembersAfterRelease) {
    MembersScene scene("sound-members-release", "sound-members-release-engine");
    REQUIRE(scene.OpenMembers("/Game/Sounds/SG_MembersRelease"));
    const uint64 speed = scene.Add(SoundGraphMemberKind::Input, "Speed");
    REQUIRE(speed != 0);
    const auto drag = scene.Drag(speed, scene.asset);
    REQUIRE(drag);
    scene.Members().AddMember(SoundGraphMemberKind::Variable, 0);
    const ui::DragEvent event = scene.EventAt(drag, EmptySpot, {});
    scene.content.release.Execute();
    SoundGraphMembersView& members = scene.Members();
    CHECK(!members.NeedsUpdate() && !members.CanEdit());
    CHECK(members.Model().Count(SoundGraphMemberKind::Input) == 0);
    members.AddMember(SoundGraphMemberKind::Input, 0);
    members.CommitName(speed, "Other");
    members.SelectMember(speed);
    members.ShowMember(speed);
    members.Update();
    CHECK(!members.Commands()->IsEnabled(editor::GenericPasteCommand));
    CHECK(scene.Canvas().OnDragOver(event) == ui::DragOverReply::Unhandled);
    CHECK(scene.Paint());
}

} // namespace sound_graph_members_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
