#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Sync.h>
#include <PlatformWindow/Window.h>
#include <PlatformWindowTestFixtures/AccessibilityClient.h>
#include <TestSupport/Test.h>

// 숨긴 창에 실제 OS 접근성 클라이언트를 붙여, 발행한 스냅샷이 그대로 읽히고 동작이 큐로 오는지
// 본다(Docs/Design/UiToolkit 53.14.7절). 접근성 backend가 없는 플랫폼은 Unsupported를 단언한다.
namespace rocks::platform::accessibilitywindowtests {

using testing::AccessibilityClient;
using testing::AccessibilityClientEvent;
using testing::AccessibilityScript;

constexpr uint32 WindowWidth = 320;
constexpr uint32 WindowHeight = 200;
constexpr usize ReaderCount = 4;
constexpr usize ReadsPerClient = 12;

// 시험이 바꾸는 앱 상태다. 스냅샷은 이 값에서 만든다.
struct AppState {
    bool muted = false;
    double volume = 0.25;
    uint32 selectedRow = 0;
    bool menuOpen = false;
    bool warning = true;
    // 초점이 있는 노드의 번호다.
    uint32 focused = 0;
    uint32 presses = 0;
    // 발행한 횟수다.
    uint32 serial = 0;
};

enum NodeId : uint32 {
    WindowNode = AccessibilitySnapshot::RootId,
    SaveNode,
    MuteNode,
    VolumeNode,
    NameNode,
    SecretNode,
    ListNode,
    FirstRowNode,
    SecondRowNode,
    LockedNode,
    WarningNode,
    MenuNode,
    HiddenNode
};

// 시험용 앱이다: 요청을 실행해 상태를 바꾸고, 바뀌었으면 발행한다. 창 스레드에서만 쓴다.
class TestApp {
public:
    TestApp(Allocator& allocator, Window& window) noexcept
        : name(allocator), requests_(allocator), allocator_(allocator), window_(window) {
        CHECK(name.TryAssign("Rocky"));
    }

    void Frame() noexcept {
        requests_.Clear();
        CHECK(window_.TakeAccessibilityRequests(requests_));
        for (const AccessibilityRequest& request : requests_) {
            Execute(request);
        }

        if (window_.IsAccessibilityActive() && (dirty || !requests_.IsEmpty() || everyFrame)) {
            ++state.serial;
            window_.PublishAccessibility(Build());
            dirty = false;
        }
    }

