#include <WorldIntegration/Textures/TextureViewpoint.h>

#include <Core/Math/MathUtility.h>
#include <RenderData/ViewFrustum.h>

namespace rocks {

namespace {

// 렌더러가 이 view를 출력 해상도로 쌓는가다. 렌더러의 MakeRenderView와 같은 조건이다: 이어서
// 갱신하지 않는 view는 FXAA로 바꾸고, 조명이 없는 보기 모드에는 후처리가 없다.
bool AccumulatesAtOutputSize(const render::ViewDesc& view) noexcept {
    return view.realtimeUpdate && render::HasSceneLighting(view.viewMode) &&
           render::IsTemporalAntiAliasing(view.post.antiAliasing) &&
           render::UsesTemporalUpsampling(view.post);
}

} // namespace

Optional<streaming::StreamingViewpoint> TextureViewpointOf(const render::ViewDesc& view) noexcept {
    const auto frustum = render::TryMakeViewFrustum(view);
    if (!frustum) {
        return NullOpt;
    }

    const bool upsampled = view.outputSize.x > 0 && AccumulatesAtOutputSize(view);
    streaming::StreamingViewpoint viewpoint;
    viewpoint.position = view.cameraLocation;
    viewpoint.frustum = frustum.Value();
    // 출력보다 크게 그리면(supersampling) 렌더러는 mip을 렌더 해상도에 맞춰 고른다.
    viewpoint.sampleWidth = static_cast<float>(
        upsampled ? math::Max(view.outputSize.x, view.renderSize.x) : view.renderSize.x);
    if (view.projection == render::ViewProjection::Orthographic) {
        const float distance = static_cast<float>(view.orthoWidth * 0.5);
        if (!math::IsFinite(distance) || distance <= 0.0f) {
            return NullOpt;
        }

        viewpoint.fixedDistance = distance;
        return viewpoint;
    }

    // 계획의 식은 화면 폭이 거리의 두 배를 덮는다고 본다(화각 90도). 화각이 좁으면 그만큼 크게
    // 보인다. 넓은 화각은 줄이지 않는다: 화면 가장자리에서는 늘어나 보인다.
    const double halfWidth = math::Tan(view.horizontalFov * 0.5);
    const float boost = static_cast<float>(1.0 / math::Min(halfWidth, 1.0));
    if (!(halfWidth > 0.0) || !math::IsFinite(boost)) {
        return NullOpt;
    }

    viewpoint.boost = boost;
    return viewpoint;
}

} // namespace rocks
