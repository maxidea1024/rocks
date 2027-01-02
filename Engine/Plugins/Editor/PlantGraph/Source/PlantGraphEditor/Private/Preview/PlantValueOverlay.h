#pragma once

#include "PlantValueLabel.h"
#include "PlantValueRange.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::plant {

// 미리보기 그림 위의 글자와 색 막대다(Docs/Design/Foliage 21.8절). 그림과 같은 자리에 놓고 마우스는
// 지나간다. 값은 그릴 때마다 준다. 같으면 글을 다시 짓지 않는다. 글을 만들지 못하면 Warning을
// 남기고 모두 감춘다. UI 스레드 전용이다.
//
// 사용 예:
//   auto overlay = SharedPtr<PlantValueOverlay>::TryMake(allocator, allocator, shaper);
//   (void)viewport->SetOverlay(overlay.Value());
//   overlay.Value()->SetLabels(labels, 2, view.DpiScale());
//   overlay.Value()->SetBar(PlantValueRange{0.1f, 20.0f}, 2);
class PlantValueOverlay final : public ui::Element {
    ROCKS_UI_ELEMENT(PlantValueOverlay, ui::Element)

public:
    PlantValueOverlay(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~PlantValueOverlay() noexcept override;

    // digits는 소수점 아래 자릿수, dpiScale은 논리 픽셀당 물리 픽셀이다.
    void SetLabels(Span<const PlantValueLabel> labels, uint32 digits, float dpiScale) noexcept;
    // 색 막대의 양 끝이다. 비우면 막대가 없다.
    void SetBar(const Optional<PlantValueRange>& range, uint32 digits) noexcept;

    Span<const PlantValueLabel> Labels() const noexcept {
        return labels_.View();
    }

    const Optional<PlantValueRange>& Bar() const noexcept {
        return bar_;
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

private:
    Result<void> BindLabels(uint32 digits) noexcept;
    Result<void> BindBar(uint32 digits) noexcept;
    // element가 없으면 만든다.
    Result<void> Bind(SharedPtr<ui::TextLabel>& element, const Text& text) noexcept;
    ui::Geometry BarGeometry(const ui::Geometry& area) const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    Array<PlantValueLabel> labels_;
    // 줄어도 남겨 감춘다.
    Array<SharedPtr<ui::TextLabel>> elements_;
    // elements_마다 묶인 값이다.
    Array<float> bound_;
    uint32 boundDigits_ = 0;
    float dpiScale_ = 1.0f;
    Optional<PlantValueRange> bar_{};
    uint32 barDigits_ = 0;
    SharedPtr<ui::TextLabel> least_;
    SharedPtr<ui::TextLabel> most_;
};

} // namespace rocks::plant
