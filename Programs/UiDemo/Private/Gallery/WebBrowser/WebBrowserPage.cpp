#include "WebBrowserPage.h"

#include "../../DemoLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <PlatformWindow/Clipboard.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiWindowHost/Text/FontTextShaper.h>

namespace rocks::ui::gallery {

namespace {

constexpr float ToolbarSpacing = 6;
constexpr float PageMargin = 10;

// 안내 문서의 주소다. 실제로 있는 서버가 아니며 요청하지 않는다(WebBrowserView::LoadText).
constexpr StringView WelcomeUrl = "https://uidemo.rocks.invalid/";

constexpr StringView WelcomePage = R"html(<!doctype html>
<html lang="en">
<title>Rocks Web Browser</title>
<style>
  body { margin: 0; padding: 32px; min-height: 100vh; box-sizing: border-box;
         font: 16px system-ui, sans-serif; color: #e6e6e6;
         background: linear-gradient(135deg, #1b2735, #3a1c4a); }
  h1 { margin-top: 0; }
  input, select, button { font: inherit; padding: 6px 10px; margin-right: 8px; }
  #ball { width: 48px; height: 48px; border-radius: 50%; background: #ff8a3d; margin: 24px 0;
          animation: move 3s ease-in-out infinite alternate; }
  @keyframes move { to { transform: translateX(320px) rotate(360deg); } }
</style>
<h1>This page is a texture in the Rocks UI</h1>
<p>Type an address above, or try the controls below.</p>
<input id="text" placeholder="Type here">
<select><option>One</option><option>Two</option><option>Three</option></select>
<button onclick="rocks.postMessage('Hello from the page: ' + text.value)">Send to the game</button>
<div id="ball"></div>
</html>)html";

} // namespace

Result<SharedPtr<WebBrowserPage>> WebBrowserPage::Create(GalleryContext& context) noexcept {
    auto page = SharedPtr<WebBrowserPage>::TryMake(context.allocator, context);
    if (!page) {
        return page;
    }

    auto built = page.Value()->Initialize(WeakPtr<WebBrowserPage>(page.Value()));
    return built ? Move(page) : Result<SharedPtr<WebBrowserPage>>::Failure(built.Error());
}

WebBrowserPage::WebBrowserPage(GalleryContext& context) noexcept : context_(context) {
}

SharedPtr<Element> WebBrowserPage::Root() const noexcept {
    return root_;
}

WebBrowserView& WebBrowserPage::View() const noexcept {
    return *view_;
}

Result<void> WebBrowserPage::Initialize(const WeakPtr<WebBrowserPage>& self) noexcept {
    Allocator& allocator = context_.allocator;
    auto shaper = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, context_.text);
    auto back = MakeTextButton(context_, "Back");
    auto forward = MakeTextButton(context_, "Forward");
    auto reload = MakeTextButton(context_, "Reload");
    auto status = MakeText(context_, "");
    auto view = SharedPtr<WebBrowserView>::TryMake(allocator, allocator);
    auto toolbar = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    auto stack = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    if (const auto error = FirstError(shaper, back, forward, reload, status, view, toolbar, stack);
        error != ErrorCode::None) {
        return Result<void>::Failure(error);
    }

    // 편집기의 클립보드는 창 세션의 것이다.
    auto address = SharedPtr<EditableTextBox>::TryMake(
        allocator, allocator, shaper.Value(),
        Platform{.readClipboardText = &platform::ReadClipboardText,
                 .writeClipboardText = &platform::WriteClipboardText},
        false);
    if (!address) {
        return Result<void>::Failure(address.Error());
    }

    if (auto ready = address.Value()->Initialize(WelcomeUrl, NormalFontSize); !ready) {
        return ready;
    }

    back_ = back.Value();
    forward_ = forward.Value();
    reload_ = reload.Value();
    status_ = status.Value();
    view_ = view.Value();
    address_ = address.Value();

