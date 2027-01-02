#include "GraphThumbnail.h"

#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphPinPresenter.h>
#include <GraphView/GraphViewModel.h>
#include <GraphView/GraphVisualRegistry.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

GraphThumbnail::GraphThumbnail(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator) {
    SetVisibility(ui::Visibility::HitTestInvisible);
}

GraphThumbnail::~GraphThumbnail() noexcept = default;

Result<void> GraphThumbnail::Construct(const Args& args) noexcept {
    if (args.model.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto made = SharedPtr<GraphCanvas>::TryMake(allocator_, allocator_, args.shaper);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    GraphCanvas& canvas = *made.Value();
    canvas.SetReadOnly(true);
    // 작은 그림에는 그래프의 이름만 쓴다(UE SGraphPreviewer).
    canvas.SetShowsZoomText(false);
    canvas.SetShowsReadOnlyText(false);
    canvas.SetNodeStyle(args.nodeStyle);
    canvas.SetVisuals(args.visuals);
    canvas.SetPinPresenter(args.presenter);
    canvas.SetCornerText(args.label);
    if (auto set = canvas.SetModel(args.model); !set) {
        return set;
    }

    if (auto opened = canvas.SetGraph(args.graph); !opened) {
        return opened;
    }

    if (auto added = TryAddChild(made.Value()); !added) {
        return added;
    }

    canvas_ = made.Value();
    return Result<void>::Success();
}

void GraphThumbnail::Clear() noexcept {
    if (canvas_.Get() != nullptr) {
        (void)canvas_->SetModel({});
        canvas_->SetPinPresenter({});
    }
}

Vec2 GraphThumbnail::ComputeDesiredSize(float) const noexcept {
    return GraphThumbnailSize;
}

Result<void> GraphThumbnail::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return canvas_.Get() != nullptr
               ? canvas_->Arrange(geometry.MakeChild(geometry.size, {}, {}, {}))
               : Result<void>::Success();
}

} // namespace rocks::editor
