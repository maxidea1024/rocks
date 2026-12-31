#pragma once

#include <Core/Result.h>
#include <WebBrowser/BrowserObserver.h>

namespace rocks::web {

// 화면 밖에 그리는 웹 페이지 하나다(UE IWebBrowserWindow). BrowserEngine이 만들고, 만든 엔진보다
// 먼저 부숴야 한다. 부수면 페이지를 닫고 그 뒤로 알림이 없다.
//
// 스레드: 게임 lane에서만 쓴다. 페이지 일은 다른 프로세스에서 돌므로 대부분의 함수는 요청만
// 보내고 결과는 BrowserObserver로 온다.
class Browser {
public:
    virtual ~Browser() noexcept = default;

    Browser(const Browser&) = delete;
    Browser& operator=(const Browser&) = delete;

    // url을 연다. 빈 주소는 InvalidArgument다.
    virtual Result<void> LoadUrl(StringView url) noexcept = 0;
    // html을 문서로 연다. url은 그 문서의 주소로 쓰인다(상대 경로·출처의 기준). 네트워크로 url을
    // 요청하지 않는다. http·https 주소가 아니면 InvalidArgument다.
    virtual Result<void> LoadText(StringView html, StringView url) noexcept = 0;
    virtual void Reload() noexcept = 0;
    virtual void StopLoad() noexcept = 0;

    virtual bool CanGoBack() const noexcept = 0;
    virtual bool CanGoForward() const noexcept = 0;
    virtual void GoBack() noexcept = 0;
    virtual void GoForward() noexcept = 0;

    // 주 프레임에서 script를 돌린다. 결과는 돌려주지 않는다(페이지가 window.rocks.postMessage로
    // 보낸다).
    virtual Result<void> ExecuteScript(StringView script) noexcept = 0;

    // 크기·배율을 바꾼다. 새 크기의 화면은 다음 OnFramePainted로 온다. 범위 밖은 InvalidArgument다.
    virtual Result<void> SetViewport(const BrowserViewport& viewport) noexcept = 0;
    // 보이지 않는 페이지는 그리기를 멈춘다.
    virtual void SetVisible(bool visible) noexcept = 0;
    virtual void SetFocused(bool focused) noexcept = 0;

    virtual void SendPointer(const BrowserPointer& pointer) noexcept = 0;
    // steps는 휠 칸 수다(위로 굴리면 +).
    virtual void SendWheel(Vec2 position, float steps, BrowserModifiers modifiers) noexcept = 0;
    virtual void SendTouch(const BrowserTouch& touch) noexcept = 0;
    virtual void SendKey(const BrowserKey& key) noexcept = 0;
    // 확정된 글자 하나(UTF-32)다.
    virtual void SendCharacter(uint32 codePoint, BrowserModifiers modifiers) noexcept = 0;

    // IME 조합이다. text는 조합 중인 글자 전체(UTF-16), 선택은 그 안의 위치다.
    virtual void SetComposition(Span<const char16_t> text, uint32 selectionBegin,
                                uint32 selectionLength) noexcept = 0;
    virtual void CommitComposition(Span<const char16_t> text) noexcept = 0;
    virtual void CancelComposition() noexcept = 0;

protected:
    Browser() noexcept = default;
};

} // namespace rocks::web
