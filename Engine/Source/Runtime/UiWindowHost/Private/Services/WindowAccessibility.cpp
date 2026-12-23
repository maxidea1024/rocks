#include <UiWindowHost/Services/WindowAccessibility.h>

#include "AccessibilityConversion.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Move.h>
#include <UiWindowHost/WindowHostLog.h>

namespace rocks::ui {

namespace {

constexpr double PublishIntervalSeconds =
    static_cast<double>(WindowAccessibility::PublishIntervalMilliseconds) / 1000.0;

} // namespace

Result<SharedPtr<WindowAccessibility>>
WindowAccessibility::Attach(Allocator& allocator, Application& app,
                            platform::Window& window) noexcept {
    auto made = SharedPtr<WindowAccessibility>::TryMake(allocator, allocator, app, window);
    if (!made) {
        return made;
    }

    if (auto attached = app.SetAnnouncementService(made.Value()); !attached) {
        return Result<SharedPtr<WindowAccessibility>>::Failure(attached.Error());
    }

    window.SetAccessibilityEnabled(true);
    return made;
}

WindowAccessibility::WindowAccessibility(Allocator& allocator, Application& app,
                                         platform::Window& window) noexcept
    : allocator_(allocator), app_(&app), window_(&window), published_(allocator) {
}

WindowAccessibility::~WindowAccessibility() noexcept = default;

uint64 WindowAccessibility::ElementHash::operator()(const Element* element) const noexcept {
    return MixHash(static_cast<uint64>(reinterpret_cast<uptr>(element)));
}

void WindowAccessibility::Detach() noexcept {
    if (!window_) {
        return;
    }

    // 서비스를 떼면 마지막 참조가 사라질 수 있다.
    Application& app = *app_;
    window_->SetAccessibilityEnabled(false);
    window_ = nullptr;
    app_ = nullptr;
    published_.Reset();
    (void)app.SetAnnouncementService({});
}

void WindowAccessibility::SetEnabled(bool enabled) noexcept {
    if (window_) {
        window_->SetAccessibilityEnabled(enabled);
    }
}

void WindowAccessibility::SetUser(uint32 user) noexcept {
    user_ = user;
}

void WindowAccessibility::SetDialog(bool dialog) noexcept {
    dialog_ = dialog;
}

void WindowAccessibility::RunRequests(bool blocked) noexcept {
    if (!window_ || !window_->IsAccessibilityActive()) {
        return;
    }

    Array<platform::AccessibilityRequest> requests(allocator_);
    if (auto taken = window_->TakeAccessibilityRequests(requests); !taken) {
        // 꺼내지 못한 것은 창에 남아 다음 프레임에 다시 꺼낸다.
        Log::Warning(LogUiWindowHost, "Some accessibility requests are delayed: {Error}",
                     ErrorCodeName(taken.Error()));
    }

    if (blocked) {
        return;
    }

    for (const platform::AccessibilityRequest& request : requests) {
        // 앞 동작이 이 창에서 떼어 냈을 수 있다.
        if (!app_) {
            return;
        }

        if (const SharedPtr<Element> element = Find(request.node)) {
            (void)app_->PerformAccessibleAction(element, ToAccessibleAction(request.action),
                                                {.text = request.text.View(),
                                                 .number = request.number,
                                                 .user = user_,
                                                 .span = {.firstLine = request.span.firstLine,
                                                          .begin = request.span.begin,
                                                          .end = request.span.end}});
        }
    }
}

WindowAccessibility::Seen WindowAccessibility::Look(bool blocked) const noexcept {
    Seen now;
    if (const SharedPtr<Element>& root = app_->GetRoot()) {
        now.root = root.Get();
        // 둘 다 늘기만 하므로 합이 같으면 그대로다.
        now.revision = root->SubtreePaintRevision() + root->PaintPlanRevision();
    }

    now.width = window_->Width();
    now.height = window_->Height();
    if (const SharedPtr<Element> focus = app_->GetFocus(user_)) {
        now.focus = focus.Get();
        now.text = focus->AccessibleTextRevision();
    }

    now.windowFocused = window_->HasFocus();
    now.blocked = blocked;
    return now;
}

void WindowAccessibility::Publish(bool blocked) noexcept {
    if (!window_ || !window_->IsAccessibilityActive()) {
        Forget();
        return;
    }

    const Seen now = Look(blocked);
    const bool urgent = !hasPublished_ || now.focus != seen_.focus || now.text != seen_.text ||
                        now.windowFocused != seen_.windowFocused || now.blocked != seen_.blocked;
    if (!urgent && now.root == seen_.root && now.revision == seen_.revision &&
        now.width == seen_.width && now.height == seen_.height) {
        pending_ = false;
        return;
    }

    const double time = app_->GetFrameTime().current;
    // 시계를 바꾸면 시각이 뒤로 갈 수 있다. 그때는 기다리지 않는다.
    if (!urgent && time >= publishedAt_ && time - publishedAt_ < PublishIntervalSeconds) {
        pending_ = true;
        return;
    }

    PublishedMap published(allocator_);
    auto built = Build(now, published);
    if (!built) {
        pending_ = true;
        if (!failureLogged_) {
            failureLogged_ = true;
            Log::Warning(LogUiWindowHost,
                         "The accessibility tree of a window could not be updated: {Error}",
                         ErrorCodeName(built.Error()));
        }

        return;
    }

    published_ = Move(published);
    seen_ = now;
    publishedAt_ = time;
    hasPublished_ = true;
    pending_ = false;
    failureLogged_ = false;
    window_->PublishAccessibility(Move(built.Value()));
    // 듣는 도구가 없으면 창이 이 발행에서 꺼진다. 다음 발행 전에 도구가 돌아와도 새로 낸다.
    if (!window_->IsAccessibilityActive()) {
        Forget();
    }
}

void WindowAccessibility::Forget() noexcept {
    published_.Reset();
    hasPublished_ = false;
    pending_ = false;
}

Result<UniquePtr<platform::AccessibilitySnapshot>>
WindowAccessibility::Build(const Seen& seen, PublishedMap& published) noexcept {
    using Made = Result<UniquePtr<platform::AccessibilitySnapshot>>;
    auto tree = app_->AccessibleTree(user_);
    if (!tree) {
        return Made::Failure(tree.Error());
    }

    auto snapshot = UniquePtr<platform::AccessibilitySnapshot>::TryMake(allocator_, allocator_);
    if (!snapshot) {
        return snapshot;
    }

    if (auto reserved = published.Reserve(tree.Value().Size()); !reserved) {
        return Made::Failure(reserved.Error());
    }

    const Vec2 size{static_cast<float>(seen.width), static_cast<float>(seen.height)};
    platform::AccessibilityNode window(allocator_);
    window.id = platform::AccessibilitySnapshot::RootId;
    window.role =
        dialog_ ? platform::AccessibilityRole::Dialog : platform::AccessibilityRole::Window;
    window.enabled = !seen.blocked;
    window.bounds = {{0, 0}, {static_cast<int32>(seen.width), static_cast<int32>(seen.height)}};
    if (auto added = snapshot.Value()->TryAdd(Move(window), IndexNone); !added) {
        return Made::Failure(added.Error());
    }

    for (AccessibleNode& source : tree.Value()) {
        const SharedPtr<Element> element = source.native.Lock();
        const uint32 id = IdOf(element);
        platform::AccessibilityNode node(allocator_);
        node.id = id;
        node.focused = source.focused && seen.windowFocused && !seen.blocked;
        // 트리의 노드는 모두 창 노드 뒤에 같은 차례로 들어간다.
        const usize parent = source.parent == IndexNone ? 0 : source.parent + 1;
        if (source.document) {
            auto document = ToAccessibilityText(allocator_, Move(*source.document));
            if (!document) {
                return Made::Failure(document.Error());
            }

            node.document = Move(document.Value());
        }

        FillAccessibilityNode(Move(source), {{0, 0}, size}, node);
        node.enabled = node.enabled && !seen.blocked;
        if (auto added = snapshot.Value()->TryAdd(Move(node), parent); !added) {
            return Made::Failure(added.Error());
        }

        const Element* key = element.Get();
        if (auto kept = published.Insert(key, Published{WeakPtr<Element>(element), id}); !kept) {
            return Made::Failure(kept.Error());
        }
    }

    return snapshot;
}

uint32 WindowAccessibility::IdOf(const SharedPtr<Element>& element) noexcept {
    // 주소가 같아도 앞 요소가 이미 풀렸으면 다른 요소다.
    const Published* known = published_.Find(element.Get());
    return known && known->element.Lock() ? known->id : nextId_++;
}

SharedPtr<Element> WindowAccessibility::Find(uint32 id) noexcept {
    SharedPtr<Element> found;
    published_.ForEach([&found, id](const Element* const&, const Published& entry) noexcept {
        if (entry.id == id) {
            found = entry.element.Lock();
        }
    });
    return found;
}

bool WindowAccessibility::IsPublishPending() const noexcept {
    return pending_;
}

void WindowAccessibility::Announce(StringView text) noexcept {
    if (window_) {
        window_->AnnounceAccessibility(text);
    }
}

} // namespace rocks::ui
