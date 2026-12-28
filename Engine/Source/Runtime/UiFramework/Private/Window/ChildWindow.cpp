#include <UiFramework/Window/ChildWindow.h>

#include <Core/Move.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Application/Application.h>

namespace rocks::ui {

ChildWindow::ChildWindow(Allocator& allocator) noexcept
    : allocator_(allocator), forwarded_(allocator) {
}

ChildWindow::~ChildWindow() noexcept {
    Close();
}

Result<void> ChildWindow::Open(const Element& element, ChildWindowRequest&& request,
                               const SharedPtr<Element>& content) noexcept {
    if (IsOpen()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const UiHostServices* host = element.FindUiHostServices();
    if (host == nullptr || !host->ChildWindows()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 여는 동안 연 요소가 사라져도 서비스는 남는다.
    const SharedPtr<ChildWindowService> service = host->ChildWindows();
    Delegate<void()> onClosed = Move(request.onClosed);
    request.onClosed = Delegate<void()>::CreateLambda([this]() noexcept { OnClosed(); });
    auto opened = service->OpenChild(Move(request), content);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    service_ = service;
    id_ = opened.Value();
    content_ = WeakPtr<Element>(content);
    onClosed_ = Move(onClosed);
    return Result<void>::Success();
}

Result<void> ChildWindow::ForwardCommands(const Element& element,
                                          Span<const Guid> commands) noexcept {
    const Application* opener = Application::Find(element);
    const SharedPtr<Element> content = content_.Lock();
    Application* app = IsOpen() && content ? Application::Find(*content) : nullptr;
    if (opener == nullptr || app == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    for (const Guid& id : commands) {
        const SharedPtr<CommandList> source = opener->FindWindowCommands(element, id);
        if (!source) {
            continue;
        }

        SharedPtr<CommandList> list;
        for (const Forwarded& entry : forwarded_) {
            if (entry.source == source.Get()) {
                list = entry.list;
            }
        }

        if (!list) {
            auto made = SharedPtr<CommandList>::TryMake(allocator_, allocator_,
                                                        source->Definitions(), source->Bindings());
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            list = made.Value();
            if (auto kept = forwarded_.TryPushBack({.source = source.Get(), .list = list}); !kept) {
                return kept;
            }

            if (auto added = app->AddWindowCommands(list); !added) {
                (void)forwarded_.TryPopBack();
                return added;
            }
        }

        const WeakPtr<CommandList> weak(source);
        auto mapped =
            list->Map(id, {.execute = Delegate<void()>::CreateLambda([weak, id]() noexcept {
                               if (const SharedPtr<CommandList> target = weak.Lock()) {
                                   (void)target->Execute(id);
                               }
                           }),
                           .canExecute = Delegate<bool()>::CreateLambda([weak, id]() noexcept {
                               const SharedPtr<CommandList> target = weak.Lock();
                               return target && target->IsEnabled(id);
                           })});
        if (!mapped) {
            return mapped;
        }
    }

    return Result<void>::Success();
}

void ChildWindow::Close() noexcept {
    if (!IsOpen()) {
        return;
    }

    // 창은 다음 프레임에 빠진다. 그 전에 온 키가 연 창의 명령을 부르지 않게 한다.
    if (const SharedPtr<Element> content = content_.Lock()) {
        if (Application* app = Application::Find(*content)) {
            for (const Forwarded& entry : forwarded_) {
                app->RemoveWindowCommands(*entry.list);
            }
        }
    }

    // 연 창이 이미 빠졌으면 창도 없다(NotFound).
    (void)service_->CloseChild(id_);
    Forget();
}

void ChildWindow::Reveal() noexcept {
    if (IsOpen()) {
        (void)service_->RevealChild(id_);
    }
}

void ChildWindow::OnClosed() noexcept {
    const Delegate<void()> closed = Move(onClosed_);
    Forget();
    // 받는 쪽이 이 객체를 부술 수 있어 마지막에 부른다.
    closed.ExecuteIfBound();
}

void ChildWindow::Forget() noexcept {
    service_.Reset();
    id_ = 0;
    content_ = {};
    forwarded_.Clear();
    onClosed_ = {};
}

} // namespace rocks::ui
