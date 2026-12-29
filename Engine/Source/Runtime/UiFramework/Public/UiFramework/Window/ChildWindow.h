#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <UiCore/ChildWindowService.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::ui {

// 요소가 자기 창 위에 띄우는 모달이 아닌 창 하나다(Docs/Design/UiToolkit 33.27절 — UE
// FSlateApplication::AddWindowAsNativeChild). 이 값이 창을 쥔다. 부수면 창을 닫는다.
//
// 창은 연 창 위에 있고 연 창보다 먼저 빠진다. 사용자가 닫거나 연 창과 함께 빠지면 요청의
// onClosed를 부르고 닫힌 상태가 된다. 그 안에서 이 객체를 부숴도 된다.
//
// 스레드: UI 스레드 전용이다. 창 호스트가 이 객체를 가리키므로 옮기지 않는다.
//
// 사용 예:
//   ChildWindow window(allocator);
//   auto opened = window.Open(*button, {.title = title, .size = {800, 500}, .beside = at}, view);
//   if (opened) { (void)window.ForwardCommands(*button, undoAndRedo); }
class ROCKS_UIFRAMEWORK_API ChildWindow {
public:
    explicit ChildWindow(Allocator& allocator) noexcept;
    ~ChildWindow() noexcept;

    ChildWindow(const ChildWindow&) = delete;
    ChildWindow& operator=(const ChildWindow&) = delete;

    // element가 붙은 창 위에 content를 담은 창을 연다. 이미 열려 있으면 AlreadyExists, 서비스가
    // 없으면(트리 밖, 창 호스트가 달지 않음) NotReady, 그 밖은 ChildWindowService::OpenChild와
    // 같다.
    Result<void> Open(const Element& element, ChildWindowRequest&& request,
                      const SharedPtr<Element>& content) noexcept;

    // element가 붙은 창의 명령 가운데 commands만 이 창의 키로도 부른다. element에 듣는 목록의
    // 것이고, 매핑한 목록이 없는 명령은 건너뛴다. 연 창이 목록을 버리면 키도 아무 일을 하지
    // 않는다. 오류: 열려 있지 않거나 element가 트리 밖이면 NotReady, 할당 실패.
    Result<void> ForwardCommands(const Element& element, Span<const Guid> commands) noexcept;

    // 창을 닫는다. 열려 있지 않으면 하는 일이 없다. onClosed는 부르지 않는다.
    void Close() noexcept;
    // 창을 앞으로 가져온다. 열려 있지 않으면 하는 일이 없다.
    void Reveal() noexcept;
    bool IsOpen() const noexcept {
        return id_ != 0;
    }

private:
    // 연 창의 명령 목록 하나와 그것을 부르는 이 창의 목록이다.
    struct Forwarded {
        const CommandList* source = nullptr;
        SharedPtr<CommandList> list;
    };

    void OnClosed() noexcept;
    void Forget() noexcept;

    Allocator& allocator_;
    SharedPtr<ChildWindowService> service_;
    ChildWindowId id_ = 0;
    WeakPtr<Element> content_;
    Array<Forwarded> forwarded_;
    Delegate<void()> onClosed_;
};

} // namespace rocks::ui
