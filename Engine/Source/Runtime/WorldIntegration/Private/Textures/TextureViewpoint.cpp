#include <WorldIntegration/Textures/TextureViewpoint.h>

#include <Core/Math/MathUtility.h>

namespace rocks {

namespace {

// 화각을 좁힌 것을 세는 한도다(UE UnrealClient.cpp:1773 — 5배까지 키운다).
constexpr double SmallestViewpointFovFactor = 0.2;

// 렌더러가 이 view를 출력 해상도로 쌓는가다. 렌더러의 MakeRenderView와 같은 조건이다: 이어서
// 갱신하지 않는 view는 FXAA로 바꾸고, 조명이 없는 보기 모드에는 후처리가 없다.
bool AccumulatesAtOutputSize(const render::ViewDesc& view) noexcept {
    return view.realtimeUpdate && render::HasSceneLighting(view.viewMode) &&
           render::IsTemporalAntiAliasing(view.post.antiAliasing) &&
           render::UsesTemporalUpsampling(view.post);
}

} // namespace

Optional<streaming::StreamingViewpoint> TextureViewpointOf(const render::ViewDesc& view) noexcept {
    if (view.renderSize.x <= 0 || !view.cameraLocation.IsFinite()) {
        return NullOpt;
    }

    const bool upsampled = view.outputSize.x > 0 && AccumulatesAtOutputSize(view);
    streaming::StreamingViewpoint viewpoint;
    viewpoint.position = view.cameraLocation;
    viewpoint.sampleWidth = static_cast<float>(upsampled ? view.outputSize.x : view.renderSize.x);
    if (view.projection == render::ViewProjection::Orthographic) {
        const float distance = static_cast<float>(view.orthoWidth * 0.5);
        if (!math::IsFinite(distance) || distance <= 0.0f) {
            return NullOpt;
        }

        viewpoint.fixedDistance = distance;
        return viewpoint;
    }

    if (!math::IsFinite(view.lodDistanceFactor)) {
        return NullOpt;
    }

    viewpoint.boost = static_cast<float>(
        1.0 / math::Clamp(view.lodDistanceFactor, SmallestViewpointFovFactor, 1.0));
    return viewpoint;
}

} // namespace rocks
