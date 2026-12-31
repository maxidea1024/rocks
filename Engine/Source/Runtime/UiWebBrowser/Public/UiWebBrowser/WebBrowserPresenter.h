#pragma once

#include <UiCore/Rendering/UiRenderer.h>
#include <UiFramework/Application/Application.h>
#include <WebBrowser/BrowserEngine.h>

namespace rocks::ui {

class WebBrowserView;

// 한 Application의 WebBrowserView에 웹 페이지 엔진과 렌더러를 잇는다. 호스트가 Application마다 한
// 번 Attach한다. 루트가 이미 있으면 다시 놓아 붙어 있던 뷰도 잇는다(입력 상태는 처음으로 돌아간다).
// Attach하지 않은 Application의 뷰는 바탕만 그린다.
//
// 뷰가 있는 동안만 프레임 타이머를 두어 엔진을 돌린다. Application이 닫히면 남은 뷰의 페이지와
// 텍스처를 모두 놓으므로, engine과 renderer는 Application이 닫힐 때까지 살아 있으면 된다.
//
// 스레드: 게임 lane에서만 쓴다.
//
// 사용 예:
//   if (auto* engine = browsers.Engine()) {
//       (void)WebBrowserPresenter::Attach(app, allocator, *engine, renderer);
//   }
class ROCKS_UIWEBBROWSER_API WebBrowserPresenter final : public ApplicationAttachment {
public:
    // 오류: 이미 붙였으면 AlreadyExists, 닫힌 Application이면 NotReady, 할당 실패 OutOfMemory.
    static Result<void> Attach(Application& app, Allocator& allocator, web::BrowserEngine& engine,
                               UiRenderer& renderer) noexcept;
    // element가 붙은 Application의 것이다. 없으면 nullptr이다.
    static WebBrowserPresenter* Find(const Element& element) noexcept;

    WebBrowserPresenter(Allocator& allocator, Application& app, web::BrowserEngine& engine,
                        UiRenderer& renderer) noexcept;
    ~WebBrowserPresenter() noexcept override;

    WebBrowserPresenter(const WebBrowserPresenter&) = delete;
    WebBrowserPresenter& operator=(const WebBrowserPresenter&) = delete;

    void OnShutdown() noexcept override;
    void OnRootChanged() noexcept override;

private:
    friend class WebBrowserView;

    Result<void> Add(WebBrowserView& view) noexcept;
    void Remove(const WebBrowserView& view) noexcept;
    Result<void> StartTimer() noexcept;
    void OnFrame(double elapsed) noexcept;
    void ReleaseViews() noexcept;

    Application& app_;
    web::BrowserEngine& engine_;
    UiRenderer& renderer_;
    WeakPtr<WebBrowserPresenter> self_;
    // 뷰가 스스로 넣고 뺀다(뷰 소멸자·다른 Application으로 옮김).
    Array<WebBrowserView*> views_;
    SharedPtr<UiTimer> timer_;
};

} // namespace rocks::ui
