#pragma once

#include "PlantPickedPoint.h"
#include "PlantPreviewDirections.h"
#include "PlantPreviewDraft.h"
#include "PlantValueDisplay.h"
#include "PlantValueLabel.h"
#include "PlantValueOverlay.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::editor {

class EditorViewportProjection;
class SceneViewElements;

} // namespace rocks::editor

namespace rocks::plant {

// 한 프레임에 그릴 것이다.
struct PlantValueFrame {
    Span<const PlantPreviewLine> lines;
    // lines와 길이가 같다.
    Span<const PlantPreviewValues> values;
    // lines와 길이가 같거나 비었다.
    Span<const PlantPreviewDirections> directions;
    // 이 뼈대에 없는 값이면 None을 준다.
    PlantPreviewValue value = PlantPreviewValue::None;
    PlantValueRange range;
    // 식물의 높이(cm)다. 구와 화살표의 크기를 정한다.
    float height = 0.0f;
    // 없으면 글자, 구, 화살표를 그리지 않는다.
    const editor::EditorViewportProjection* projection = nullptr;
    float dpiScale = 1.0f;
};

// 점의 값을 글자, 구, 화살표, 색 막대로 그린다(Docs/Design/Foliage 21.8절). UI 스레드 전용이다.
//
// 사용 예:
//   PlantValueLayer layer(allocator);
//   if (auto built = layer.Build(shaper); !built) { return built; }
//   (void)viewport->SetOverlay(layer.Overlay());
//   ... 프레임마다 layer.Draw(frame, out) ...
class PlantValueLayer final {
public:
    explicit PlantValueLayer(Allocator& allocator) noexcept;

    // 오류: 할당 실패.
    Result<void> Build(const SharedPtr<ui::TextShaper>& shaper) noexcept;

    const SharedPtr<PlantValueOverlay>& Overlay() const noexcept {
        return overlay_;
    }

    PlantValueDisplay display{};

    // 오류: 할당 실패.
    Result<void> Draw(const PlantValueFrame& frame, editor::SceneViewElements& out) noexcept;
    // 글자와 색 막대를 지운다.
    void Clear() noexcept;

    // 마지막에 그린 점과 화면에 들어온 점의 수다. 그릴 것이 없었으면 둘 다 0이다.
    usize DrawnCount() const noexcept {
        return points_.Size();
    }
    usize InViewCount() const noexcept {
        return inView_;
    }

private:
    Result<void> ShowText(const PlantValueFrame& frame) noexcept;

    Allocator& allocator_;
    SharedPtr<PlantValueOverlay> overlay_;
    Array<PlantPickedPoint> points_;
    Array<PlantValueLabel> labels_;
    usize inView_ = 0;
};

} // namespace rocks::plant
