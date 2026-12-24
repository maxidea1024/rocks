#include "AccessibilitySelfTest.h"

#include "DemoLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/ScopeExit.h>
#include <Platform/Sync.h>
#include <PlatformWindowTestFixtures/AccessibilityClient.h>
#include <PlatformWindowTestFixtures/WindowFocus.h>

namespace rocks::ui {

namespace {

using platform::AccessibilityAction;
using platform::AccessibilityNode;
using platform::AccessibilityTextUnit;
using platform::Atomic;
using platform::MemoryOrder;
using platform::testing::AccessibilityClient;
using platform::testing::AccessibilityClientEvent;

// 힌트가 이름인 편집 칸과, 그 글을 되비추는 레이블이다(WidgetsPage.cpp).
constexpr StringView BoxName = "This is an editable text box";
constexpr StringView TypedText = "hello reader";
constexpr StringView CommittedLabel = "Committed (focus lost): hello reader";
constexpr StringView PressedButton = "Clear Cache";
// 메뉴 항목의 이름은 단축키 글자까지 이어진다(53.14.3절).
constexpr StringView MenuEntry = "Exit Alt+F4";
// 요소가 나타나기를 기다리는 창 루프 횟수다. 시간이 아니라 진행으로 재므로 느린 기계에서도 같다.
constexpr uint32 PatientFrames = 5000;

// 클라이언트가 한 일이다. 창 스레드는 클라이언트가 끝난 뒤에 읽는다.
struct AccessibilityRun {
    explicit AccessibilityRun(Allocator& allocator) noexcept : nodes(allocator) {
    }

