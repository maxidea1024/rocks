#include "ToolBarContent.h"

#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

bool ResolveToolBarLabelVisibility(Optional<bool> override, const ToolBarStyle& style,
                                   const Text& label) noexcept {
    if (label.IsEmpty()) {
        return false;
    }

    return override ? *override : style.showLabels;
}

Result<SharedPtr<Element>> MakeToolBarContent(Allocator& allocator,
                                              const SharedPtr<TextShaper>& shaper,
                                              const ToolBarStyle& style,
                                              const ToolBarContentArgs& args) noexcept {
    const bool showLabel = args.showLabel && !args.label.IsEmpty();
    auto label = MakePlainLabel(allocator, shaper, BlankIfEmpty(args.label), style.label.font.size);
    if (!label) {
        return Result<SharedPtr<Element>>::Failure(label.Error());
    }

    label.Value()->SetVisibility(showLabel ? Visibility::HitTestInvisible : Visibility::Collapsed);
    label.Value()->SetColor(style.label.color);
    if (args.madeLabel != nullptr) {
        *args.madeLabel = label.Value();
    }

    // 글자 여백(labelPadding 네 변)은 글자를 감싼 Frame으로 준다(UE STextBlock 슬롯 Padding —
    // Normal도).
    auto labelHolder = SharedPtr<Frame>::TryMake(allocator, allocator);
    if (!labelHolder) {
        return Result<SharedPtr<Element>>::Failure(labelHolder.Error());
    }

    // 여백용 Frame은 바탕을 그리지 않는다(Frame 기본 brush는 흰 상자다).
    auto held = labelHolder.Value()->SetStyleBrush(StyleBrush::None());
    if (held) {
        held = labelHolder.Value()->SetPadding(args.bareLabel ? Vec4{} : style.labelPadding);
    }

    if (held) {
        held = labelHolder.Value()->TryAddChild(label.Value());
    }

    if (!held) {
        return Result<SharedPtr<Element>>::Failure(held.Error());
    }

    labelHolder.Value()->SetVisibility(showLabel ? Visibility::HitTestInvisible
                                                 : Visibility::Collapsed);

    // 아이콘 칸: 아이콘 Frame을 여백 Frame으로 감싼다(여백 네 변 — UE IconPadding).
    SharedPtr<Element> iconHolder;
    if (!(args.icon == VectorImageKey{})) {
        auto icon = SharedPtr<Frame>::TryMake(allocator, allocator);
        auto holder = SharedPtr<Frame>::TryMake(allocator, allocator);
        if (!icon || !holder) {
            return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
        }

        const float side = args.iconSize ? *args.iconSize : style.iconSize;
        const Vec2 size{side, side};
        auto set = icon.Value()->SetStyleBrush(StyleBrush::SvgForeground(args.icon, size));
        if (!set) {
            return Result<SharedPtr<Element>>::Failure(set.Error());
        }

        icon.Value()->SetDesiredSize(size);
        icon.Value()->SetVisibility(Visibility::HitTestInvisible);
        if (args.madeIcon != nullptr) {
            *args.madeIcon = icon.Value();
        }

        Vec4 padding = showLabel && style.iconPaddingWithVisibleLabel
                           ? *style.iconPaddingWithVisibleLabel
                           : style.iconPadding;
        if (args.label.IsEmpty()) {
            // 글자가 비면 아래 여백을 위와 같게 한다(UE 330–348행 — 아이콘을 세로 가운데에).
            padding.w = padding.y;
        }

        // 여백용 Frame은 바탕을 그리지 않는다(Frame 기본 brush는 흰 상자다).
        auto padded = holder.Value()->SetStyleBrush(StyleBrush::None());
        if (padded) {
            padded = holder.Value()->SetPadding(padding);
        }

        if (padded) {
            padded = holder.Value()->TryAddChild(icon.Value());
        }

        // 겹침 아이콘은 아이콘 Frame 안에 같은 크기로 하나 더 둔다(아이콘 Frame이 바탕 brush를
        // 그린 뒤 자식을 그린다 — UE SLayeredImage).
        const bool hasOverlay = !(args.overlayIcon == VectorImageKey{});
        if (padded && (hasOverlay || args.madeOverlay != nullptr)) {
            auto overlay = SharedPtr<Frame>::TryMake(allocator, allocator);
            if (!overlay) {
                return Result<SharedPtr<Element>>::Failure(overlay.Error());
            }

            StyleBrush overlayBrush = StyleBrush::None();
            if (hasOverlay) {
                overlayBrush = StyleBrush::SvgForeground(args.overlayIcon, size);
                overlayBrush.fill = args.overlayColor;
            }

            padded = overlay.Value()->SetStyleBrush(overlayBrush);
            if (padded) {
                overlay.Value()->SetDesiredSize(size);
                overlay.Value()->SetVisibility(Visibility::HitTestInvisible);
                padded = icon.Value()->TryAddChild(overlay.Value());
            }

            if (args.madeOverlay != nullptr) {
                *args.madeOverlay = overlay.Value();
            }
        }

        if (!padded) {
            return Result<SharedPtr<Element>>::Failure(padded.Error());
        }

        holder.Value()->SetVisibility(Visibility::HitTestInvisible);
        iconHolder = holder.Value();
    }

    if (args.kind == ToolBarKind::Normal) {
        auto column = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
        if (!column) {
            return Result<SharedPtr<Element>>::Failure(column.Error());
        }

        StackPanel::SlotArgs slots[2] = {
            {.align = StackAlignment::Center, .content = iconHolder},
            {.align = StackAlignment::Center, .content = labelHolder.Value()}};
        const usize first = iconHolder ? 0u : 1u;
        auto built = column.Value()->Construct(
            {.slots = Span<const StackPanel::SlotArgs>(slots + first, 2 - first)});
        if (!built) {
            return Result<SharedPtr<Element>>::Failure(built.Error());
        }

        return Result<SharedPtr<Element>>::Success(column.Value());
    }

    // Slim: 아이콘 · 글자(여백 labelPadding — Slim (4, 0, 0, 0)).
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    if (!row) {
        return Result<SharedPtr<Element>>::Failure(row.Error());
    }

    StackPanel::SlotArgs slots[2] = {
        {.align = StackAlignment::Center, .content = iconHolder},
        {.align = StackAlignment::Center, .content = labelHolder.Value()}};
    const usize first = iconHolder ? 0u : 1u;
    auto built = row.Value()->Construct(
        {.slots = Span<const StackPanel::SlotArgs>(slots + first, 2 - first)});
    if (!built) {
        return Result<SharedPtr<Element>>::Failure(built.Error());
    }

    return Result<SharedPtr<Element>>::Success(row.Value());
}

} // namespace rocks::ui
