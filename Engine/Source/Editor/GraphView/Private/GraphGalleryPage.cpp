#include "GraphGalleryPage.h"

#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeElement.h>

namespace rocks::editor {

namespace {

// self-test 캡처 파일이다(Saved/RocksStrata).
constexpr StringView GalleryCaptureFileName = "GalleryNodeGraph.ppm";

} // namespace

GraphGalleryPage::GraphGalleryPage(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                   ModuleLease lease) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)),
      sample_(allocator, Move(lease)) {
}

GraphGalleryPage::~GraphGalleryPage() noexcept {
    // 캔버스는 자식이라 표본보다 늦게 부서진다 — 표본의 문서·등록표를 참조하는 모델을 먼저 놓는다.
    if (canvas_.Get() != nullptr) {
        (void)canvas_->SetModel(SharedPtr<GraphViewModel>());
    }
}

Result<void> GraphGalleryPage::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (shaper_.Get() == nullptr) {
        Log::Error(LogGraphView, "The node graph gallery page needs the shell text shaper");
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto ready = sample_.Initialize(); !ready) {
        Log::Error(LogGraphView, "The node graph gallery sample could not be built ({Error})",
                   ErrorCodeName(ready.Error()));
        return ready;
    }

    auto canvas = SharedPtr<GraphCanvas>::TryMake(allocator_, allocator_, shaper_);
    if (!canvas) {
        return Result<void>::Failure(canvas.Error());
    }

    canvas_ = canvas.Value();
    canvas_->SetVisuals(sample_.Visuals());
    // SetModel이 진단 표지를 비우므로 모델을 먼저 붙인다.
    if (auto modeled = canvas_->SetModel(sample_.Model()); !modeled) {
        return modeled;
    }

    if (auto diagnosed = canvas_->SetDiagnostics(sample_.Diagnostics()); !diagnosed) {
        return diagnosed;
    }

    // 선택 그림(위에 그림·주황 테두리)의 표본으로 노드 하나를 골라 둔다(NG5c).
    const Guid selected[] = {sample_.SelectedNode()};
    canvas_->SetSelection(selected);

    if (auto added = TryAddChild(canvas_); !added) {
        return added;
    }

    initialized_ = true;
    return Result<void>::Success();
}

bool GraphGalleryPage::SelfCheck(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogGraphView, "Shell self-test check failed: {Check}", what);
            passed = false;
        }

        return condition;
    };
    if (!expect(initialized_ && canvas_.Get() != nullptr,
                "the node graph gallery page has a canvas")) {
        return false;
    }

    // 노드·연결선 표는 배치에서 맞춘다. 갤러리는 쪽을 보인 직후(창 배치 전) 부르므로 캡처가 있으면
    // 캡처(창 그리기)가 실제 크기로 배치한다 — 첫 배치가 처음 전체 보기를 정하므로 다른 크기로 먼저
    // 놓지 않는다. 캡처가 없고 아직 배치 전이면(창 없는 시험) 기본 크기로 한 번 놓는다.
    const ui::Geometry& geometry = GetGeometry();
    const bool sized = geometry.size.x > 0.0f && geometry.size.y > 0.0f;
    if (context.capture.IsBound()) {
        expect(context.capture.Execute(GalleryCaptureFileName),
               "the node graph gallery page is captured");
    } else {
        const auto arranged =
            sized ? Arrange(geometry)
                  : Arrange(ui::Geometry::Root(canvas_->ComputeDesiredSize(1.0f), {}));
        expect(static_cast<bool>(arranged), "the node graph gallery page is arranged");
    }

    expect(canvas_->NodeElementCount() == sample_.NodeCount(),
           "the node graph gallery shows every sample node");
    expect(canvas_->WireCount() == sample_.EdgeCount(),
           "the node graph gallery shows every sample wire");
    const GraphNodeElement* selected = canvas_->FindNodeElement(sample_.SelectedNode());
    expect(canvas_->Selection().Count() == 1 && selected != nullptr && selected->Selected(),
           "the node graph gallery shows its selected sample node");
    return passed;
}

Vec2 GraphGalleryPage::ComputeDesiredSize(float) const noexcept {
    return canvas_.Get() != nullptr ? canvas_->GetDesiredSize() : Vec2{};
}

Result<void> GraphGalleryPage::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (canvas_.Get() == nullptr) {
        return Result<void>::Success();
    }

    return canvas_->Arrange(geometry.MakeChild(geometry.size, {}, {}, {}));
}

} // namespace rocks::editor
