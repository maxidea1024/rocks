#include <Core/Guid.h>
#include <Object/ConstructionContext.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Core/Widget.generated.h>

namespace rocks::ui {

namespace {

// tree부터 바깥 트리로 올라가며 found(tree)가 참인 첫 트리를 찾는다(Outer 사슬: 트리 → UserWidget →
// 그 위젯을 든 트리나 목록 Widget → …). 끝까지 없거나 사슬을 읽지 못하면 거짓이다.
template <class Found>
bool VisitOuterTrees(ObjectRegistry& objects, ObjectHandle tree, Found&& found) noexcept {
    const auto access = objects.OwnerAccess();
    ObjectHandle current = tree;
    for (;;) {
        auto outer = objects.GetOuter(access, current);
        if (!outer || outer.Value().IsNull()) {
            return false;
        }

        current = outer.Value();
        auto outerTree = objects.Resolve<WidgetTree>(access, current);
        if (outerTree && found(*outerTree.Value().Get().Value())) {
            return true;
        }
    }
}

bool HasClipboard(const Platform& platform) noexcept {
    return platform.readClipboardText != nullptr || platform.writeClipboardText != nullptr;
}

} // namespace

WidgetTree::WidgetTree(Allocator& allocator) noexcept : namedSlotBindings_(allocator) {
}

Result<RootRef<Widget>> WidgetTree::ConstructWidget(ObjectRegistry& objects, TypeId type,
                                                    StringView name) noexcept {
    auto id = TryNewGuid();
    if (!id) {
        return Result<RootRef<Widget>>::Failure(id.Error());
    }

    const auto access = objects.OwnerAccess();
    ConstructionContext transaction(objects, access);
    auto handle = transaction.Create<Widget>(type, Handle(), name);
    if (!handle) {
        return Result<RootRef<Widget>>::Failure(handle.Error());
    }

    auto value = transaction.GetForWrite<Widget>(handle.Value());
    if (!value) {
        return Result<RootRef<Widget>>::Failure(value.Error());
    }

    value.Value()->stableId_ = id.Value();
    auto root = transaction.Commit();
    if (!root) {
        return Result<RootRef<Widget>>::Failure(root.Error());
    }

    return objects.TryPin<Widget>(access, handle.Value());
}

void WidgetTree::SetTextShaper(const SharedPtr<TextShaper>& shaper) noexcept {
    textShaper_ = shaper;
}

const SharedPtr<TextShaper>& WidgetTree::GetTextShaper() const noexcept {
    return textShaper_;
}

SharedPtr<TextShaper> WidgetTree::FindTextShaper(ObjectRegistry& objects) const noexcept {
    SharedPtr<TextShaper> shaper = textShaper_;
    if (!shaper) {
        VisitOuterTrees(objects, Handle(), [&shaper](const WidgetTree& outer) noexcept {
            shaper = outer.textShaper_;
            return static_cast<bool>(shaper);
        });
    }

    return shaper;
}

void WidgetTree::SetPlatform(Platform platform) noexcept {
    platform_ = platform;
}

Platform WidgetTree::GetPlatform() const noexcept {
    return platform_;
}

Platform WidgetTree::FindPlatform(ObjectRegistry& objects) const noexcept {
    Platform platform = platform_;
    if (!HasClipboard(platform)) {
        VisitOuterTrees(objects, Handle(), [&platform](const WidgetTree& outer) noexcept {
            if (!HasClipboard(outer.platform_)) {
                return false;
            }

            platform = outer.platform_;
            return true;
        });
    }

    return platform;
}

ObjectHandle WidgetTree::RootWidget() const noexcept {
    return root_.Handle();
}

ObjectHandle WidgetTree::NamedSlotContent(StringView slot) const noexcept {
    for (usize index = 0; index < namedSlotBindings_.Size(); ++index) {
        if (EqualsIgnoringAsciiCase(namedSlotBindings_[index].slotName.View(), slot)) {
            return namedSlotBindings_[index].content.Handle();
        }
    }

    return ObjectHandle{};
}

const StructRefArray<WidgetNamedSlotBinding>& WidgetTree::NamedSlotBindings() const noexcept {
    return namedSlotBindings_;
}

Result<void> WidgetTree::SetNamedSlotContent(ObjectRegistry& objects, StringView slot,
                                             ObjectHandle widget) noexcept {
    if (slot.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto access = objects.OwnerAccess();
    usize found = namedSlotBindings_.Size();
    for (usize index = 0; index < namedSlotBindings_.Size(); ++index) {
        if (EqualsIgnoringAsciiCase(namedSlotBindings_[index].slotName.View(), slot)) {
            found = index;
            break;
        }
    }

    if (widget.IsNull()) {
        return found == namedSlotBindings_.Size()
                   ? Result<void>::Success()
                   : objects.RemoveElementAt(access, Handle(), namedSlotBindings_, found);
    }

    auto outer = objects.GetOuter(access, widget);
    if (!outer) {
        return Result<void>::Failure(outer.Error());
    }

    if (outer.Value() != Handle()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    auto content = objects.Resolve<Widget>(access, widget);
    if (!content) {
        return Result<void>::Failure(content.Error());
    }

    if (widget == root_.Handle() || !content.Value().Get().Value()->slot_.Handle().IsNull()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    for (usize index = 0; index < namedSlotBindings_.Size(); ++index) {
        if (index != found && namedSlotBindings_[index].content.Handle() == widget) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    if (found == namedSlotBindings_.Size()) {
        auto added = objects.AddElement(access, Handle(), namedSlotBindings_);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        found = added.Value();
        if (auto named = namedSlotBindings_[found].slotName.TryAssign(slot); !named) {
            (void)objects.RemoveElementAt(access, Handle(), namedSlotBindings_, found);
            return named;
        }
    }

    return objects.SetElementReference(access, Handle(), namedSlotBindings_, found,
                                       namedSlotBindings_[found].content, widget);
}

Result<void> WidgetTree::SetRoot(ObjectRegistry& objects, ObjectHandle widget) noexcept {
    if (root_.Handle() == widget) {
        return Result<void>::Success();
    }

    const auto access = objects.OwnerAccess();
    const auto host = host_.Lock();
    SharedPtr<Element> replacement;
    if (!widget.IsNull()) {
        auto outer = objects.GetOuter(access, widget);
        if (!outer) {
            return Result<void>::Failure(outer.Error());
        }

        if (outer.Value() != Handle()) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        auto content = objects.Resolve<Widget>(access, widget);
        if (!content) {
            return Result<void>::Failure(content.Error());
        }

        auto* value = content.Value().Get().Value();
        if (!value->slot_.Handle().IsNull()) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }

        if (host) {
            auto built = value->TakeElement(objects);
            if (!built) {
                return Result<void>::Failure(built.Error());
            }

            replacement = Move(built.Value());
            if (replacement->Parent()) {
                return Result<void>::Failure(ErrorCode::AlreadyExists);
            }
        }
    }

    const auto previous = root_.Handle();
    auto connected = objects.SetReference(access, Handle(), root_, widget);
    if (!connected || !host) {
        return connected;
    }

    auto old = host->ChildRefAt(0);
    if (old) {
        (void)host->RemoveChild(*old);
    }

    if (replacement) {
        auto attached = host->TryAddChild(replacement);
        if (!attached) {
            (void)objects.SetReference(access, Handle(), root_, previous);
            if (old) {
                (void)host->TryAddChild(old);
            }

            return attached;
        }
    }

    if (old) {
        auto content = objects.Resolve<Widget>(access, previous);
        if (content) {
            content.Value().Get().Value()->ReleaseElements();
        }
    }

    return Result<void>::Success();
}

Result<void> WidgetTree::AttachHost(ObjectRegistry& objects,
                                    const SharedPtr<Element>& host) noexcept {
    if (!host || host->ChildCount() || host_.Lock()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!root_.Handle().IsNull()) {
        auto borrowed = objects.Resolve<Widget>(objects.OwnerAccess(), root_.Handle());
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto built = borrowed.Value().Get().Value()->TakeElement(objects);
        if (!built) {
            return Result<void>::Failure(built.Error());
        }

        auto added = host->TryAddChild(built.Value());
        if (!added) {
            return added;
        }
    }

    host_ = WeakPtr<Element>(host);
    return Result<void>::Success();
}

void WidgetTree::DetachHost(ObjectRegistry& objects, Element& host) noexcept {
    if (auto live = host_.Lock(); live && live.Get() != &host) {
        return;
    }

    // 루트 Element를 루트 Widget 해제가 끝날 때까지 쥔다. 먼저 놓으면 안쪽 화면 컨테이너·목록이
    // 소멸자 길로 빠져 해체 통지가 다음 프레임으로 미뤄진다(Docs/Design/UiToolkit 21.4절).
    const SharedPtr<Element> child = host.ChildRefAt(0);
    DetachHostElements(host);
    if (child) {
        ReleaseRootWidget(objects);
    }
}

void WidgetTree::DetachHostElements(Element& host) noexcept {
    if (auto live = host_.Lock(); live && live.Get() != &host) {
        return;
    }

    host_ = {};
    if (auto child = host.ChildRefAt(0)) {
        (void)host.RemoveChild(*child);
    }
}

void WidgetTree::ReleaseRootWidget(ObjectRegistry& objects) noexcept {
    auto borrowed = objects.Resolve<Widget>(objects.OwnerAccess(), root_.Handle());
    if (borrowed) {
        borrowed.Value().Get().Value()->ReleaseElements();
    }
}

} // namespace rocks::ui
