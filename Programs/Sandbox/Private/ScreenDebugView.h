#pragma once

#include <RenderData/ViewDesc.h>

namespace sandbox::screen {

// 후처리의 중간 값을 보이는 화면이다. 하나를 고르면 ViewDesc의 그 표시만 켠다.
enum class PostProcessView : rocks::uint8 {
    None,
    LocalExposure,
    Hdr,
    DepthOfField,
    MotionBlur,
    Reprojection,
    SuperResolution,
    ColorGrading
};

// 장면 대신 렌더러의 중간 결과를 보이는 검증용 화면이다(Docs/Design/SkyCarrierDemo.ko.md
// "그래픽스 옵션"의 Debug 탭). 기본값이면 장면을 그대로 그린다.
//
// 사용 예:
//   ScreenDebugView view;
//   view.polyte = render::PolyteVisualization::Clusters;
//   screenHost.SetDebugView(view);
struct ScreenDebugView {
    rocks::render::RenderViewMode mode = rocks::render::RenderViewMode::Lit;
    rocks::render::PolyteVisualization polyte = rocks::render::PolyteVisualization::None;
    rocks::render::RadiaVisualization radia = rocks::render::RadiaVisualization::None;
    rocks::render::DistanceFieldVisualization distanceField =
        rocks::render::DistanceFieldVisualization::None;
    PostProcessView postProcess = PostProcessView::None;
    // 장면을 경로 추적으로 그린다. 쓸 수 없는 장치에서 켜면 장면이 그려지지 않으므로
    // ScreenFeature::PathTracing을 먼저 본다.
    bool pathTracing = false;

    void ApplyTo(rocks::render::ViewDesc& view) const noexcept {
        if (pathTracing) {
            view.renderMode = rocks::render::RenderMode::PathTracing;
        }

        view.viewMode = mode;
        view.polyteVisualization = polyte;
        view.radiaVisualization = radia;
        view.distanceFieldVisualization = distanceField;
        view.visualizeLocalExposure = postProcess == PostProcessView::LocalExposure;
        view.visualizeHdr = postProcess == PostProcessView::Hdr;
        view.visualizeDepthOfField = postProcess == PostProcessView::DepthOfField;
        view.visualizeMotionBlur = postProcess == PostProcessView::MotionBlur;
        view.visualizeReprojection = postProcess == PostProcessView::Reprojection;
        view.visualizeSuperResolution = postProcess == PostProcessView::SuperResolution;
        view.visualizeColorGrading = postProcess == PostProcessView::ColorGrading;
    }
};

} // namespace sandbox::screen
