#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <UiCore/Styles/ButtonStyle.h>
#include <UiCore/Styles/GlassStyle.h>
#include <UiFramework/Layout/AnchorCanvas.h>

// 공중 항모 데모의 화면(링 코스 글자, 옵션창, 시작 화면)이 함께 쓰는 조각이다.
namespace sandbox::sky_carrier {

// 요소 하나를 만든다. 오류: 할당 실패.
template <class T>
rocks::Result<void> MakeElement(rocks::Allocator& allocator, rocks::SharedPtr<T>& made) noexcept {
    auto element = rocks::SharedPtr<T>::TryMake(allocator, allocator);
    if (!element) {
        return rocks::Result<void>::Failure(element.Error());
    }

    made = rocks::Move(element.Value());
    return rocks::Result<void>::Success();
}

// 부모를 다 채우는 자리다.
inline rocks::ui::CanvasSlot WholeSlot() noexcept {
    rocks::ui::CanvasSlot slot;
    slot.anchorMax = rocks::Vec2(1.0f, 1.0f);
    slot.offset = rocks::Vec4(0.0f, 0.0f, 0.0f, 0.0f);
    slot.alignment = rocks::Vec2(0.0f, 0.0f);
    return slot;
}

inline rocks::Vec4 RoundCorners(float radius) noexcept {
    return rocks::Vec4(radius, radius, radius, radius);
}

// 옵션창과 시작 단추의 유리다. shade는 어둡게 물들이는 몫(0–1)이다.
inline rocks::ui::GlassStyle MenuGlass(float shade) noexcept {
    rocks::ui::GlassStyle style;
    style.blurStrength = 14.0f;
    style.bezelWidth = 14.0f;
    style.thickness = 22.0f;
    style.dispersion = 0.03f;
    style.saturation = 1.2f;
    style.brightness = 0.72f;
    style.tint = rocks::LinearColor{0.012f, 0.030f, 0.055f, shade};
    style.rimIntensity = 0.6f;
    style.rimBackIntensity = 0.3f;
    return style;
}

// 평소에는 바탕이 없고 커서가 올라오거나 누르면 밝아지는 단추다.
inline rocks::ui::ButtonStyle ClearButton(float radius) noexcept {
    constexpr rocks::LinearColor HoverFill{1.0f, 1.0f, 1.0f, 0.10f};
    constexpr rocks::LinearColor PressFill{1.0f, 1.0f, 1.0f, 0.20f};
    rocks::ui::ButtonStyle style;
    style.normal = rocks::ui::StyleBrush::None();
    style.hovered =
        rocks::ui::StyleBrush::RoundedBox(HoverFill, radius, rocks::LinearColor{}, 0.0f);
    style.pressed =
        rocks::ui::StyleBrush::RoundedBox(PressFill, radius, rocks::LinearColor{}, 0.0f);
    style.disabled = rocks::ui::StyleBrush::None();
    return style;
}

} // namespace sandbox::sky_carrier