    UniquePtr<AccessibilitySnapshot> Build() noexcept {
        auto made = UniquePtr<AccessibilitySnapshot>::TryMake(allocator_, allocator_);
        CHECK(made);
        AccessibilitySnapshot& snapshot = *made.Value();
        AccessibilityNode root = Node(WindowNode, "Main", AccessibilityRole::Window, 0);
        root.bounds = {{0, 0}, {static_cast<int32>(WindowWidth), static_cast<int32>(WindowHeight)}};
        const usize rootIndex = Add(snapshot, Move(root), IndexNone);
        AccessibilityNode save = Node(SaveNode, "Save", AccessibilityRole::Button, 1);
        save.className = "Button";
        save.actions.Add(AccessibilityAction::Invoke);
        save.actions.Add(AccessibilityAction::Focus);
        CHECK(save.description.TryAssign("Saves the \xED\x95\x9C\xEA\xB8\x80 file"));
        save.focusable = true;
        Add(snapshot, Move(save), rootIndex);
        AccessibilityNode mute = Node(MuteNode, "Mute", AccessibilityRole::CheckBox, 2);
        mute.toggle = state.muted ? AccessibilityToggle::On : AccessibilityToggle::Off;
        mute.actions.Add(AccessibilityAction::Toggle);
        Add(snapshot, Move(mute), rootIndex);
        AccessibilityNode volume = Node(VolumeNode, "Volume", AccessibilityRole::Slider, 3);
        volume.valueKind = AccessibilityValueKind::Number;
        volume.number = state.volume;
        volume.maximum = 1.0;
        volume.step = 0.125;
        volume.actions.Add(AccessibilityAction::SetNumber);
        Add(snapshot, Move(volume), rootIndex);
        AccessibilityNode edit = Node(NameNode, "Name", AccessibilityRole::TextEdit, 4);
        edit.valueKind = AccessibilityValueKind::Text;
        CHECK(edit.text.TryAssign(name.View()));
        edit.actions.Add(AccessibilityAction::SetText);
        edit.actions.Add(AccessibilityAction::ScrollIntoView);
        Add(snapshot, Move(edit), rootIndex);
        AccessibilityNode secret = Node(SecretNode, "Secret", AccessibilityRole::TextEdit, 5);
        secret.valueKind = AccessibilityValueKind::Text;
        secret.password = true;
        secret.readOnly = true;
        Add(snapshot, Move(secret), rootIndex);
        AccessibilityNode list = Node(ListNode, "Rows", AccessibilityRole::List, 6);
        list.selectionMode = AccessibilitySelectionMode::Single;
        const usize listIndex = Add(snapshot, Move(list), rootIndex);
        for (const uint32 row : {0u, 1u}) {
            AccessibilityNode item = Node(FirstRowNode + row, row == 0 ? "First" : "Second",
                                          AccessibilityRole::ListItem, 6 + row);
            item.selectable = true;
            item.selected = state.selectedRow == row;
            item.position = row + 1;
            item.setSize = 40;
            item.level = 1;
            item.actions.Add(AccessibilityAction::Select);
            Add(snapshot, Move(item), listIndex);
        }

        AccessibilityNode locked = Node(LockedNode, "Locked", AccessibilityRole::Button, 8);
        locked.enabled = false;
        locked.actions.Add(AccessibilityAction::Invoke);
        Add(snapshot, Move(locked), rootIndex);
        if (state.warning) {
            Add(snapshot, Node(WarningNode, "Warning", AccessibilityRole::Text, 9), rootIndex);
        }

        if (state.menuOpen) {
            AccessibilityNode menu = Node(MenuNode, "Options", AccessibilityRole::Menu, 10);
            menu.expansion = AccessibilityExpansion::None;
            Add(snapshot, Move(menu), rootIndex);
        }

        AccessibilityNode hidden = Node(HiddenNode, "Below", AccessibilityRole::Text, 11);
        hidden.offscreen = true;
        Add(snapshot, Move(hidden), rootIndex);
        return Move(made.Value());
    }

    AppState state{};
    String name;
    bool dirty = true;
    // 참이면 프레임마다 발행한다.
    bool everyFrame = false;
    uint32 scrolls = 0;

private:
    // row번째 줄에 놓인 노드다.
    AccessibilityNode Node(uint32 id, StringView label, AccessibilityRole role,
                           uint32 row) noexcept {
        constexpr int32 RowHeight = 12;
        AccessibilityNode node(allocator_);
        node.id = id;
        node.role = role;
        node.focused = state.focused == id;
        node.focusable = node.focused;
        node.bounds = {{10, static_cast<int32>(row) * RowHeight},
                       {90, static_cast<int32>(row + 1) * RowHeight}};
        CHECK(node.name.TryAssign(label));
        return node;
    }

    static usize Add(AccessibilitySnapshot& snapshot, AccessibilityNode&& node,
                     usize parent) noexcept {
        auto added = snapshot.TryAdd(Move(node), parent);
        CHECK(added);
        return added ? added.Value() : 0;
    }

    void Execute(const AccessibilityRequest& request) noexcept {
        switch (request.action) {
        case AccessibilityAction::Invoke:
            // 저장하면 경고가 사라지고 메뉴가 열린다(한 번에 구조 둘이 바뀐다).
            ++state.presses;
            state.warning = false;
            state.menuOpen = true;
            window_.AnnounceAccessibility("Saved");
            break;
        case AccessibilityAction::Toggle:
            state.muted = !state.muted;
            break;
        case AccessibilityAction::SetNumber:
            state.volume = request.number;
            break;
        case AccessibilityAction::SetText:
            CHECK(name.TryAssign(request.text.View()));
            break;
        case AccessibilityAction::Select:
            state.selectedRow = request.node - FirstRowNode;
            break;
        case AccessibilityAction::Focus:
            state.focused = request.node;
            break;
        case AccessibilityAction::ScrollIntoView:
            ++scrolls;
            break;
        default:
            CHECK(false);
            break;
        }
    }