    Array<AccessibilityNode> nodes;
    Atomic<uint32> frames{0};
    bool passed = false;
};

bool Check(bool passed, StringView step) noexcept {
    if (!passed) {
        Log::Error(LogUiDemo, "The accessibility check failed: {Step}", step);
    }

    return passed;
}

// name의 요소가 보일 때까지(needVisible이면 화면 안에 들 때까지) 읽는다.
bool WaitFor(AccessibilityClient& client, const AccessibilityRun& run, StringView name,
             bool needVisible) noexcept {
    const uint32 begin = run.frames.Load<MemoryOrder::Acquire>();
    while (run.frames.Load<MemoryOrder::Acquire>() - begin < PatientFrames) {
        const auto node = client.Read(name);
        if (node && (!needVisible || !node.Value().offscreen)) {
            return true;
        }

        if (!node && node.Error() != ErrorCode::NotFound) {
            return false;
        }
    }

    return false;
}

bool WaitFor(AccessibilityClient& client, AccessibilityClientEvent event,
             StringView name) noexcept {
    return static_cast<bool>(client.WaitForEvent(event, name));
}

// 글을 넣고, 단추와 체크를 누르고, 탭과 메뉴를 여닫는다.
bool Operate(AccessibilityClient& client, const AccessibilityRun& run) noexcept {
    using Event = AccessibilityClientEvent;
    if (!Check(client.Perform(BoxName, AccessibilityAction::SetText, TypedText) &&
                   WaitFor(client, Event::ValueChanged, BoxName) &&
                   WaitFor(client, Event::NameChanged, CommittedLabel),
               "typing into the text box")) {
        return false;
    }

    if (!Check(client.Perform("Two", AccessibilityAction::Toggle) &&
                   WaitFor(client, Event::ToggleChanged, "Two"),
               "choosing a radio button")) {
        return false;
    }

    if (!Check(client.Perform(PressedButton, AccessibilityAction::ScrollIntoView) &&
                   WaitFor(client, run, PressedButton, true) &&
                   client.Perform(PressedButton, AccessibilityAction::Invoke),
               "scrolling to a button and pressing it")) {
        return false;
    }

    if (!Check(client.Perform("Text", AccessibilityAction::Select) &&
                   WaitFor(client, Event::Selected, "Text") &&
                   client.Perform("Widgets", AccessibilityAction::Select) &&
                   WaitFor(client, Event::Selected, "Widgets") &&
                   WaitFor(client, run, BoxName, false),
               "switching tabs")) {
        return false;
    }

    return Check(client.Perform("File", AccessibilityAction::Expand) &&
                     WaitFor(client, Event::ExpansionChanged, "File") &&
                     WaitFor(client, run, MenuEntry, true) &&
                     client.Perform("File", AccessibilityAction::Collapse) &&
                     WaitFor(client, Event::ExpansionChanged, "File"),
                 "opening and closing a menu");
}

// 편집 칸으로 초점을 옮겨 단어로 읽고 고른다.
bool ReadEditor(Allocator& allocator, AccessibilityClient& client) noexcept {
    using Event = AccessibilityClientEvent;
    if (!Check(client.Perform(BoxName, AccessibilityAction::Focus) &&
                   WaitFor(client, Event::FocusChanged, BoxName),
               "moving the focus")) {
        return false;
    }

    const auto focused = client.ReadFocused();
    String text(allocator);
    if (!Check(focused && focused.Value().name.View() == BoxName &&
                   client.ReadText(BoxName, text) && text.View() == TypedText,
               "reading the focused text box")) {
        return false;
    }

    return Check(client.Perform(BoxName, AccessibilityAction::SelectText, "reader") &&
                     WaitFor(client, Event::TextSelectionChanged, BoxName) &&
                     client.ReadSelectedText(BoxName, text) && text.View() == "reader" &&
                     client.ReadAtCaret(BoxName, AccessibilityTextUnit::Word, -2, text) &&
                     text.View() == "hello ",
                 "selecting a word");
}

// 클라이언트가 읽은 트리(첫 노드는 창)가 갤러리의 접근성 트리와 같은 차례와 이름인지 본다.
bool MatchesGallery(Span<const AccessibilityNode> read, Application& app) noexcept {
    auto tree = app.AccessibleTree(0);
    if (!Check(tree && read.Size() == tree.Value().Size() + 1, "comparing the number of nodes")) {
        Log::Error(LogUiDemo, "The client read {Read} nodes; the gallery has {Expected}",
                   read.Size(), tree ? tree.Value().Size() + 1 : 0);
        return false;
    }

    usize passwords = 0;
    for (usize i = 0; i < tree.Value().Size(); ++i) {
        const AccessibleNode& expected = tree.Value()[i];
        const AccessibilityNode& node = read[i + 1];
        const usize parent = expected.parent == IndexNone ? 0 : expected.parent + 1;
        const bool same = node.name.View() == expected.name.View() && node.parent == parent &&
                          node.enabled == expected.enabled &&
                          node.focusable == expected.focusable &&
                          node.password == expected.value.password;
        if (!same || (node.password && !node.text.IsEmpty())) {
            Log::Error(LogUiDemo, "Node {Index} was read as '{Read}'; the gallery has '{Expected}'",
                       i, node.name.View(), expected.name.View());
            return Check(false, "comparing the nodes");
        }

        passwords += node.password ? 1 : 0;
    }

    return Check(passwords != 0, "finding the password box");
}

} // namespace

int VerifyAccessibility(Allocator& allocator, UiWindowSet& windows, UiWindow& primary,
                        gallery::GalleryWindow& gallery) noexcept {
    const SharedPtr<Button>& pressed = gallery.WidgetsSamples().webImage.clear;
    const SharedPtr<CheckBox>* radios = gallery.Checks().radios;
    if (!Check(pressed && radios[0] && radios[1], "finding the gallery samples")) {
        return AccessibilityCheckExitCode;
    }

    // 실제 캐시는 지우지 않는다. 눌린 횟수만 센다.
    uint32 presses = 0;
    pressed->SetOnClicked(Delegate<void()>::CreateLambda([&presses]() noexcept { ++presses; }));
    // 콜백이 이 함수의 변수를 보므로 나가기 전에 뗀다.
    ROCKS_ON_SCOPE_EXIT {
        pressed->SetOnClicked({});
    };
    if (auto focused = platform::testing::GiveWindowFocus(primary.NativeWindow()); !focused) {
        Log::Error(LogUiDemo, "The accessibility check window could not take the focus: {Error}",
                   ErrorCodeName(focused.Error()));
        return AccessibilityCheckExitCode;
    }

    AccessibilityRun run(allocator);
    ErrorCode loopError = ErrorCode::None;
    auto ran = platform::testing::RunAccessibilityClient(
        allocator, primary.NativeWindow(),
        platform::testing::AccessibilityScript::CreateLambda(
            [&allocator, &run](AccessibilityClient& client) noexcept {
                run.passed =
                    Check(WaitFor(client, run, BoxName, false), "reading the first tree") &&
                    Check(static_cast<bool>(client.Listen()), "listening to events") &&
                    Operate(client, run) && ReadEditor(allocator, client) &&
                    Check(static_cast<bool>(client.ReadTree(run.nodes)), "reading the whole tree");
            }),
        Delegate<void()>::CreateLambda([&windows, &run, &loopError]() noexcept {
            if (auto stepped = windows.Step(); !stepped && loopError == ErrorCode::None) {
                loopError = stepped.Error();
                Log::Error(LogUiDemo, "The accessibility check window loop failed: {Error}",
                           ErrorCodeName(loopError));
            }

            (void)run.frames.FetchAdd<MemoryOrder::AcquireRelease>(1);
        }));
    if (!ran) {
        Log::Error(LogUiDemo, "The accessibility client could not run: {Error}",
                   ErrorCodeName(ran.Error()));
        return AccessibilityCheckExitCode;
    }

    const bool passed = run.passed && loopError == ErrorCode::None &&
                        Check(presses == 1, "counting the button presses") &&
                        Check(radios[1]->GetState() == CheckState::Checked &&
                                  radios[0]->GetState() == CheckState::Unchecked,
                              "checking the radio buttons") &&
                        Check(gallery.TextInput().box->Editor().SelectedText() == "reader",
                              "checking the selected text") &&
                        MatchesGallery(run.nodes.View(), primary.App());
    return passed ? 0 : AccessibilityCheckExitCode;
}

} // namespace rocks::ui
