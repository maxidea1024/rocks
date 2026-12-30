#pragma once

#include <Core/Text/String.h>
#include <UiWebBrowser/WebBrowserView.h>
#include <UiWidget/Core/Widget.h>

namespace rocks::ui {

// UiWebBrowser의 위젯 형식을 등록한다(시험·도구 — 엔진은 모듈을 띄울 때 스스로 등록한다).
ROCKS_UIWEBBROWSER_API Result<void>
RegisterWebBrowserTypes(ModuleRegistration& registration) noexcept;

// 웹 페이지를 보여 주는 위젯이다(UE UWebBrowser — Element는 WebBrowserView). 화면에 있는 동안만
// 페이지가 있고, 화면에서 떼면 닫는다. 웹 엔진 플러그인이 없으면 바탕만 보인다.
//
// 사용 예:
//   (void)widget->LoadUrl("https://example.com");
//   (void)widget->OnScriptMessage().TryAddLambda([](const String& message) noexcept { ... });
//   // 페이지: window.rocks.postMessage("ready");
ROCKS_CLASS()
class ROCKS_UIWEBBROWSER_API WebBrowserWidget final : public Widget {
    ROCKS_GENERATED_BODY()
public:
    explicit WebBrowserWidget(Allocator& allocator) noexcept;

    // 주소를 연다. 화면에 없으면 화면에 만들 때 연다(initialUrl보다 앞선다). 빈 주소는
    // InvalidArgument다.
    Result<void> LoadUrl(StringView url) noexcept;
    // html을 url 주소의 문서로 연다. 화면에 없으면 NotReady다.
    Result<void> LoadText(StringView html, StringView url) noexcept;
    // 주 프레임에서 script를 돌린다. 페이지가 아직 없으면 NotReady다.
    Result<void> ExecuteScript(StringView script) noexcept;
    // 지금 주소와 제목이다. 화면에 없으면 주소는 다음에 열 주소, 제목은 빈 글자다.
    StringView Url() const noexcept;
    StringView Title() const noexcept;
    // 뒤로·앞으로·다시 읽기는 요소로 한다. 화면에 없으면 빈 포인터다.
    //   if (auto view = widget->View()) { view->GoBack(); }
    SharedPtr<WebBrowserView> View() const noexcept;

    Event<const String&>& OnUrlChanged() noexcept;
    Event<const String&>& OnTitleChanged() noexcept;
    Event<>& OnLoadCompleted() noexcept;
    Event<>& OnLoadFailed() noexcept;
    // 페이지가 새 창을 열려고 했다(창은 열리지 않는다).
    Event<const String&>& OnPopupRequested() noexcept;
    // 페이지가 window.rocks.postMessage로 보낸 글이다. 믿지 않는 값으로 다룬다.
    Event<const String&>& OnScriptMessage() noexcept;

protected:
    Result<SharedPtr<Element>> BuildElement(ObjectRegistry& objects) noexcept override;

private:
    ROCKS_PROPERTY(ReadOnly, Name = "initialUrl", Edit, Category = "Browser",
                   DisplayName = "Initial URL",
                   Help = "Address opened when the widget first appears on screen.")
    String initialUrl_;
    ROCKS_PROPERTY(ReadOnly, Name = "supportsTransparency", Edit, Category = "Browser",
                   Help = "Shows the UI behind the page where the page paints nothing.")
    bool supportsTransparency_ = false;
    ROCKS_PROPERTY(Transient, ScriptAssignable, Name = "urlChanged", Params = "url")
    Event<const String&> urlChanged_;
    ROCKS_PROPERTY(Transient, ScriptAssignable, Name = "titleChanged", Params = "title")
    Event<const String&> titleChanged_;
    ROCKS_PROPERTY(Transient, ScriptAssignable, Name = "loadCompleted")
    Event<> loadCompleted_;
    ROCKS_PROPERTY(Transient, ScriptAssignable, Name = "loadFailed")
    Event<> loadFailed_;
    ROCKS_PROPERTY(Transient, ScriptAssignable, Name = "popupRequested", Params = "url")
    Event<const String&> popupRequested_;
    ROCKS_PROPERTY(Transient, ScriptAssignable, Name = "scriptMessage", Params = "message")
    Event<const String&> scriptMessage_;
    // 마지막으로 열라고 한 주소다. 화면을 다시 만들면 이것을 연다(비면 initialUrl).
    ROCKS_NATIVE() String requestedUrl_;
};

} // namespace rocks::ui
