#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <PlatformWindow/Accessibility/AccessibilitySnapshot.h>
#include <PlatformWindow/Window.h>
#include <UiCore/AnnouncementService.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Application.h>

namespace rocks::ui {

// 창 하나의 UI를 화면 판독기와 UI 자동화 도구에 잇는다(Docs/Design/UiToolkit 53.14.5절 — UE
// FSlateAccessibleMessageHandler). Application의 접근성 트리를 스냅샷으로 만들어 창에 넘기고,
// 도구가 부탁한 동작을 실행한다. 알림 문구 서비스이기도 하다(Application::Announce). 도구가 묻기
// 전에는 트리를 만들지 않는다.
//
// UiWindowSet은 창마다 스스로 만든다. 그 밖의 창(게임 화면)은 호스트가 만들어 프레임마다
// RunRequests와 Publish를 부른다. 창의 유일한 WindowAccessibility여야 한다.
//
// 사용 예(게임 창 호스트):
//   auto made = WindowAccessibility::Attach(allocator, viewport.App(), *window);
//   ... 프레임마다 ...
//   accessibility->SetEnabled(ReadUiAccessibilityEnabled());
//   accessibility->RunRequests();        // 프레임 시작, 입력 처리 앞
//   ... 입력·배치·그리기 ...
//   accessibility->Publish();
//   ... 끝 ...
//   accessibility->Detach();             // 창이나 Application이 사라지기 전
//
// 스레드: 창과 UI를 돌리는 스레드(게임 lane)에서만 쓴다.
class ROCKS_UIWINDOWHOST_API WindowAccessibility final : public AnnouncementService {
public:
    // 초점이 그대로일 때 스냅샷을 다시 내는 가장 짧은 간격이다(ms). 매 프레임 바뀌는 화면에서도
    // 비용이 정해진다.
    static constexpr uint32 PublishIntervalMilliseconds = 100;

    // 만들어 app의 알림 서비스로 달고 창의 접근성을 켠다. app과 window는 Detach까지 산다. 오류:
    // 할당 실패.
    static Result<SharedPtr<WindowAccessibility>> Attach(Allocator& allocator, Application& app,
                                                         platform::Window& window) noexcept;

    // Attach로 만든다. 직접 만든 객체는 app에 달려 있지 않다.
    WindowAccessibility(Allocator& allocator, Application& app, platform::Window& window) noexcept;
    ~WindowAccessibility() noexcept override;

    // app과 창에서 뗀다. 그 뒤의 호출은 아무 일도 하지 않는다.
    void Detach() noexcept;

    // 도구의 질문에 답할지다(처음은 켜짐 — CVar ui.accessibility.enabled). 끄면 연결된 도구에는
    // 요소가 사라진 것으로 보인다.
    void SetEnabled(bool enabled) noexcept;
    // 초점을 읽고 동작을 할 Application 사용자다(기본 0). 게임 화면은 첫 플레이어의
    // GameViewportUi::PlayerUser다.
    void SetUser(uint32 user) noexcept;
    // 창 전체가 대화상자인지다(모달 창). 판독기가 열릴 때 내용을 읽는다.
    void SetDialog(bool dialog) noexcept;

    // 도구가 부탁한 동작을 부탁한 순서로 실행한다. 이미 사라진 요소의 것은 버린다. blocked면 모두
    // 버린다(모달이 이 창을 막았다). 입력 콜백과 같은 때, 같은 규칙으로 앱 코드가 불린다.
    void RunRequests(bool blocked = false) noexcept;

    // 도구가 보고 있고 화면·초점이 바뀌었으면 새 스냅샷을 낸다. 배치가 끝난 뒤 부른다. 초점과
    // blocked의 변화는 바로, 나머지는 PublishIntervalMilliseconds에 한 번까지 낸다. blocked면 모든
    // 노드가 꺼진 것으로 나간다. 실패하면(할당) 앞 스냅샷이 남고 다음 호출이 다시 만든다.
    void Publish(bool blocked = false) noexcept;
    // 간격 때문에 미뤘거나 실패한 발행이 있는지다. 있으면 호스트는 PublishIntervalMilliseconds
    // 안에 다시 Publish를 부른다(쉬는 루프가 오래 잠들지 않게).
    bool IsPublishPending() const noexcept;

    void Announce(StringView text) noexcept override;

private:
    // 스냅샷에 낸 요소와 번호다. 번호는 요소가 사는 동안 그대로이고 다시 쓰지 않는다.
    struct Published {
        WeakPtr<Element> element;
        uint32 id = 0;
    };
    struct ElementHash {
        uint64 operator()(const Element* element) const noexcept;
    };
    using PublishedMap = HashMap<const Element*, Published, ElementHash>;

    // 앞 발행 때의 화면이다. 같으면 다시 만들지 않는다.
    struct Seen {
        const Element* root = nullptr;
        uint64 revision = 0;
        uint32 width = 0;
        uint32 height = 0;
        // 여기부터는 바뀌면 간격을 기다리지 않는다.
        const Element* focus = nullptr;
        // 초점이 있는 편집 칸의 글과 선택이다. 판독기는 화살표를 누른 뒤 caret이 옮겨질 때까지
        // 0.1초 남짓만 기다린다.
        uint64 text = 0;
        bool windowFocused = false;
        bool blocked = false;
    };

    Seen Look(bool blocked) const noexcept;
    // 도구가 떠났다. 다시 오면 처음부터 새로 낸다(번호는 이어서 센다).
    void Forget() noexcept;
    Result<UniquePtr<platform::AccessibilitySnapshot>> Build(const Seen& seen,
                                                             PublishedMap& published) noexcept;
    uint32 IdOf(const SharedPtr<Element>& element) noexcept;
    SharedPtr<Element> Find(uint32 id) noexcept;

    Allocator& allocator_;
    Application* app_;
    platform::Window* window_;
    PublishedMap published_;
    Seen seen_{};
    // 마지막 발행의 프레임 시각(초)이다.
    double publishedAt_ = 0;
    uint32 nextId_ = platform::AccessibilitySnapshot::RootId + 1;
    uint32 user_ = 0;
    // 도구가 보고 있는 동안 한 번이라도 냈다.
    bool hasPublished_ = false;
    bool pending_ = false;
    bool failureLogged_ = false;
    bool dialog_ = false;
};

} // namespace rocks::ui
