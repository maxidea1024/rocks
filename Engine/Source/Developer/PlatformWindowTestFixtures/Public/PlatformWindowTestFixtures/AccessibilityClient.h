#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <PlatformWindow/Accessibility/AccessibilityAction.h>
#include <PlatformWindow/Accessibility/AccessibilityNode.h>
#include <PlatformWindow/Accessibility/AccessibilityTextUnit.h>
#include <PlatformWindow/Window.h>
#include <PlatformWindowTestFixtures/AccessibilityClientEvent.h>

namespace rocks::platform::testing {

// 화면 판독기처럼 OS의 접근성 API로 창을 읽고 누르는 클라이언트다(Docs/Design/UiToolkit 53.14.7절).
// Windows는 UI Automation(IUIAutomation)이다. RunAccessibilityClient가 만들어 시험 순서(script)에
// 넘기며 그 함수를 부른 스레드에서만 쓴다.
//
// 요소는 이름으로 찾는다. 이름이 같은 요소가 여럿이면 앞선 것이다. 이름이 빈 창 노드는 ""로 찾는다.
class AccessibilityClient {
public:
    // 창 아래 요소를 앞선 순서로 읽어 nodes 뒤에 붙인다. OS가 답한 값을 AccessibilityNode에 되돌려
    // 담으므로 발행한 것과 바로 비교할 수 있다. id는 0이고, parent는 nodes의 번째다(첫 노드가 창).
    // OS 창 틀이 더한 요소(제목 막대 등)는 뺀다. 오류: OS 호출 실패는 DependencyFailed, 메모리가
    // 모자라면 OutOfMemory다.
    virtual Result<void> ReadTree(Array<AccessibilityNode>& nodes) noexcept = 0;

    // 요소 하나를 읽는다. 없으면 NotFound다.
    virtual Result<AccessibilityNode> Read(StringView name) noexcept = 0;
    // 초점이 있는 요소를 읽는다. 점으로 찾기는 없다 — OS가 숨긴 창을 건너뛰어 다른 창을 답한다.
    virtual Result<AccessibilityNode> ReadFocused() noexcept = 0;
    // 목록에서 골라진 항목의 이름을 names 뒤에 붙인다.
    virtual Result<void> ReadSelection(StringView list, Array<String>& names) noexcept = 0;

    // 편집 칸의 글을 text에 쓴다. 차례대로 글 전체, 화면에 보이는 줄들, 고른 글이다. 오류: 글을
    // 내주지 않는 요소는 Unsupported다(아래 네 함수도 같다).
    virtual Result<void> ReadText(StringView name, String& text) noexcept = 0;
    virtual Result<void> ReadVisibleText(StringView name, String& text) noexcept = 0;
    virtual Result<void> ReadSelectedText(StringView name, String& text) noexcept = 0;
    // 판독기가 화살표를 따라 읽는 방식이다: caret 자리에서 unit을 steps번 옮긴 뒤 그 단위 전체를
    // text에 쓴다. 글의 끝이면 빈 글자다.
    virtual Result<void> ReadAtCaret(StringView name, AccessibilityTextUnit unit, int32 steps,
                                     String& text) noexcept = 0;
    // client 점에 있는 unit 전체를 text에 쓴다.
    virtual Result<void> ReadTextAt(StringView name, IntVec2 clientPoint,
                                    AccessibilityTextUnit unit, String& text) noexcept = 0;
    // 글에서 part를 찾아 그 사각형들(client 픽셀, 화면 줄마다 하나)을 boxes 뒤에 붙인다. 없는
    // 글이면 NotFound다.
    virtual Result<void> ReadTextBounds(StringView name, StringView part,
                                        Array<IntRect>& boxes) noexcept = 0;

