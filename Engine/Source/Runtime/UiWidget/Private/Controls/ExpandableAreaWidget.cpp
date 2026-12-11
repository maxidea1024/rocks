#include <UiWidget/Controls/ExpandableAreaWidget.generated.h>
#include <UiWidget/Controls/ExpandableAreaSlot.generated.h>
#include <UiFramework/Layout/ExpandableArea.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

ExpandableAreaWidget::ExpandableAreaWidget(Allocator& allocator) noexcept
    : PanelWidget(allocator), changed_(allocator) {
    InitDefaultClipping(WidgetClipping::ClipToBounds);
}

usize ExpandableAreaWidget::MaxChildren() const noexcept {
    return 2;
}

TypeId ExpandableAreaWidget::SlotType() const noexcept {
    return GeneratedType<ExpandableAreaSlot>::Id();
}

Result<ObjectHandle> ExpandableAreaWidget::AddSection(ObjectRegistry& objects, ObjectHandle child,
                                                      bool header) noexcept {
    for (usize i = 0; i < ChildCount(); ++i) {
        auto slot = objects.Resolve<ExpandableAreaSlot>(objects.OwnerAccess(), SlotAt(i));
        if (!slot) {
            return Result<ObjectHandle>::Failure(slot.Error());
        }

        if (slot.Value().Get().Value()->IsHeader() == header) {
            return Result<ObjectHandle>::Failure(ErrorCode::AlreadyExists);
        }
    }

    return AddChildWithSlot(
        objects, child,
        ConfigureSlot::CreateLambda([header](ObjectRegistry& registry, ObjectHandle id) noexcept {
            auto slot = registry.ResolveForWrite<ExpandableAreaSlot>(registry.OwnerAccess(), id);
            if (!slot) {
                return Result<void>::Failure(slot.Error());
            }

            slot.Value().Get().Value()->header_ = header;
            return Result<void>::Success();
        }));
}

Result<ObjectHandle> ExpandableAreaWidget::AddHeader(ObjectRegistry& objects,
                                                     ObjectHandle child) noexcept {
    return AddSection(objects, child, true);
}

Result<ObjectHandle> ExpandableAreaWidget::AddBody(ObjectRegistry& objects,
                                                   ObjectHandle child) noexcept {
    return AddSection(objects, child, false);
}

Result<ObjectHandle> ExpandableAreaWidget::AddChild(ObjectRegistry& objects,
                                                    ObjectHandle child) noexcept {
    if (ChildCount() == 0) {
        return AddHeader(objects, child);
    }

    auto slot = objects.Resolve<ExpandableAreaSlot>(objects.OwnerAccess(), SlotAt(0));
    return slot ? AddSection(objects, child, !slot.Value().Get().Value()->IsHeader())
                : Result<ObjectHandle>::Failure(slot.Error());
}

Result<SharedPtr<Element>> ExpandableAreaWidget::CreatePanel(Allocator& allocator) noexcept {
    // UiFramework ExpandableArea Element를 감싼다(Docs/Design/UiToolkit 31.6절). 머리·본문은 자식
    // 위젯이고 제목 글자는 쓰지 않는다(셰이퍼 없음). 위젯은 접힘이 기본이다.
    auto area = SharedPtr<ExpandableArea>::TryMake(allocator, allocator, SharedPtr<TextShaper>{});
    if (!area) {
        return Result<SharedPtr<Element>>::Failure(area.Error());
    }

    auto ready = area.Value()->Initialize({.initiallyCollapsed = !expanded_});
    if (!ready) {
        return Result<SharedPtr<Element>>::Failure(ready.Error());
    }

    return Result<SharedPtr<Element>>::Success(area.Value());
}

Result<SharedPtr<Element>> ExpandableAreaWidget::BuildElement(ObjectRegistry& objects) noexcept {
    auto root = PanelWidget::BuildElement(objects);
    if (!root) {
        return root;
    }

    auto* panel = root.Value().Get();
    auto& area = StaticElementCast<ExpandableArea>(*panel);
    // 위젯의 SetExpanded는 알리지 않으므로(notify = false) 이 콜백은 사용자 누름뿐이다 — 이중 통지
    // 없음(UE SExpandableArea OnAreaExpansionChanged).
    area.SetOnExpansionChanged(ExpandableArea::ExpansionHandler::CreateLambda(
        [&objects, owner = Handle(), panel](bool expanded) noexcept {
            auto widget =
                objects.ResolveForWrite<ExpandableAreaWidget>(objects.OwnerAccess(), owner);
            if (!widget) {
                return;
            }

            auto* self = widget.Value().Get().Value();
            if (self->CachedElement().Get() != panel) {
                return;
            }

            self->SetExpanded(expanded);
            self->changed_.Broadcast({objects, objects.OwnerAccess(), owner}, expanded);
        }));
    return root;
}

Result<void> ExpandableAreaWidget::AttachChild(ObjectRegistry& objects, ObjectHandle id,
                                               Element& panel,
                                               const SharedPtr<Element>& child) noexcept {
    auto slot = objects.Resolve<ExpandableAreaSlot>(objects.OwnerAccess(), id);
    if (!slot) {
        return Result<void>::Failure(slot.Error());
    }

    auto& area = StaticElementCast<ExpandableArea>(panel);
    SizeBox* target = slot.Value().Get().Value()->IsHeader() ? area.HeaderSlot() : area.BodySlot();
    return target ? target->TryAddChild(child) : Result<void>::Failure(ErrorCode::NotReady);
}

void ExpandableAreaWidget::ApplyProperties(Element& element, PropertyApplyReport&) noexcept {
    StaticElementCast<ExpandableArea>(element).SetExpanded(expanded_, false);
}

bool ExpandableAreaWidget::IsExpanded() const noexcept {
    return expanded_;
}

void ExpandableAreaWidget::SetExpanded(bool expanded) noexcept {
    if (expanded_ == expanded) {
        return;
    }

    expanded_ = expanded;
    if (auto live = CachedElement()) {
        ReapplyProperties(*live);
    }

    // 프로그램 변경은 필드 통지만 한다(UE UExpandableArea::SetIsExpanded — 21.5a절).
    LogNotifyFailure(NotifyChanged<&ExpandableAreaWidget::expanded_>(), "expanded");
}

Event<bool>& ExpandableAreaWidget::OnExpansionChanged() noexcept {
    return changed_;
}

} // namespace rocks::ui
