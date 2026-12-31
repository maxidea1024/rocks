#include <UiWebBrowser/UiWebBrowser.module.generated.h>
#include <UiWebBrowser/WebBrowserWidget.generated.h>

namespace rocks::ui {

Result<void> RegisterWebBrowserTypes(ModuleRegistration& registration) noexcept {
    return generated::UiWebBrowser::RegisterModuleTypes(registration);
}

WebBrowserWidget::WebBrowserWidget(Allocator& allocator) noexcept
    : initialUrl_(allocator), urlChanged_(allocator), titleChanged_(allocator),
      loadCompleted_(allocator), loadFailed_(allocator), popupRequested_(allocator),
      scriptMessage_(allocator), requestedUrl_(allocator) {
    InitDefaultClipping(WidgetClipping::ClipToBounds);
}

SharedPtr<WebBrowserView> WebBrowserWidget::View() const noexcept {
    const SharedPtr<Element> live = CachedElement();
    return live ? SharedPtr<WebBrowserView>(live, StaticElementCast<WebBrowserView>(live.Get()))
                : SharedPtr<WebBrowserView>{};
}

Result<void> WebBrowserWidget::LoadUrl(StringView url) noexcept {
    if (url.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto copied = requestedUrl_.TryAssign(url); !copied) {
        return copied;
    }

    const auto view = View();
    return view ? view->LoadUrl(url) : Result<void>::Success();
}

Result<void> WebBrowserWidget::LoadText(StringView html, StringView url) noexcept {
    const auto view = View();
    return view ? view->LoadText(html, url) : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> WebBrowserWidget::ExecuteScript(StringView script) noexcept {
    const auto view = View();
    return view ? view->ExecuteScript(script) : Result<void>::Failure(ErrorCode::NotReady);
}

StringView WebBrowserWidget::Url() const noexcept {
    if (const auto view = View()) {
        return view->Url();
    }

    return requestedUrl_.IsEmpty() ? initialUrl_.View() : requestedUrl_.View();
}

StringView WebBrowserWidget::Title() const noexcept {
    const auto view = View();
    return view ? view->Title() : StringView{};
}

Event<const String&>& WebBrowserWidget::OnUrlChanged() noexcept {
    return urlChanged_;
}

Event<const String&>& WebBrowserWidget::OnTitleChanged() noexcept {
    return titleChanged_;
}

Event<>& WebBrowserWidget::OnLoadCompleted() noexcept {
    return loadCompleted_;
}

Event<>& WebBrowserWidget::OnLoadFailed() noexcept {
    return loadFailed_;
}

Event<const String&>& WebBrowserWidget::OnPopupRequested() noexcept {
    return popupRequested_;
}

Event<const String&>& WebBrowserWidget::OnScriptMessage() noexcept {
    return scriptMessage_;
}

Result<SharedPtr<Element>> WebBrowserWidget::BuildElement(ObjectRegistry& objects) noexcept {
    Allocator& allocator = objects.ObjectAllocator();
    auto made = SharedPtr<WebBrowserView>::TryMake(allocator, allocator);
    if (!made) {
        return Result<SharedPtr<Element>>::Failure(made.Error());
    }

    WebBrowserView& view = *made.Value();
    if (auto applied = view.SetTransparent(supportsTransparency_); !applied) {
        return Result<SharedPtr<Element>>::Failure(applied.Error());
    }

    const String& url = requestedUrl_.IsEmpty() ? initialUrl_ : requestedUrl_;
    if (!url.IsEmpty()) {
        if (auto stored = view.LoadUrl(url.View()); !stored) {
            return Result<SharedPtr<Element>>::Failure(stored.Error());
        }
    }

    // 글 하나를 주는 요소 알림을 위젯 사건으로 잇는다. 다시 만든 요소가 있으면 옛것은 무시한다.
    const auto forward = [&objects, owner = Handle(),
                          native = &view](Event<const String&> WebBrowserWidget::* event) noexcept {
        return Delegate<void(StringView)>::CreateLambda([&objects, owner, native,
                                                         event](StringView text) noexcept {
            auto widget = objects.ResolveForWrite<WebBrowserWidget>(objects.OwnerAccess(), owner);
            if (!widget) {
                return;
            }

            auto* value = widget.Value().Get().Value();
            String copy(objects.ObjectAllocator());
            if (value->CachedElement().Get() != native || !copy.TryAssign(text)) {
                return;
            }

            (value->*event).Broadcast({objects, objects.OwnerAccess(), owner}, copy);
        });
    };
    view.SetOnUrlChanged(forward(&WebBrowserWidget::urlChanged_));
    view.SetOnTitleChanged(forward(&WebBrowserWidget::titleChanged_));
    view.SetOnPopupRequested(forward(&WebBrowserWidget::popupRequested_));
    view.SetOnScriptMessage(forward(&WebBrowserWidget::scriptMessage_));
    view.SetOnStateChanged(Delegate<void(web::DocumentState)>::CreateLambda(
        [&objects, owner = Handle(), native = &view](web::DocumentState state) noexcept {
            auto widget = objects.ResolveForWrite<WebBrowserWidget>(objects.OwnerAccess(), owner);
            if (!widget) {
                return;
            }

            auto* value = widget.Value().Get().Value();
            if (value->CachedElement().Get() != native) {
                return;
            }

            if (state == web::DocumentState::Completed) {
                value->loadCompleted_.Broadcast({objects, objects.OwnerAccess(), owner});
            } else if (state == web::DocumentState::Failed) {
                value->loadFailed_.Broadcast({objects, objects.OwnerAccess(), owner});
            }
        }));
    return Result<SharedPtr<Element>>::Success(Move(made.Value()));
}

} // namespace rocks::ui