    // 동작을 부탁한다(실행을 기다리지 않는다). text는 SetText가 넣을 글자이고, SelectText와
    // RevealText가 글에서 찾을 글자다(없으면 NotFound). number는 SetNumber가 쓴다.
    // 오류: 요소가 없으면 NotFound, 꺼진 요소는 Busy, 받지 않는 동작은 Unsupported, 그 밖의 거절은
    // DependencyFailed다.
    virtual Result<void> Perform(StringView name, AccessibilityAction action, StringView text = {},
                                 double number = 0.0) noexcept = 0;

    // 요소를 쥐어 두고, 뒤에 그 요소가 아직 있는지 묻는다(사라졌으면 거짓). 하나만 쥔다.
    virtual Result<void> Hold(StringView name) noexcept = 0;
    virtual bool IsHeldAlive() noexcept = 0;

    // 창의 이벤트를 받기 시작한다. 돌아온 뒤 일어난 것부터 WaitForEvent가 찾는다.
    virtual Result<void> Listen() noexcept = 0;
    // 이름의 요소에 이벤트가 올 때까지 기다리고, 그 이벤트까지의 기록을 버린다. 앞에서부터 찾으므로
    // 이벤트의 차례도 함께 확인된다. 제한 시간(1분) 안에 오지 않으면 NotReady다.
    virtual Result<void> WaitForEvent(AccessibilityClientEvent event, StringView name) noexcept = 0;

protected:
    ~AccessibilityClient() = default;
};

// 함께 돌릴 수 있는 클라이언트 수다.
inline constexpr usize MaxAccessibilityClients = 8;

// clients개의 스레드에서 저마다 클라이언트를 만들어 script를 돌리고, 모두 끝날 때까지 부른
// 스레드(창 소유 스레드)에서 메시지를 처리하며 frame을 되풀이해 부른다. frame은 앱의 프레임 몫이다:
// 요청을 꺼내 실행하고 스냅샷을 발행한다. clients가 2 이상이면 script를 여러 스레드가 함께 부른다.
// 오류: clients가 0이거나 한도를 넘으면 InvalidArgument, 접근성 API가 없는 플랫폼은 Unsupported, OS
// 클라이언트를 만들지 못하면 DependencyFailed다.
//
// 사용 예:
//   auto ran = RunAccessibilityClient(allocator, window,
//       AccessibilityScript::CreateLambda([&](AccessibilityClient& client) noexcept {
//           pressed = static_cast<bool>(client.Perform("Save", AccessibilityAction::Invoke));
//       }),
//       Delegate<void()>::CreateLambda([&]() noexcept { host.Frame(); }));
using AccessibilityScript = Delegate<void(AccessibilityClient&)>;
ROCKS_PLATFORMWINDOWTESTFIXTURES_API Result<void>
RunAccessibilityClient(Allocator& allocator, Window& window, AccessibilityScript&& script,
                       Delegate<void()>&& frame, usize clients = 1) noexcept;

// 이벤트를 하나 적고 닫은 기록 객체를 OS가 아직 쥐고 있는 상황을 만들어 whileHeld를 부른다. OS는
// 클라이언트가 끝난 뒤에도 자기 스레드에서 참조를 늦게 놓을 수 있다. 그동안 allocator에 남은 할당이
// 없어야 시험의 할당자를 먼저 없애도 된다. whileHeld는 부른 스레드에서 한 번 불린다.
// 오류: 접근성 API가 없는 플랫폼은 Unsupported, 메모리가 모자라면 OutOfMemory다(둘 다 부르지
// 않는다).
//
// 사용 예:
//   CHECK(HoldClosedAccessibilityEvents(allocator, Delegate<void()>::CreateLambda([&]() noexcept {
//       CHECK(allocator.Stats().liveAllocations == 0);
//   })));
ROCKS_PLATFORMWINDOWTESTFIXTURES_API Result<void>
HoldClosedAccessibilityEvents(Allocator& allocator, Delegate<void()>&& whileHeld) noexcept;

} // namespace rocks::platform::testing