    back_->SetOnClicked(Delegate<void()>::CreateLambda([self]() noexcept {
        if (auto page = self.Lock()) {
            page->view_->GoBack();
        }
    }));
    forward_->SetOnClicked(Delegate<void()>::CreateLambda([self]() noexcept {
        if (auto page = self.Lock()) {
            page->view_->GoForward();
        }
    }));
    reload_->SetOnClicked(Delegate<void()>::CreateLambda([self]() noexcept {
        if (auto page = self.Lock()) {
            page->view_->Reload();
        }
    }));
    address_->Editor().SetOnTextCommitted(
        Delegate<void(StringView, TextCommitReason)>::CreateLambda(
            [self](StringView text, TextCommitReason reason) noexcept {
                if (auto page = self.Lock(); page && reason == TextCommitReason::Enter) {
                    page->Open(text);
                }
            }));
    view_->SetOnUrlChanged(
        Delegate<void(StringView)>::CreateLambda([self](StringView url) noexcept {
            if (auto page = self.Lock()) {
                (void)page->address_->Editor().SetText(url);
                page->UpdateControls();
            }
        }));
    view_->SetOnTitleChanged(
        Delegate<void(StringView)>::CreateLambda([self](StringView title) noexcept {
            if (auto page = self.Lock()) {
                page->ShowStatus(title);
            }
        }));
    view_->SetOnStateChanged(
        Delegate<void(web::DocumentState)>::CreateLambda([self](web::DocumentState state) noexcept {
            if (auto page = self.Lock()) {
                if (state == web::DocumentState::Failed) {
                    page->ShowStatus("The page could not be loaded");
                }

                page->UpdateControls();
            }
        }));
    // 새 창 대신 같은 화면에서 연다.
    view_->SetOnPopupRequested(
        Delegate<void(StringView)>::CreateLambda([self](StringView url) noexcept {
            if (auto page = self.Lock()) {
                page->Open(url);
            }
        }));
    view_->SetOnScriptMessage(
        Delegate<void(StringView)>::CreateLambda([self](StringView message) noexcept {
            if (auto page = self.Lock()) {
                page->ShowStatus(message);
            }
        }));

    auto built = toolbar.Value()->SetSpacing(ToolbarSpacing);
    const SharedPtr<Element> buttons[] = {back_, forward_, reload_};
    for (const auto& button : buttons) {
        if (built) {
            built = toolbar.Value()->TryAddChild(button);
        }
    }

    if (built) {
        built = toolbar.Value()->TryAddSlot(
            address_, {.rule = StackSizeRule::Fill, .alignment = StackAlignment::Center});
    }

    if (built) {
        built = stack.Value()->TryAddSlot(toolbar.Value(), {.before = PageMargin,
                                                            .after = ToolbarSpacing,
                                                            .crossBefore = PageMargin,
                                                            .crossAfter = PageMargin});
    }

    if (built) {
        built = stack.Value()->TryAddSlot(status_,
                                          {.after = ToolbarSpacing, .crossBefore = PageMargin});
    }

    if (built) {
        built = stack.Value()->TryAddSlot(view_, {.rule = StackSizeRule::Fill});
    }

    if (built) {
        built = view_->LoadText(WelcomePage, WelcomeUrl);
    }

    if (built) {
        root_ = stack.Value();
        UpdateControls();
    }

    return built;
}

void WebBrowserPage::Open(StringView address) noexcept {
    const bool hasScheme = address.Find(":") != StringView::NotFound;
    auto url =
        TryFormat(context_.allocator, "{}{}", StringView(hasScheme ? "" : "https://"), address);
    auto opened = url ? view_->LoadUrl(url.Value().View()) : Result<void>::Failure(url.Error());
    if (!opened) {
        Log::Warning(LogUiDemo, "The web address {Url} could not be opened ({Error})", address,
                     ErrorCodeName(opened.Error()));
        ShowStatus("The address could not be opened");
    }
}

void WebBrowserPage::ShowStatus(StringView message) noexcept {
    if (auto shown = context_.text.SetText(*status_, message, NormalFont); !shown) {
        Log::Warning(LogUiDemo, "The web page status could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

void WebBrowserPage::UpdateControls() noexcept {
    back_->SetEnabled(view_->CanGoBack());
    forward_->SetEnabled(view_->CanGoForward());
    reload_->SetEnabled(view_->HasPage());
}

} // namespace rocks::ui::gallery
