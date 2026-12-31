#include <Core/Diagnostics/Log.h>
#include <UiWebBrowser/WebBrowserPresenter.h>
#include <UiWebBrowser/WebBrowserView.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogWebBrowserPresenter{"UiWebBrowser"};

// Application 부착 자료 key다(주소만 쓴다 — const가 아니라 링커가 다른 상수와 접지 않는다).
char WebBrowserPresenterKey = 0;

} // namespace

Result<void> WebBrowserPresenter::Attach(Application& app, Allocator& allocator,
                                         web::BrowserEngine& engine,
                                         UiRenderer& renderer) noexcept {
    auto made =
        SharedPtr<WebBrowserPresenter>::TryMake(allocator, allocator, app, engine, renderer);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    made.Value()->self_ = WeakPtr<WebBrowserPresenter>(made.Value());
    if (auto added = app.AddAttachment(&WebBrowserPresenterKey, Move(made.Value())); !added) {
        return added;
    }

    // UiWindow는 만들면서 루트를 놓으므로 UiWindowSetListener가 부를 때는 뷰가 이미 붙어 있다.
    // 루트를 다시 놓아 그 뷰가 이 presenter를 찾게 한다.
    if (const SharedPtr<Element> root = app.GetRoot()) {
        app.SetRoot(root);
    }

    return Result<void>::Success();
}

WebBrowserPresenter* WebBrowserPresenter::Find(const Element& element) noexcept {
    const Application* app = Application::Find(element);
    return app ? static_cast<WebBrowserPresenter*>(app->FindAttachment(&WebBrowserPresenterKey))
               : nullptr;
}

WebBrowserPresenter::WebBrowserPresenter(Allocator& allocator, Application& app,
                                         web::BrowserEngine& engine, UiRenderer& renderer) noexcept
    : app_(app), engine_(engine), renderer_(renderer), views_(allocator) {
}

WebBrowserPresenter::~WebBrowserPresenter() noexcept {
    ReleaseViews();
}

void WebBrowserPresenter::OnShutdown() noexcept {
    timer_.Reset();
    ReleaseViews();
}

void WebBrowserPresenter::ReleaseViews() noexcept {
    while (!views_.IsEmpty()) {
        // Detach가 목록에서 자기를 뺀다.
        views_[views_.Size() - 1]->Detach();
    }
}

void WebBrowserPresenter::OnRootChanged() noexcept {
    timer_.Reset();
    if (views_.IsEmpty() || !app_.GetRoot()) {
        return;
    }

    if (auto started = StartTimer(); !started) {
        Log::Warning(LogWebBrowserPresenter,
                     "Web pages stop updating because the frame timer could not be started "
                     "({Error})",
                     ErrorCodeName(started.Error()));
    }
}

Result<void> WebBrowserPresenter::StartTimer() noexcept {
    const SharedPtr<Element>& root = app_.GetRoot();
    auto self = self_.Lock();
    if (!root || !self) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto timer = app_.StartFrameTimer(
        root, Delegate<void(double)>::CreateWeak(self, &WebBrowserPresenter::OnFrame));
    if (!timer) {
        return Result<void>::Failure(timer.Error());
    }

    timer_ = Move(timer.Value());
    return Result<void>::Success();
}

Result<void> WebBrowserPresenter::Add(WebBrowserView& view) noexcept {
    // 루트를 놓는 중이면 아직 타이머를 걸 루트가 없다. OnRootChanged가 건다.
    if (!timer_ && app_.GetRoot()) {
        if (auto started = StartTimer(); !started) {
            return started;
        }
    }

    return views_.TryPushBack(&view);
}

void WebBrowserPresenter::Remove(const WebBrowserView& view) noexcept {
    for (usize i = 0; i < views_.Size(); ++i) {
        if (views_[i] == &view) {
            (void)views_.TryRemoveAt(i);
            return;
        }
    }
}

void WebBrowserPresenter::OnFrame(double) noexcept {
    for (usize i = 0; i < views_.Size(); ++i) {
        views_[i]->Update();
    }

    // 엔진은 알림을 뷰에 쌓기만 하므로 이 안에서 뷰 목록이 바뀌지 않는다.
    engine_.Pump();

    // 처리기는 뷰를 떼거나 더할 수 있다. 그래서 자리를 건너뛴 뷰의 알림은 다음 프레임에 준다.
    for (usize i = 0; i < views_.Size(); ++i) {
        views_[i]->DispatchNotices();
    }

    if (views_.IsEmpty()) {
        timer_.Reset();
    }
}

} // namespace rocks::ui
