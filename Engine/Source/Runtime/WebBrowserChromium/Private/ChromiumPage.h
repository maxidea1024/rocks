#pragma once

#include "ChromiumApi.h"

#include <WebBrowser/Browser.h>
#include <WebBrowser/BrowserEngine.h>

namespace rocks::web {

class ChromiumClient;
class ChromiumEngine;

// CEF 화면 밖 브라우저 하나다(Browser 구현). CEF 호출은 모두 OnChromiumThread로 보낸다.
class ChromiumPage final : public Browser {
public:
    ChromiumPage(ChromiumEngine& engine, BrowserObserver& observer) noexcept;
    ~ChromiumPage() noexcept override;

    // CEF 브라우저를 만든다. 한 번만 부른다. 실패하면 이 객체를 버린다.
    Result<void> Open(Allocator& allocator, const BrowserDesc& desc) noexcept;
    // 쌓인 알림을 관찰자에 전한다(엔진의 Pump).
    void Deliver() noexcept;

    Result<void> LoadUrl(StringView url) noexcept override;
    Result<void> LoadText(StringView html, StringView url) noexcept override;
    void Reload() noexcept override;
    void StopLoad() noexcept override;
    bool CanGoBack() const noexcept override;
    bool CanGoForward() const noexcept override;
    void GoBack() noexcept override;
    void GoForward() noexcept override;
    Result<void> ExecuteScript(StringView script) noexcept override;
    Result<void> SetViewport(const BrowserViewport& viewport) noexcept override;
    void SetVisible(bool visible) noexcept override;
    void SetFocused(bool focused) noexcept override;
    void SendPointer(const BrowserPointer& pointer) noexcept override;
    void SendWheel(Vec2 position, float steps, BrowserModifiers modifiers) noexcept override;
    void SendTouch(const BrowserTouch& touch) noexcept override;
    void SendKey(const BrowserKey& key) noexcept override;
    void SendCharacter(uint32 codePoint, BrowserModifiers modifiers) noexcept override;
    void SetComposition(Span<const char16_t> text, uint32 selectionBegin,
                        uint32 selectionLength) noexcept override;
    void CommitComposition(Span<const char16_t> text) noexcept override;
    void CancelComposition() noexcept override;

private:
    Result<void> Navigate(StringView url) noexcept;
    // macOS에서 Cmd+C 같은 편집 단축키를 명령으로 보낸다. 보냈으면 참이다(CEF 스레드).
    bool SendEditCommand(const BrowserKey& key) noexcept;

    ChromiumEngine& engine_;
    BrowserObserver& observer_;
    // 참조 하나를 가진다.
    ChromiumClient* client_ = nullptr;
    ChromiumRef<cef_browser_t> browser_;
    ChromiumRef<cef_browser_host_t> host_;
};

} // namespace rocks::web
