#pragma once

#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <GraphView/GraphNodeStyle.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class GraphCanvas;
class GraphPinPresenter;
class GraphViewModel;
class GraphVisualRegistry;

// 작은 그림의 크기다(논리 단위 — UE의 그림과 비율이 같다).
inline constexpr Vec2 GraphThumbnailSize{240.0f, 180.0f};

// 그래프 하나를 전체가 보이게 줄여 보이는 작은 그림이다(Docs/Design/NodeGraph 11.4.23절 GD-V174 —
// UE SGraphPreviewer). 안에 읽기 전용 캔버스를 하나 두며 적중하지 않는다. 문서가 바뀌면 따라간다.
//
// 사용 예:
//   auto picture = SharedPtr<GraphThumbnail>::TryMake(allocator, allocator);
//   auto shown = picture.Value()->Construct({.model = model, .graph = graph, .shaper = shaper});
//
// 수명: allocator는 이 요소보다 오래 산다. presenter가 쓰는 재료를 놓기 전에 Clear를 부른다.
class GraphThumbnail final : public ui::Element {
    ROCKS_UI_ELEMENT(GraphThumbnail, Element)

public:
    struct Args {
        SharedPtr<GraphViewModel> model;
        Guid graph;
        SharedPtr<ui::TextShaper> shaper;
        SharedPtr<const GraphVisualRegistry> visuals;
        // 이 그림만 쓰는 처리기다. 캔버스마다 하나여야 하므로 다른 캔버스의 것을 주지 않는다.
        SharedPtr<GraphPinPresenter> presenter;
        GraphNodeStyle nodeStyle;
        Text label;
    };

    explicit GraphThumbnail(Allocator& allocator) noexcept;
    ~GraphThumbnail() noexcept override;

    // 오류: model이 없으면 InvalidArgument, graph가 문서에 없으면 NotFound, 읽기 오류, 할당 실패.
    Result<void> Construct(const Args& args) noexcept;
    // 모델과 처리기를 놓는다. 그림은 빈 바탕이 된다.
    void Clear() noexcept;

    // 안의 캔버스다(Construct 앞이면 null — 시험·진단).
    const GraphCanvas* Canvas() const noexcept {
        return canvas_.Get();
    }

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Allocator& allocator_;
    SharedPtr<GraphCanvas> canvas_;
};

} // namespace rocks::editor
