#include "VirtualShadowVisualizeLocal.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <Renderer/LightGrid.h>
#include <Renderer/VirtualShadowLocalRays.h>
#include <Renderer/VirtualShadowProjection.h>

namespace sandbox {

using namespace rocks;

VirtualShadowVisualizeSource::Choice VirtualShadowVisualizeLocal::Choose(
    const IntVec2& pixel, const VirtualShadowMaskReceiver::Surface& surface) const noexcept {
    using Reach = VirtualShadowMaskReceiver::Reach;
    const render::LightGridLayout& layout = scene_.Layout();
    const uint32 slice = render::LightGridSliceFromDepth(layout, surface.viewDepth);
    Choice choice;
    // 깊이의 단이 float의 오차로 갈리는 화소다.
    if (render::LightGridSliceFromDepth(layout, surface.viewDepth * (1.0 - 1.0e-5)) != slice ||
        render::LightGridSliceFromDepth(layout, surface.viewDepth * (1.0 + 1.0e-5)) != slice) {
        choice.found = true;
        choice.uncertain = true;
        return choice;
    }

    const uint32 cell = layout.CellIndex(static_cast<uint32>(pixel.x) / layout.pixelSize,
                                         static_cast<uint32>(pixel.y) / layout.pixelSize, slice);
    for (uint32 entry = 0; entry < scene_.LightsIn(cell); ++entry) {
        const uint32 light = scene_.LightAt(cell, entry);
        // atlas의 view 수는 양수, 가상 그림자의 맵 번호는 음수로 담는다.
        const bool reads = scene_.CellsOf(light)[render::ForwardLightShadowRow].y < 0.0f;
        const Reach reach = receiver_.Receives(scene_.Light(light), surface);
        if (reads && scene_.HasMaps(light) && reach != Reach::No) {
            choice.found = true;
            choice.uncertain = reach == Reach::Uncertain;
            choice.light = light;
            break;
        }
    }

    return choice;
}

VirtualShadowVisualizeSource::Reading VirtualShadowVisualizeLocal::Read(
    uint32 light, const VirtualShadowMaskReceiver::Surface& surface) const noexcept {
    namespace rays = render::virtual_shadow_rays;
    const VirtualShadowLocalMaskScene::LightPages pages = scene_.PagesOf(light);
    const Span<const render::VirtualShadowProjection> faces = scene_.Faces(light);
    const rays::LocalRays<VirtualShadowLocalMaskScene::LightPages> tracer(
        faces, scene_.FirstMip(light), scene_.Bias(light), pages);
    const render::VirtualShadowScreen& screen = scene_.World().Screen();
    const Vec3d point = scene_.World().View().cameraLocation + surface.position;
    const uint32 face = tracer.FaceOf(point - faces[0].origin);
    const Vec4d clip = render::VirtualShadowClipOf(faces[face], point);
    Reading reading;
    if (clip.w < faces[face].nearZ) {
        return reading;
    }

    const double pixelSize = screen.pixelSize * (screen.orthographic ? 1.0 : surface.viewDepth);
    const Vec2d texel = render::VirtualShadowTexelOf(clip);
    reading.map = pages.firstMap + face;
    reading.mip = tracer.MipAt(faces[face], clip.w, pixelSize);
    const double pageTexels = static_cast<double>(rays::PageTexels << reading.mip);
    reading.page =
        IntVec2(math::FloorToInt32(texel.x / pageTexels), math::FloorToInt32(texel.y / pageTexels));
    if (!VirtualShadowMaskPages::IsInMap(reading.mip, reading.page)) {
        return reading;
    }

    const rays::Page found = pages.FindPage(face, reading.mip, reading.page);
    reading.found = found.found;
    reading.coarser = found.coarser;
    reading.level = reading.mip + found.coarser;
    reading.readPage = IntVec2(reading.page.x >> found.coarser, reading.page.y >> found.coarser);
    const double shrink = 1.0 / static_cast<double>(1u << reading.level);
    reading.texelInPage =
        Vec2d(texel.x * shrink - static_cast<double>(reading.readPage.x * rays::PageTexels),
              texel.y * shrink - static_cast<double>(reading.readPage.y * rays::PageTexels));
    return reading;
}

} // namespace sandbox
