#include "OutlinerView.h"

#include "../LevelEditorLog.h"
#include "OutlinerActorPicker.h"
#include "OutlinerPickerRow.h"
#include "OutlinerViewWarnings.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/ActorAttachCheck.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <UiCore/FocusCause.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuHeading.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Menus/MenuSeparator.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextLabel.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// Actor Options self-check다(Docs/Design/RocksStrata 36.4절 PA4b — 셸
// self-test의 Outliner 레벨 흐름에서): 문맥 메뉴를 실제로 열어 "Actor Options" 머리와 행(자식:
// Attach To·Detach 켜짐, 부모: Select Immediate Children·Detach 꺼짐)을 보고, Detach 행을 눌러 떼고
// Undo로 되돌린다. 셋째 Actor로 Attach To 하위 메뉴를 열어 "None" 행·선택기 후보(자기·자손·이미
// 부모 빠짐)를 보고, 검색 상자 초점·글자 입력으로 거른 뒤 Enter로 붙이고 되돌린다.
namespace rocks::editor {

namespace {

constexpr StringView ActorOptionsSelfTestHeading = "Actor Options";
constexpr StringView ActorOptionsSelfTestChildren = "Select Immediate Children";
constexpr StringView ActorOptionsSelfTestEdit = "Edit";
constexpr StringView ActorOptionsSelfTestVisibility = "Visibility";
constexpr StringView ActorOptionsSelfTestAttachTo = "Attach To";
constexpr StringView ActorOptionsSelfTestDetach = "Detach";
constexpr StringView ActorOptionsSelfTestNone = "None";
// 메뉴에서 Actor Options 바로 앞 행이다(Asset Options 묶음 끝).
constexpr StringView ActorOptionsSelfTestBefore = "Place Actor";
// 검색 글이다(부모 label "SelfTestParent"의 대소문자 다른 부분 글).
constexpr StringView ActorOptionsSelfTestSearch = "parent";
// 부모 label이다(레벨 흐름이 바꾼 이름 — 선택기 행 이름).
constexpr StringView ActorOptionsSelfTestParentName = "SelfTestParent";
// 하위 메뉴 열림 캡처 파일 이름이다.
constexpr StringView ActorOptionsSelfTestCapture = "OutlinerAttachToMenu.ppm";
// 끝에서 되돌릴 기록 상한이다(셋째 Actor·선택·부착 단계 — 끝없이 돌지 않게).
constexpr usize ActorOptionsSelfTestMaxUndo = 32;

// 메뉴 안의 보이는 항목 하나다(행·머리·구분선 가운데 하나).
struct ActorOptionsSelfTestItem {
    ui::MenuRow* row = nullptr;
    ui::MenuHeading* heading = nullptr;
    bool separator = false;
};

// root 아래 메뉴 항목을 그린 차례로 모은다(행 안으로는 들어가지 않는다).
bool CollectActorOptionsSelfTestItems(ui::Element* root,
                                      Array<ActorOptionsSelfTestItem>& out) noexcept {
    if (root == nullptr) {
        return true;
    }

    if (auto* row = ui::ElementCast<ui::MenuRow>(root); row != nullptr) {
        return static_cast<bool>(out.TryPushBack({.row = row}));
    }

    if (auto* heading = ui::ElementCast<ui::MenuHeading>(root); heading != nullptr) {
        return static_cast<bool>(out.TryPushBack({.heading = heading}));
    }

    if (ui::ElementCast<ui::MenuSeparator>(root) != nullptr) {
        return static_cast<bool>(out.TryPushBack({.separator = true}));
    }

    for (usize i = 0; i < root->ChildCount(); ++i) {
        if (!CollectActorOptionsSelfTestItems(root->ChildAt(i), out)) {
            return false;
        }
    }

    return true;
}

// root 아래 첫 글자 레이블의 글이다(머리 글 — 없으면 빈 글).
StringView ActorOptionsSelfTestFirstText(ui::Element* root) noexcept {
    if (root == nullptr) {
        return {};
    }

    if (auto* label = ui::ElementCast<ui::TextLabel>(root); label != nullptr) {
        return label->GetText();
    }

    for (usize i = 0; i < root->ChildCount(); ++i) {
        if (const StringView text = ActorOptionsSelfTestFirstText(root->ChildAt(i));
            !text.IsEmpty()) {
            return text;
        }
    }

    return {};
}

ui::MenuRow* FindActorOptionsSelfTestRow(Span<const ActorOptionsSelfTestItem> items,
                                         StringView label) noexcept {
    for (const ActorOptionsSelfTestItem& item : items) {
        if (item.row != nullptr && item.row->LabelText() == label) {
            return item.row;
        }
    }

    return nullptr;
}

// "Actor Options" 머리 바로 다음 행들이 rows이고 머리 앞이 구분선과 Place Actor 행(앞 묶음 끝 —
// 묶음 사이 구분선은 MenuBuilder가 넣는다), 행들 뒤가 묶음 끝(구분선·끝)인지다.
bool ActorOptionsSelfTestSectionIs(Span<const ActorOptionsSelfTestItem> items,
                                   Span<const StringView> rows) noexcept {
    for (usize at = 0; at < items.Size(); ++at) {
        if (items[at].heading == nullptr ||
            !EqualsIgnoringAsciiCase(ActorOptionsSelfTestFirstText(items[at].heading),
                                     ActorOptionsSelfTestHeading)) {
            continue;
        }

        if (at < 2 || !items[at - 1].separator || items[at - 2].row == nullptr ||
            items[at - 2].row->LabelText() != ActorOptionsSelfTestBefore ||
            at + 1 + rows.Size() > items.Size()) {
            return false;
        }

        for (usize i = 0; i < rows.Size(); ++i) {
            const ActorOptionsSelfTestItem& item = items[at + 1 + i];
            if (item.row == nullptr || item.row->LabelText() != rows[i]) {
                return false;
            }
        }

        const usize end = at + 1 + rows.Size();
        return end == items.Size() || items[end].separator;
    }

    return false;
}

// 보인 메뉴 항목을 Info로 남긴다(구조 검사 실패 — 조용한 실패 금지).
void LogActorOptionsSelfTestItems(Span<const ActorOptionsSelfTestItem> items) noexcept {
    for (const ActorOptionsSelfTestItem& item : items) {
        const StringView text = item.row != nullptr ? item.row->LabelText()
                                : item.separator    ? StringView("|")
                                                    : ActorOptionsSelfTestFirstText(item.heading);
        Log::Info(LogLevelEditor, "Outliner menu item '{Text}' (row {Row}, heading {Heading})",
                  text, item.row != nullptr, item.heading != nullptr);
    }
}

// "Actor Options" 머리가 있는지다(빈 자리 메뉴에는 없다 — STD188).
bool ActorOptionsSelfTestHasHeading(Span<const ActorOptionsSelfTestItem> items) noexcept {
    for (const ActorOptionsSelfTestItem& item : items) {
        if (item.heading != nullptr &&
            EqualsIgnoringAsciiCase(ActorOptionsSelfTestFirstText(item.heading),
                                    ActorOptionsSelfTestHeading)) {
            return true;
        }
    }

    return false;
}

// root 아래에서 이름이 name인 첫 선택기 행이다(없으면 null).
OutlinerPickerRow* FindActorOptionsSelfTestPickerRow(ui::Element* root, StringView name) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (auto* row = ui::ElementCast<OutlinerPickerRow>(root);
        row != nullptr && row->Name() == name) {
        return row;
    }

