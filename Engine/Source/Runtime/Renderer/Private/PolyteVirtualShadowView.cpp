#include <Renderer/PolyteVirtualShadowView.h>

#include <Renderer/Renderer.h>
#include <Renderer/RenderView.h>
#include <Renderer/ShadowViewConstants.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowProjection.h>
#include <Shared/PolyteCullLayout.h>
#include <Shared/VirtualShadowLayout.h>

namespace rocks::render {

static_assert(virtual_shadow_layout::VirtualShadowMipCount <= polyte_layout::PolyteViewMapScale);

uint32 PolyteVirtualShadowMips(const VirtualShadowMap& map) noexcept {
    return map.clipmap ? 1u : virtual_shadow_layout::VirtualShadowMipCount - map.firstMip;
}

uint32 PolyteVirtualShadowViewCount(const VirtualShadowMapList& maps, uint32 light) noexcept {
    const uint32 count = maps.MapCount(light);
    // 한 광원의 맵들은 가장 또렷한 mip이 같다.
    return count == 0 ? 0u : count * PolyteVirtualShadowMips(maps.Maps()[maps.FirstMap(light)]);
}

PolyteCullView PolyteVirtualShadowViewOf(const VirtualShadowMap& map, uint32 number, uint32 mip,
                                         Span<const RenderViewResult> cameras) noexcept {
    const VirtualShadowProjection& projection = map.projection;
    // 원점이 카메라이고 축이 맵의 축인 view 공간의 투영이다.
    VirtualShadowProjection local = projection;
    local.origin = Vec3d(0.0, 0.0, 0.0);
    local.axisX = Vec3d(1.0, 0.0, 0.0);
    local.axisY = Vec3d(0.0, 1.0, 0.0);
    local.axisZ = Vec3d(0.0, 0.0, 1.0);
    const int32 size = static_cast<int32>(virtual_shadow_layout::VirtualShadowMapTexels >> mip);
    PolyteCullView view;
    PolyteCullCamera& camera = view.current;
    camera.translatedToClip = ToShaderMatrix(VirtualShadowOriginToClip(projection));
    camera.viewToClip = ToShaderMatrix(VirtualShadowOriginToClip(local));
    SplitDoubleFloat(projection.origin, camera.positionHigh, camera.positionLow);
    camera.viewSize = IntVec2(size, size);
    view.previous = camera;
    view.forward = shader::ShaderFloat3{static_cast<float>(projection.axisZ.x),
                                        static_cast<float>(projection.axisZ.y),
                                        static_cast<float>(projection.axisZ.z)};
    view.nearPlane = projection.orthographic ? 1.0f : static_cast<float>(projection.nearZ);
    view.nearClip = !projection.orthographic;
    view.raster = PolyteRasterMode::Hardware;
    view.shadowMap = number;
    view.shadowMip = mip;
    float cameraCount = 0.0f;
    WriteShadowCullCameras(cameras, projection.origin, view.cullCameras, cameraCount);
    view.cullCameraCount = static_cast<uint32>(cameraCount);
    return view;
}

Result<void> AppendPolyteVirtualShadowViews(const VirtualShadowMapList& maps, uint32 light,
                                            Span<const RenderViewResult> cameras,
                                            Array<PolyteCullView>& out) noexcept {
    const uint32 first = maps.FirstMap(light);
    for (uint32 number = first; number < first + maps.MapCount(light); ++number) {
        const VirtualShadowMap& map = maps.Maps()[number];
        for (uint32 index = 0; index < PolyteVirtualShadowMips(map); ++index) {
            if (auto pushed = out.TryPushBack(
                    PolyteVirtualShadowViewOf(map, number, map.firstMip + index, cameras));
                !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
