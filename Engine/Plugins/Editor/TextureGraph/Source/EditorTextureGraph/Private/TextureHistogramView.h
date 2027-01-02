#pragma once

#include "TextureHistogram.h"

#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <UiCore/Element.h>

namespace rocks::editor {

// 빨강, 초록, 파랑의 분포를 겹쳐 그리는 요소다(Docs/Design/TextureGraph.ko.md 7.3절). 높이는 가장
// 많은 칸을 기준으로 한 제곱근이다. 한 값에 몰린 그림에서도 적은 값이 보인다. UI 스레드 전용이다.
//
// 사용 예:
//   auto view = SharedPtr<TextureHistogramView>::TryMake(allocator, allocator);
//   view.Value()->Show(MeasureTextureHistogram(image));
class TextureHistogramView final : public ui::Element {
    ROCKS_UI_ELEMENT(TextureHistogramView, ui::Element)

public:
    explicit TextureHistogramView(Allocator& allocator) noexcept;

    void Show(const TextureHistogram& histogram) noexcept;

    const TextureHistogram& Shown() const noexcept {
        return histogram_;
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

private:
    TextureHistogram histogram_;
};

} // namespace rocks::editor