    Array<AccessibilityRequest> requests_;
    Allocator& allocator_;
    Window& window_;
};

// 숨긴 창이다. backend가 없으면 null이고 시험은 그 자리에서 끝낸다.
UniquePtr<Window> MakeWindow(Allocator& allocator) noexcept {
    auto created = Window::Create(
        allocator,
        {.title = "Accessibility", .width = WindowWidth, .height = WindowHeight, .visible = false});
    if (!created) {
        CHECK(created.Error() == ErrorCode::Unsupported);
        return {};
    }

    return Move(created.Value());
}

// 클라이언트를 앱과 함께 돌린다. 접근성이 없는 플랫폼이면 거짓이다.
bool Run(Allocator& allocator, Window& window, TestApp& app, AccessibilityScript&& script,
         usize clients = 1) noexcept {
    auto ran = testing::RunAccessibilityClient(
        allocator, window, Move(script),
        Delegate<void()>::CreateLambda([&app]() noexcept { app.Frame(); }), clients);
    if (!ran && ran.Error() == ErrorCode::Unsupported) {
        CHECK(!window.IsAccessibilityActive());
        return false;
    }

    CHECK(ran);
    return static_cast<bool>(ran);
}

// 첫 발행이 보일 때까지 읽는다. 켜진 직후에는 창 노드만 있다.
void WaitForTree(AccessibilityClient& client) noexcept {
    while (true) {
        auto read = client.Read("Save");
        if (read || read.Error() != ErrorCode::NotFound) {
            CHECK(read);
            return;
        }
    }
}

bool HasSameNode(const AccessibilityNode& read, const AccessibilityNode& published) noexcept {
    const bool sameActions = read.actions.Contains(AccessibilityAction::Invoke) ==
                                 published.actions.Contains(AccessibilityAction::Invoke) &&
                             read.actions.Contains(AccessibilityAction::ScrollIntoView) ==
                                 published.actions.Contains(AccessibilityAction::ScrollIntoView);
    // 보이지 않는 노드의 자리는 빈 사각형으로 읽힌다.
    const bool samePlace =
        published.offscreen ? read.bounds == IntRect{} : read.bounds == published.bounds;
    return read.role == published.role && read.name.View() == published.name.View() &&
           read.description.View() == published.description.View() &&
           read.text.View() == published.text.View() && read.enabled == published.enabled &&
           read.focusable == published.focusable && read.focused == published.focused &&
           read.offscreen == published.offscreen && read.toggle == published.toggle &&
           read.expansion == published.expansion && read.valueKind == published.valueKind &&
           read.readOnly == published.readOnly && read.password == published.password &&
           read.number == published.number && read.minimum == published.minimum &&
           read.maximum == published.maximum && read.step == published.step &&
           read.selectionMode == published.selectionMode &&
           read.selectable == published.selectable && read.selected == published.selected &&
           read.level == published.level && read.position == published.position &&
           read.setSize == published.setSize && read.parent == published.parent && sameActions &&
           samePlace;
}

TEST(PlatformWindow_AccessibilityClientReadsPublishedTree) {
    SystemAllocator allocator;
    UniquePtr<Window> window = MakeWindow(allocator);
    if (!window) {
        return;
    }

    window->SetAccessibilityEnabled(true);
    CHECK(!window->IsAccessibilityActive());
    TestApp app(allocator, *window);
    app.state.focused = SaveNode;
    Array<AccessibilityNode> nodes(allocator);
    Array<String> selection(allocator);
    uint32 pointed = 0;
    bool focused = false;
    if (!Run(allocator, *window, app,
             AccessibilityScript::CreateLambda([&](AccessibilityClient& client) noexcept {
                 WaitForTree(client);
                 CHECK(client.ReadTree(nodes));
                 CHECK(client.ReadSelection("Rows", selection));
                 auto at = client.ReadAt({20, 30});
                 pointed = at && at.Value().name.View() == "Mute" ? 1 : 0;
                 auto focus = client.ReadFocused();
                 focused = focus && focus.Value().name.View() == "Save";
             }))) {
        return;
    }

    CHECK(window->IsAccessibilityActive());
    const UniquePtr<AccessibilitySnapshot> expected = app.Build();
    REQUIRE(nodes.Size() == expected->Nodes().Size());
    for (usize i = 0; i < nodes.Size(); ++i) {
        CHECK(HasSameNode(nodes[i], expected->Nodes()[i]));
    }

    REQUIRE(selection.Size() == 1);
    CHECK(selection[0].View() == "First");
    CHECK(pointed == 1);
    CHECK(focused);
}

TEST(PlatformWindow_AccessibilityClientPerformsActions) {
    SystemAllocator allocator;
    UniquePtr<Window> window = MakeWindow(allocator);
    if (!window) {
        return;
    }

    window->SetAccessibilityEnabled(true);
    TestApp app(allocator, *window);
    if (!Run(allocator, *window, app,
             AccessibilityScript::CreateLambda([&](AccessibilityClient& client) noexcept {
                 WaitForTree(client);
                 CHECK(client.Listen());
                 CHECK(client.Hold("Warning"));
                 CHECK(client.IsHeldAlive());
                 // 요청은 부탁한 차례대로 실행되고, 결과는 이벤트로 온다.
                 CHECK(client.Perform("Mute", AccessibilityAction::Toggle));
                 CHECK(client.WaitForEvent(AccessibilityClientEvent::ToggleChanged, "Mute"));
                 CHECK(client.Perform("Volume", AccessibilityAction::SetNumber, {}, 0.75));
                 CHECK(client.WaitForEvent(AccessibilityClientEvent::ValueChanged, "Volume"));
                 CHECK(client.Perform("Name", AccessibilityAction::SetText,
                                      "\xED\x95\x9C\xEA\xB8\x80 name"));
                 CHECK(client.WaitForEvent(AccessibilityClientEvent::ValueChanged, "Name"));
                 CHECK(client.Perform("Second", AccessibilityAction::Select));
                 CHECK(client.WaitForEvent(AccessibilityClientEvent::Selected, "Second"));
                 CHECK(client.Perform("Name", AccessibilityAction::ScrollIntoView));
                 CHECK(client.Perform("Save", AccessibilityAction::Focus));
                 CHECK(client.WaitForEvent(AccessibilityClientEvent::FocusChanged, "Save"));
                 // 누르면 알림 문구, 구조, 메뉴 열림 차례다.
                 CHECK(client.Perform("Save", AccessibilityAction::Invoke));
                 CHECK(client.WaitForEvent(AccessibilityClientEvent::Announcement, "Saved"));
                 CHECK(client.WaitForEvent(AccessibilityClientEvent::StructureChanged, "Main"));
                 CHECK(client.WaitForEvent(AccessibilityClientEvent::MenuOpened, "Options"));
                 CHECK(!client.IsHeldAlive());
             }))) {
        return;
    }

    CHECK(app.state.muted);
    CHECK(app.state.volume == 0.75);
    CHECK(app.name.View() == "\xED\x95\x9C\xEA\xB8\x80 name");
    CHECK(app.state.selectedRow == 1);
    CHECK(app.scrolls == 1);
    CHECK(app.state.presses == 1);
}

TEST(PlatformWindow_AccessibilityRefusesImpossibleActions) {
    SystemAllocator allocator;
    UniquePtr<Window> window = MakeWindow(allocator);
    if (!window) {
        return;
    }

    window->SetAccessibilityEnabled(true);
    TestApp app(allocator, *window);
    if (!Run(allocator, *window, app,
             AccessibilityScript::CreateLambda([&](AccessibilityClient& client) noexcept {
                 WaitForTree(client);
                 auto refuses = [&](StringView name, AccessibilityAction action, ErrorCode error,
                                    double number = 0.0) noexcept {
                     auto performed = client.Perform(name, action, "x", number);
                     return !performed && performed.Error() == error;
                 };
                 CHECK(refuses("Locked", AccessibilityAction::Invoke, ErrorCode::Busy));
                 CHECK(refuses("Mute", AccessibilityAction::Invoke, ErrorCode::Unsupported));
                 // 패턴은 있으나 받지 않는 동작이다(읽기 전용 비밀번호 칸).
                 CHECK(refuses("Secret", AccessibilityAction::SetText, ErrorCode::Unsupported));
                 CHECK(refuses("Volume", AccessibilityAction::SetNumber,
                               ErrorCode::DependencyFailed, 1.5));
                 CHECK(refuses("Nothing", AccessibilityAction::Invoke, ErrorCode::NotFound));
             }))) {
        return;
    }

    CHECK(app.state.presses == 0);
    CHECK(app.state.volume == 0.25);
}

TEST(PlatformWindow_AccessibilitySurvivesPublishingWhileRead) {
    SystemAllocator allocator;
    UniquePtr<Window> window = MakeWindow(allocator);
    if (!window) {
        return;
    }

    window->SetAccessibilityEnabled(true);
    TestApp app(allocator, *window);
    app.everyFrame = true;
    Atomic<uint32> complete{0};
    if (!Run(allocator, *window, app,
             AccessibilityScript::CreateLambda([&](AccessibilityClient& client) noexcept {
                 WaitForTree(client);
                 for (usize i = 0; i < ReadsPerClient; ++i) {
                     Array<AccessibilityNode> nodes(allocator);
                     if (client.ReadTree(nodes) && nodes.Size() >= HiddenNode - 1) {
                         (void)complete.FetchAdd<MemoryOrder::Relaxed>(1);
                     }
                 }
             }),
             ReaderCount)) {
        return;
    }

    // 구조가 그대로인 스냅샷을 되풀이해 바꾸는 동안에도 모든 읽기가 온전하다.
    CHECK(complete.Load<MemoryOrder::Relaxed>() == ReaderCount * ReadsPerClient);
    CHECK(app.state.serial > 1);
}

TEST(PlatformWindow_AccessibilityStopsWhenDisabled) {
    SystemAllocator allocator;
    UniquePtr<Window> window = MakeWindow(allocator);
    if (!window) {
        return;
    }

    // 켜지 않은 창은 UI를 내주지 않는다.
    TestApp app(allocator, *window);
    bool hidden = false;
    if (!Run(allocator, *window, app,
             AccessibilityScript::CreateLambda([&](AccessibilityClient& client) noexcept {
                 auto read = client.Read("Save");
                 hidden = !read && read.Error() == ErrorCode::NotFound;
             }))) {
        return;
    }

    CHECK(hidden);
    CHECK(!window->IsAccessibilityActive());
    window->PublishAccessibility(app.Build());
    CHECK(!window->IsAccessibilityActive());

    // 도구가 요소를 쥔 채 앱이 끄면 그 요소는 사라진 것으로 보인다.
    window->SetAccessibilityEnabled(true);
    Atomic<bool> disable{false};
    ManualResetEvent disabled;
    bool alive = true;
    auto ran = testing::RunAccessibilityClient(
        allocator, *window,
        AccessibilityScript::CreateLambda([&](AccessibilityClient& client) noexcept {
            WaitForTree(client);
            CHECK(client.Hold("Save"));
            disable.Store<MemoryOrder::Release>(true);
            WakeMessageWait();
            CHECK(disabled.Wait() == WaitResult::Signaled);
            alive = client.IsHeldAlive();
        }),
        Delegate<void()>::CreateLambda([&]() noexcept {
            app.Frame();
            if (disable.Load<MemoryOrder::Acquire>()) {
                window->SetAccessibilityEnabled(false);
                disabled.Signal();
            }
        }));
    CHECK(ran);
    CHECK(!alive);
    CHECK(!window->IsAccessibilityActive());
}

} // namespace rocks::platform::accessibilitywindowtests
