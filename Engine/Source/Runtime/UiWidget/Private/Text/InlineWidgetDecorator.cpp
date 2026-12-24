#include "InlineWidgetDecorator.h"

#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Text/RichTextWidgetDecorator.generated.h>

namespace rocks::ui {

namespace {

constexpr StringView InlineAltAttribute = "alt";

} // namespace

InlineWidgetDecorator::InlineWidgetDecorator(Allocator& allocator, ObjectRegistry& objects,
                                             ObjectHandle decorator, ObjectHandle owner) noexcept
    : objects_(objects), decorator_(decorator), owner_(owner), hosts_(allocator) {
}

bool InlineWidgetDecorator::Supports(const RichTextTagView& tag) const noexcept {
    if (closed_) {
        return false;
    }

    auto decorator = objects_.Resolve<RichTextWidgetDecorator>(objects_.OwnerAccess(), decorator_);
    return decorator && decorator.Value().Get().Value()->Supports(tag);
}

Result<RichTextDecoration> InlineWidgetDecorator::Decorate(Allocator& allocator,
                                                           const RichTextTagView& tag,
                                                           const FontStyle&) noexcept {
    using Made = Result<RichTextDecoration>;
    if (!remains_) {
        auto remains = SharedPtr<InlineWidgetRemains>::TryMake(allocator, allocator);
        if (!remains) {
            return Made::Failure(remains.Error());
        }

        remains_ = Move(remains.Value());
    }

    // 붙기 전에 글자를 바꿔 버려진 앞 Widget이 쌓이지 않게 한다. hook이 이 데코레이터를 닫았을 수
    // 있다.
    remains_->ReleaseAll(objects_);
    if (closed_) {
        return Made::Failure(ErrorCode::Destroyed);
    }

    // 죽은 항목을 먼저 치운다(다시 만들 때마다 앞 Element가 사라진다).
    for (usize i = hosts_.Size(); i > 0; --i) {
        if (!hosts_[i - 1].Lock()) {
            (void)hosts_.TryRemoveAtSwap(i - 1);
        }
    }

    const auto access = objects_.OwnerAccess();
    auto decorator = objects_.ResolveForWrite<RichTextWidgetDecorator>(access, decorator_);
    if (!decorator) {
        return Made::Failure(decorator.Error());
    }

    auto made = decorator.Value().Get().Value()->CreateWidget(objects_, owner_, tag);
    if (!made) {
        return Made::Failure(made.Error());
    }

    auto borrowed = objects_.ResolveForWrite<Widget>(access, made.Value().Handle());
    if (!borrowed) {
        return Made::Failure(borrowed.Error());
    }

    Widget& widget = *borrowed.Value().Get().Value();
    if (widget.CachedElement()) {
        return Made::Failure(ErrorCode::AlreadyExists);
    }

    auto content = widget.TakeElement(objects_);
    if (!content) {
        return Made::Failure(content.Error());
    }

    WeakPtr<UiHostServices> services;
    if (auto owner = objects_.Resolve<Widget>(access, owner_)) {
        if (const SharedPtr<Element> text = owner.Value().Get().Value()->CachedElement()) {
            services = WeakPtr<UiHostServices>(text->FindUiHostServicesRef());
        }
    }

    auto host = SharedPtr<InlineWidgetHost>::TryMake(allocator, allocator, objects_,
                                                     Move(made.Value()), Move(services),
                                                     WeakPtr<InlineWidgetRemains>(remains_));
    if (!host) {
        widget.ReleaseElements();
        return Made::Failure(host.Error());
    }

    auto attached = host.Value()->TryAddChild(content.Value());
    if (attached) {
        attached = hosts_.TryPushBack(WeakPtr<InlineWidgetHost>(host.Value()));
    }

    if (!attached) {
        host.Value()->Release();
        return Made::Failure(attached.Error());
    }

    RichTextDecoration decoration;
    decoration.object = true;
    decoration.kind = RichTextObjectKind::Element;
    decoration.element = host.Value();
    if (const Optional<StringView> alt = tag.Attribute(InlineAltAttribute)) {
        decoration.alt = *alt;
    }

    return Made::Success(Move(decoration));
}

void InlineWidgetDecorator::Close() noexcept {
    closed_ = true;
    // 해체 hook이 다시 들어와도 목록을 두 번 돌지 않게 옮겨 놓고 돈다.
    Array<WeakPtr<InlineWidgetHost>> hosts = Move(hosts_);
    for (const WeakPtr<InlineWidgetHost>& weak : hosts) {
        if (const SharedPtr<InlineWidgetHost> host = weak.Lock()) {
            host->Release();
        }
    }

    if (const SharedPtr<InlineWidgetRemains> remains = remains_) {
        remains->ReleaseAll(objects_);
    }
}

} // namespace rocks::ui