    for (usize i = 0; i < root->ChildCount(); ++i) {
        if (OutlinerPickerRow* found = FindActorOptionsSelfTestPickerRow(root->ChildAt(i), name)) {
            return found;
        }
    }

    return nullptr;
}

// root 아래 첫 Attach To 선택기다(없으면 null).
OutlinerActorPicker* FindActorOptionsSelfTestPicker(ui::Element* root) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (auto* picker = ui::ElementCast<OutlinerActorPicker>(root); picker != nullptr) {
        return picker;
    }

    for (usize i = 0; i < root->ChildCount(); ++i) {
        if (OutlinerActorPicker* found = FindActorOptionsSelfTestPicker(root->ChildAt(i))) {
            return found;
        }
    }

    return nullptr;
}

} // namespace

bool OutlinerView::CheckActorOptions(ObjectHandle parent, ObjectHandle child,
                                     const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogLevelEditor, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    };
    WorldDocument* document = session_.Document();
    World* world = session_.GetWorld();
    ui::Application* application = ui::Application::Find(*this);
    if (!expect(document != nullptr && world != nullptr && contextMenu_ && levelCommands_ &&
                    application != nullptr,
                "the Actor Options check has an open level, a context menu, the level "
                "commands and an application")) {
        return false;
    }

    const usize undoBefore = document->History().UndoCount();
    const auto select = [this](ObjectHandle actor) noexcept {
        const ObjectHandle only[] = {actor};
        WarnOutlinerCommand(OutlinerActions::Select(Target(), only), "select a self-test actor");
        FlushRebuild();
    };
    Array<ActorOptionsSelfTestItem> items(allocator_);
    const auto openMenu = [&]() noexcept {
        items.Clear();
        if (contextMenu_->IsOpen()) {
            contextMenu_->Close();
        }

        return contextMenu_->OpenAt(Vec2{}, 0, ui::FocusCause::Pointer).IsOk() &&
               CollectActorOptionsSelfTestItems(contextMenu_->MenuContent(), items);
    };
    const auto closeMenu = [this]() noexcept {
        if (contextMenu_->IsOpen()) {
            contextMenu_->Close();
        }
    };

    // 고른 레벨 Actor가 없으면(빈 자리 메뉴) Actor Options 묶음이 없다.
    WarnOutlinerCommand(OutlinerActions::Select(Target(), {}), "clear the selection");
    FlushRebuild();
    expect(openMenu() && !items.IsEmpty() && !ActorOptionsSelfTestHasHeading(items.View()),
           "the menu without a selected actor has no Actor Options section");
    closeMenu();

    // 붙은 자식: Attach To·Detach(켜짐), 자식이 없어 Select Immediate Children은 없다.
    select(child);
    const StringView childRows[] = {ActorOptionsSelfTestEdit, ActorOptionsSelfTestVisibility,
                                    ActorOptionsSelfTestAttachTo, ActorOptionsSelfTestDetach};
    if (!expect(
            openMenu() && ActorOptionsSelfTestSectionIs(items.View(), childRows),
            "the attached actor menu has the Actor Options heading with Edit, Visibility, Attach "
            "To and Detach after Place Actor")) {
        LogActorOptionsSelfTestItems(items.View());
    }

    ui::MenuRow* detachRow = FindActorOptionsSelfTestRow(items.View(), ActorOptionsSelfTestDetach);
    ui::MenuRow* attachRow =
        FindActorOptionsSelfTestRow(items.View(), ActorOptionsSelfTestAttachTo);
    expect(detachRow != nullptr && detachRow->IsEnabled() && attachRow != nullptr &&
               attachRow->HasSubMenu(),
           "Detach is enabled and Attach To is a submenu for an attached actor");

    // 자식 있는 부모: Select Immediate Children이 있고 Detach는 꺼져 있다.
    closeMenu();
    select(parent);
    const StringView parentRows[] = {ActorOptionsSelfTestChildren, ActorOptionsSelfTestEdit,
                                     ActorOptionsSelfTestVisibility, ActorOptionsSelfTestAttachTo,
                                     ActorOptionsSelfTestDetach};
    if (!expect(openMenu() && ActorOptionsSelfTestSectionIs(items.View(), parentRows),
                "the parent menu has Select Immediate Children, Edit, Visibility, Attach To and "
                "Detach")) {
        LogActorOptionsSelfTestItems(items.View());
    }

    detachRow = FindActorOptionsSelfTestRow(items.View(), ActorOptionsSelfTestDetach);
    expect(detachRow != nullptr && !detachRow->IsEnabled(),
           "Detach is disabled when no selected actor is attached");

    // H·Ctrl+H다(Outliner 명령 목록): 고른 부모와 자손이 숨고 Show All로 모두 보인다.
    const auto isHidden = [world](ObjectHandle actor) noexcept {
        return world->IsActorTemporarilyHiddenInEditor(actor);
    };
    closeMenu();
    const bool hideHandled = levelCommands_->Process({.key = input::Key::H}, false);
    expect(hideHandled && isHidden(parent) && isHidden(child),
           "the H key hides the selected actor and its children");
    const bool showHandled =
        levelCommands_->Process({.key = input::Key::H, .control = true}, false);
    expect(showHandled && !isHidden(parent) && !isHidden(child), "Ctrl+H shows every actor again");
    Step(true);
    Step(true);
    FlushRebuild();
    expect(!isHidden(parent) && !isHidden(child),
           "undo restores the visibility from before the H key");

    // Detach 행을 누르면 떼어지고(범위 하나) Undo로 다시 붙는다.
    closeMenu();
    select(child);
    detachRow = openMenu() ? FindActorOptionsSelfTestRow(items.View(), ActorOptionsSelfTestDetach)
                           : nullptr;
    const usize undoBeforeDetach = document->History().UndoCount();
    if (detachRow != nullptr) {
        detachRow->Invoke();
    }

    closeMenu();
    FlushRebuild();
    expect(detachRow != nullptr && AttachParentActor(*world, child).IsNull() &&
               document->History().UndoCount() == undoBeforeDetach + 1 &&
               document->History().NextUndoTitle() == OutlinerActions::DetachTitle,
           "the Detach menu row detaches the selected actor in one step");
    Step(true);
    FlushRebuild();
    expect(AttachParentActor(*world, child) == parent, "undo attaches the detached actor again");

    // 셋째 Actor(루트 있는 빈 Actor — label이 없어 타입 이름으로 보인다)를 열린 레벨에 둔다.
    const auto header = [this, document]() noexcept {
        return CommandHeader{.requestId = ++requestId_,
                             .document = document->Id(),
                             .expectedRevision = document->Revision()};
    };
    SpawnParams params;
    params.level = session_.Level();
    const CommandResult spawned =
        session_.StructureCommands().SpawnActor(header(), ObjectTypeIdOf<Actor>(), params);
    WarnOutlinerCommand(spawned, "spawn the third self-test actor");
    ObjectHandle third{};
    if (spawned.status == CommandStatus::Success) {
        const CommandResult rooted = session_.StructureCommands().AddComponent(
            header(), spawned.created, ObjectTypeIdOf<SceneComponent>());
        WarnOutlinerCommand(rooted, "add the root of the third self-test actor");
        third = rooted.status == CommandStatus::Success ? spawned.created : ObjectHandle{};
    }

    FlushRebuild();
    expect(!third.IsNull() && model_.ItemCount() == 3, "the third self-test actor is listed");

    // 붙은 자식의 Attach To: 맨 위 "None"(켜짐), 후보는 셋째뿐(자기·이미 부모 빠짐).
    select(child);
    ui::MenuRow* attachTo =
        openMenu() ? FindActorOptionsSelfTestRow(items.View(), ActorOptionsSelfTestAttachTo)
                   : nullptr;
    Array<ActorOptionsSelfTestItem> subItems(allocator_);
    // 키보드로 연다(첫 행에 초점 — 선택기만 있으면 초점 줄 행이 없어 NotFound지만 하위 메뉴는
    // 열린다).
    const auto openSub = [&subItems](ui::MenuRow* row) noexcept {
        subItems.Clear();
        if (row == nullptr || !row->HasSubMenu()) {
            return false;
        }

        (void)row->OpenSubMenuFocused(0);
        return row->IsOpen() && CollectActorOptionsSelfTestItems(row->MenuContent(), subItems);
    };
    const bool subOpened = openSub(attachTo);
    OutlinerActorPicker* picker =
        subOpened ? FindActorOptionsSelfTestPicker(attachTo->MenuContent()) : nullptr;
    expect(subOpened && !subItems.IsEmpty() && subItems[0].row != nullptr &&
               subItems[0].row->LabelText() == ActorOptionsSelfTestNone &&
               subItems[0].row->IsEnabled(),
           "the Attach To submenu of an attached actor starts with an enabled None row");
    expect(picker != nullptr && picker->Candidates().Size() == 1 &&
               picker->Candidates()[0].actor == third,
           "the Attach To picker leaves out the actor itself and its parent");

    // "None"을 누르면 Detach와 같다(되돌린다).
    const usize undoBeforeNone = document->History().UndoCount();
    if (subOpened && subItems[0].row != nullptr) {
        subItems[0].row->Invoke();
    }

    closeMenu();
    FlushRebuild();
    expect(AttachParentActor(*world, child).IsNull() &&
               document->History().UndoCount() == undoBeforeNone + 1,
           "the None row detaches the selected actor");
    Step(true);
    FlushRebuild();

    // 붙지 않은 셋째: "None"이 없고 후보는 자식·부모(이름 순 — label 없는 자식은 타입 이름
    // "Actor"). 다음 프레임 초점은 검색 상자다. 붙이는 길 셋(행 누름·검색 상자 Enter·목록 Enter)을
    // 하나씩 해 보고 되돌린다.
    select(third);
    const uint32 user = application->LastInputUser();
    // 메뉴·Attach To 하위 메뉴를 다시 열고 선택기 초점 일을 한다(선택기 — 없으면 null).
    const auto openPicker = [&]() noexcept -> OutlinerActorPicker* {
        // 앞 검사가 둔 포인터가 메뉴 행 위에 있으면 다음 프레임에 그 행의 하위 메뉴가 대신 열린다.
        // 메뉴 밖(창 왼쪽 위)으로 옮긴다.
        (void)application->RoutePointer({.type = ui::PointerEventType::Move, .position = Vec2{}});
        attachTo = openMenu()
                       ? FindActorOptionsSelfTestRow(items.View(), ActorOptionsSelfTestAttachTo)
                       : nullptr;
        OutlinerActorPicker* opened =
            openSub(attachTo) ? FindActorOptionsSelfTestPicker(attachTo->MenuContent()) : nullptr;
        if (opened != nullptr) {
            opened->RunPendingFocus();
        }

        return opened;
    };
    // 검색 상자에 글자를 넣는다(초점 있는 상자로 — 늦춘 바뀜 알림이 부르는 SetSearch를 상자 글로
    // 바로 부른다).
    const auto typeSearch = [&](OutlinerActorPicker& target) noexcept {
        bool typed = true;
        for (usize i = 0; i < ActorOptionsSelfTestSearch.ByteCount(); ++i) {
            const auto routed = application->RouteKey(
                user, input::InputEvent::Text(static_cast<uint32>(
                          static_cast<unsigned char>(ActorOptionsSelfTestSearch.Data()[i]))));
            typed = typed && routed && routed.Value();
        }

        if (target.Search() != nullptr) {
            target.SetSearch(target.Search()->GetText());
        }

        return typed;
    };
    const auto pressEnter = [&]() noexcept {
        const auto pressed =
            application->RouteKey(user, input::InputEvent::KeyDown(input::Key::Enter));
        (void)application->RouteKey(user, input::InputEvent::KeyUp(input::Key::Enter));
        return pressed && pressed.Value();
    };
    // 붙었고(메뉴 닫힘·범위 하나) Undo로 되돌린다.
    const auto attachedOnce = [&](usize undoBeforeAttach) noexcept {
        FlushRebuild();
        const bool attached = !contextMenu_->IsOpen() &&
                              AttachParentActor(*world, third) == parent &&
                              document->History().UndoCount() == undoBeforeAttach + 1 &&
                              document->History().NextUndoTitle() == OutlinerActions::AttachTitle;
        closeMenu();
        if (attached) {
            Step(true);
            FlushRebuild();
        }

        return attached && AttachParentActor(*world, third).IsNull();
    };

    picker = openPicker();
    expect(picker != nullptr &&
               FindActorOptionsSelfTestRow(subItems.View(), ActorOptionsSelfTestNone) == nullptr,
           "the Attach To submenu has no None row when nothing selected is attached");
    expect(picker != nullptr && picker->Candidates().Size() == 2 &&
               picker->Candidates()[0].actor == child && picker->Candidates()[1].actor == parent,
           "the Attach To picker lists the other actors by name");
    if (picker != nullptr) {
        const SharedPtr<ui::Element> focus = application->GetFocus(user);
        expect(!picker->IsFocusPending() && focus && picker->Search() != nullptr &&
                   focus->IsWithin(*picker->Search()),
               "the Attach To search box takes the keyboard focus a frame after opening");
        expect(typeSearch(*picker) && picker->Candidates().Size() == 1 &&
                   picker->Candidates()[0].actor == parent,
               "typing in the Attach To search box filters the candidates");
        // 캡처가 셸 프레임을 그려 행이 배치된다 — 그 자리를 실제로 누른다(UE 행 누름 고름).
        if (context.capture.IsBound()) {
            expect(context.capture.Execute(ActorOptionsSelfTestCapture),
                   "the Attach To submenu is captured");
            OutlinerPickerRow* row =
                FindActorOptionsSelfTestPickerRow(picker->List(), ActorOptionsSelfTestParentName);
            const auto bounds = row != nullptr ? row->GetGeometry().WindowBounds()
                                               : Result<Box2<float>>::Failure(ErrorCode::NotFound);
            const usize undoBeforeClick = document->History().UndoCount();
            bool clicked = false;
            if (bounds) {
                const Vec2 point = bounds.Value().Center();
                const auto down = application->RoutePointer(
                    {.type = ui::PointerEventType::Down, .position = point});
                const auto up = application->RoutePointer(
                    {.type = ui::PointerEventType::Up, .position = point});
                clicked = down && up;
            }

            expect(clicked && attachedOnce(undoBeforeClick),
                   "clicking an Attach To candidate closes the menu and attaches in one step");
        } else {
            Log::Info(LogLevelEditor,
                      "The Attach To candidate click is not checked without a capture (no frame)");
            closeMenu();
        }
    }

    // 후보 하나가 남은 검색 상자의 Enter(UE FActorPickingMode::OnFilterTextCommited).
    picker = openPicker();
    const usize undoBeforeSearch = document->History().UndoCount();
    expect(picker != nullptr && typeSearch(*picker) && pressEnter() &&
               attachedOnce(undoBeforeSearch),
           "Enter in the search box with one candidate closes the menu and attaches in one step");

    // 목록에서 고르고 Enter(UE STableViewBase Enter).
    picker = openPicker();
    ui::ListView* list = picker != nullptr ? picker->List() : nullptr;
    const SharedPtr<ui::Element> listRef = list != nullptr && list->Parent() != nullptr
                                               ? list->Parent()->FindChild(list)
                                               : SharedPtr<ui::Element>{};
    const bool listChosen = listRef &&
                            application->SetFocus(user, listRef, ui::FocusCause::Navigation) &&
                            list->SetItemSelection(OutlinerActorPicker::KeyOfIndex(1), true);
    const usize undoBeforeList = document->History().UndoCount();
    expect(listChosen && pressEnter() && attachedOnce(undoBeforeList),
           "Enter on a chosen list candidate closes the menu and attaches in one step");

    closeMenu();
    // 셋째 Actor·선택·부착 기록을 모두 되돌린다(처음의 부착·선택으로).
    for (usize step = 0; step < ActorOptionsSelfTestMaxUndo &&
                         document->History().UndoCount() > undoBefore && CanStep(true);
         ++step) {
        Step(true);
    }

    FlushRebuild();
    expect(document->History().UndoCount() == undoBefore && model_.ItemCount() == 2 &&
               AttachParentActor(*world, child) == parent && document->Selection().Count() == 1 &&
               document->Selection().Contains(child),
           "undo removes the third actor and restores the attachment and selection");
    return passed;
}

} // namespace rocks::editor
