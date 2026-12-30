#include "EntryPatternPanel.h"
#include "../Core/MakeWidgetElement.h"

#include <Core/ScopeExit.h>
#include <Core/Text/StringBuilder.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Layout/WrapStack.h>
#include <UiWidget/Lists/DynamicEntryBoxBaseWidget.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetSlot.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>

namespace rocks::ui {

namespace {

Result<void> ApplySpacing(Element& element, DynamicBoxType type, Vec2 spacing) noexcept {
    switch (type) {
    case DynamicBoxType::Vertical:
    case DynamicBoxType::Horizontal:
        return StaticElementCast<StackPanel>(element).SetSpacing(
            type == DynamicBoxType::Vertical ? spacing.y : spacing.x);
    case DynamicBoxType::Wrap:
    case DynamicBoxType::VerticalWrap:
        return StaticElementCast<WrapStack>(element).SetSpacing(spacing);
    case DynamicBoxType::Overlay:
    case DynamicBoxType::Radial:
        StaticElementCast<EntryPatternPanel>(element).SetSpacing(spacing);
        return Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace

DynamicEntryBoxBaseWidget::DynamicEntryBoxBaseWidget(Allocator& allocator) noexcept
    : PanelWidget(allocator), inactive_(allocator), spacingPattern_(allocator) {
    InitDefaultVisibility(WidgetVisibility::SelfHitTestInvisible);
}

DynamicBoxType DynamicEntryBoxBaseWidget::BoxType() const noexcept {
    return boxType_;
}

Result<void> DynamicEntryBoxBaseWidget::SetBoxType(DynamicBoxType type) noexcept {
    if (type > DynamicBoxType::Radial ||
        (type != DynamicBoxType::Overlay && (entrySpacing_.x < 0 || entrySpacing_.y < 0))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (type != BoxType() && CachedElement()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    boxType_ = type;
    return Result<void>::Success();
}

Vec2 DynamicEntryBoxBaseWidget::EntrySpacing() const noexcept {
    return entrySpacing_;
}

Result<void> DynamicEntryBoxBaseWidget::SetEntrySpacing(Vec2 spacing) noexcept {
    if (!spacing.IsFinite() ||
        (BoxType() != DynamicBoxType::Overlay && (spacing.x < 0 || spacing.y < 0))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto panel = CachedElement()) {
        auto applied = ApplySpacing(*panel, BoxType(), spacing);
        if (!applied) {
            return applied;
        }
    }

    entrySpacing_ = spacing;
    return Result<void>::Success();
}

Result<SharedPtr<Element>> DynamicEntryBoxBaseWidget::CreatePanel(Allocator& allocator) noexcept {
    const auto type = BoxType();
    auto makePanel = [&]() noexcept -> Result<SharedPtr<Element>> {
        switch (type) {
        case DynamicBoxType::Vertical:
        case DynamicBoxType::Horizontal:
            return MakeWidgetElement<StackPanel>(allocator, type == DynamicBoxType::Vertical
                                                                ? StackDirection::Vertical
                                                                : StackDirection::Horizontal);
        case DynamicBoxType::Wrap:
        case DynamicBoxType::VerticalWrap: {
            auto wrap = MakeWidgetElement<WrapStack>(allocator, type == DynamicBoxType::Wrap
                                                                    ? StackDirection::Horizontal
                                                                    : StackDirection::Vertical);
            if (wrap) {
                StaticElementCast<WrapStack>(*wrap.Value()).SetUseAllottedSize(true);
            }

            return wrap;
        }
        case DynamicBoxType::Radial:
        case DynamicBoxType::Overlay:
            return MakeWidgetElement<EntryPatternPanel>(allocator, type == DynamicBoxType::Radial);
        }

        return Result<SharedPtr<Element>>::Failure(ErrorCode::InvalidArgument);
    };
    auto panel = makePanel();
    if (panel && (type == DynamicBoxType::Radial || type == DynamicBoxType::Overlay)) {
        auto& patterned = StaticElementCast<EntryPatternPanel>(*panel.Value());
        if (!radialSettings_.IsValid()) {
            return Result<SharedPtr<Element>>::Failure(ErrorCode::InvalidArgument);
        }

        patterned.SetRadialSettings(radialSettings_);
        auto copied = patterned.SetPattern(spacingPattern_.View());
        if (!copied) {
            return Result<SharedPtr<Element>>::Failure(copied.Error());
        }
    }

    if (panel) {
        auto applied = ApplySpacing(*panel.Value(), type, entrySpacing_);
        if (!applied) {
            return Result<SharedPtr<Element>>::Failure(applied.Error());
        }
    }

    return panel;
}

Result<void> DynamicEntryBoxBaseWidget::SetSpacingPattern(Span<const Vec2> steps) noexcept {
    for (const auto& step : steps) {
        if (!step.IsFinite()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    Array<Vec2> staged(spacingPattern_.GetAllocator());
    auto copied = staged.TryAppend(steps);
    if (!copied) {
        return copied;
    }

    if (auto live = CachedElement(); live && BoxType() == DynamicBoxType::Overlay) {
        auto applied = StaticElementCast<EntryPatternPanel>(*live).SetPattern(staged.View());
        if (!applied) {
            return applied;
        }
    }

    spacingPattern_ = Move(staged);
    return Result<void>::Success();
}

Span<const Vec2> DynamicEntryBoxBaseWidget::GetSpacingPattern() const noexcept {
    return spacingPattern_.View();
}

Result<void>
DynamicEntryBoxBaseWidget::SetRadialSettings(const RadialBoxSettings& settings) noexcept {
    if (!settings.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto live = CachedElement(); live && BoxType() == DynamicBoxType::Radial) {
        StaticElementCast<EntryPatternPanel>(*live).SetRadialSettings(settings);
    }

    radialSettings_ = settings;
    return Result<void>::Success();
}

const RadialBoxSettings& DynamicEntryBoxBaseWidget::GetRadialSettings() const noexcept {
    return radialSettings_;
}

Result<ObjectHandle> DynamicEntryBoxBaseWidget::EntryAt(ObjectRegistry& objects,
                                                        usize index) const noexcept {
    if (index >= ChildCount()) {
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    auto slot = objects.Resolve<WidgetSlot>(objects.OwnerAccess(), SlotAt(index));
    return slot ? Result<ObjectHandle>::Success(slot.Value().Get().Value()->Content())
                : Result<ObjectHandle>::Failure(slot.Error());
}

Result<ObjectHandle>
DynamicEntryBoxBaseWidget::CreateEntryInternal(ObjectRegistry& objects,
                                               ClassRef<UserWidget> type) noexcept {
    if (changing_) {
        return Result<ObjectHandle>::Failure(ErrorCode::Busy);
    }

    changing_ = true;
    ROCKS_ON_SCOPE_EXIT {
        changing_ = false;
    };
    const auto access = objects.OwnerAccess();
    auto cls = type.Resolve(objects.Types());
    if (!cls) {
        return Result<ObjectHandle>::Failure(cls.Error());
    }

    for (auto entry : inactive_.View()) {
        auto actual = objects.AcquireType(access, entry);
        if (!actual) {
            return Result<ObjectHandle>::Failure(actual.Error());
        }

        if (actual.Value().Schema().id == type.Id()) {
            auto attached = AddChild(objects, entry);
            if (!attached) {
                return Result<ObjectHandle>::Failure(attached.Error());
            }

            (void)objects.RemoveReference(access, Handle(), inactive_, entry);
            return Result<ObjectHandle>::Success(entry);
        }
    }

    auto outer = objects.GetOuter(access, Handle());
    if (!outer) {
        return Result<ObjectHandle>::Failure(outer.Error());
    }

    auto tree = objects.ResolveForWrite<WidgetTree>(access, outer.Value());
    if (!tree) {
        return Result<ObjectHandle>::Failure(tree.Error());
    }

    StringBuilder<> name(objects.ObjectAllocator());
    for (;;) {
        name.Clear();
        auto formatted = name.TryAppendFormat("Entry{}", nextEntry_++);
        if (!formatted) {
            return Result<ObjectHandle>::Failure(formatted.Error());
        }

        auto taken = objects.IsNameTaken(access, outer.Value(), name.View());
        if (!taken) {
            return Result<ObjectHandle>::Failure(taken.Error());
        }

        if (!taken.Value()) {
            break;
        }
    }

    auto made = tree.Value().Get().Value()->ConstructWidget(objects, type.Id(), name.View());
    if (!made) {
        return Result<ObjectHandle>::Failure(made.Error());
    }

    const auto entry = made.Value().Handle();
    auto slot = AddChild(objects, entry);
    return slot ? Result<ObjectHandle>::Success(entry)
                : Result<ObjectHandle>::Failure(slot.Error());
}

Result<void> DynamicEntryBoxBaseWidget::RemoveChild(ObjectRegistry& objects,
                                                    ObjectHandle child) noexcept {
    if (changing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    changing_ = true;
    ROCKS_ON_SCOPE_EXIT {
        changing_ = false;
    };
    const auto access = objects.OwnerAccess();
    auto user = objects.Resolve<UserWidget>(access, child);
    if (!user) {
        return user.Error() == ErrorCode::TypeMismatch ? PanelWidget::RemoveChild(objects, child)
                                                       : Result<void>::Failure(user.Error());
    }

    auto retained = objects.AddReference(access, Handle(), inactive_, child);
    if (!retained) {
        return retained;
    }

    auto removed = PanelWidget::RemoveChild(objects, child);
    if (!removed) {
        (void)objects.RemoveReference(access, Handle(), inactive_, child);
    }

    return removed;
}

Result<void> DynamicEntryBoxBaseWidget::ResetEntries(ObjectRegistry& objects) noexcept {
    while (ChildCount() > 0) {
        auto entry = EntryAt(objects, ChildCount() - 1);
        if (!entry) {
            return Result<void>::Failure(entry.Error());
        }

        auto removed = RemoveChild(objects, entry.Value());
        if (!removed) {
            return removed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
