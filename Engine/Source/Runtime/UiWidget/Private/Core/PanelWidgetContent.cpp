#include <Core/ScopeExit.h>
#include <UiWidget/Core/PanelWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetSlot.generated.h>

namespace rocks::ui {

Result<void> PanelWidget::ReplaceSingleContent(ObjectRegistry& objects,
                                               ObjectHandle next) noexcept {
    if (exchanging_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (ChildCount() == 0) {
        if (next.IsNull()) {
            return Result<void>::Success();
        }

        auto added = AddChild(objects, next);
        return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    }

    const auto access = objects.OwnerAccess();
    const auto id = SlotAt(0);
    auto slotBorrow = objects.ResolveForWrite<WidgetSlot>(access, id);
    if (!slotBorrow) {
        return Result<void>::Failure(slotBorrow.Error());
    }

    auto& slot = *slotBorrow.Value().Get().Value();
    const auto previous = slot.Content();
    if (previous == next) {
        return Result<void>::Success();
    }

    if (next.IsNull()) {
        return RemoveChild(objects, previous);
    }

    auto before = objects.ResolveForWrite<Widget>(access, previous);
    if (!before) {
        return Result<void>::Failure(before.Error());
    }

    auto after = objects.ResolveForWrite<Widget>(access, next);
    if (!after) {
        return Result<void>::Failure(after.Error());
    }

    auto& oldChild = *before.Value().Get().Value();
    auto& newChild = *after.Value().Get().Value();
    auto valid = ValidateNewChild(objects, newChild);
    if (!valid) {
        return valid;
    }

    exchanging_ = true;
    const auto guard = MakeScopeExit([this]() noexcept { exchanging_ = false; });

    // TakeElement는 사용자 OnConstruct를 호출할 수 있다. 이전 모델과 화면을 둔 채 새 화면부터
    // 만든다.
    auto panel = CachedElement();
    SharedPtr<Element> oldElement, newElement;
    if (panel) {
        oldElement = oldChild.CachedElement();
        if (!oldElement || oldElement->Parent() != &ChildHost(*panel)) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        auto built = newChild.TakeElement(objects);
        if (!built) {
            return Result<void>::Failure(built.Error());
        }

        newElement = Move(built.Value());
        if (panel != CachedElement() || newElement->Parent() ||
            oldElement->Parent() != &ChildHost(*panel)) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        valid = ValidateNewChild(objects, newChild);
        if (!valid) {
            return valid;
        }
    }

    // 기존 슬롯의 신원과 소유자를 보존하고 양쪽 참조를 함께 교체한다.
    auto saved = objects.SetReference(access, next, newChild.slot_, id);
    if (!saved) {
        return saved;
    }

    saved = objects.SetReference(access, id, slot.content_, next);
    if (!saved) {
        (void)objects.SetReference(access, next, newChild.slot_, {});
        return saved;
    }

    saved = objects.SetReference(access, previous, oldChild.slot_, {});
    if (saved && panel) {
        Element& host = ChildHost(*panel);
        if (host.RemoveChild(*oldElement)) {
            // 여백과 정렬은 자식 Element가 들므로 처음 붙일 때와 같은 길로 슬롯의 배치를 넣는다.
            saved = AttachChild(objects, id, *panel, newElement);
            if (!saved) {
                // 옛 Element는 자기 배치를 그대로 들고 있다.
                (void)host.TryAddChild(oldElement);
            }
        } else {
            saved = Result<void>::Failure(ErrorCode::WrongContext);
        }
    }

    if (!saved) {
        (void)objects.SetReference(access, previous, oldChild.slot_, id);
        (void)objects.SetReference(access, id, slot.content_, previous);
        (void)objects.SetReference(access, next, newChild.slot_, {});
        return saved;
    }

    if (panel) {
        oldChild.ReleaseElements();
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
