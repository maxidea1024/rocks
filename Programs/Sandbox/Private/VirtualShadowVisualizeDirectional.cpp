#include "VirtualShadowVisualizeDirectional.h"

#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/VirtualShadowClipmap.h>
#include <Renderer/VirtualShadowRays.h>

namespace sandbox {

using namespace rocks;

VirtualShadowVisualizeSource::Choice VirtualShadowVisualizeDirectional::Choose(
    const IntVec2&, const VirtualShadowMaskReceiver::Surface& surface) const noexcept {
    using Reach = VirtualShadowMaskReceiver::Reach;
    Choice choice;
    for (uint32 light = 0; light < VirtualShadowMaskScene::LightCount; ++light) {
        const Reach reach = receiver_.Receives(scene_.Light(light), surface);
        if (scene_.HasMaps(light) && reach != Reach::No) {
            choice.found = true;
            choice.uncertain = reach == Reach::Uncertain;
            choice.light = light;
            break;
        }
    }

    return choice;
}

VirtualShadowVisualizeSource::Reading VirtualShadowVisualizeDirectional::Read(
    uint32 light, const VirtualShadowMaskReceiver::Surface& surface) const noexcept {
    namespace rays = render::virtual_shadow_rays;
    const VirtualShadowMaskScene::LightPages pages = scene_.PagesOf(light);
    const Span<const render::VirtualShadowClipmapLevel> levels = scene_.Levels(light);
    const rays::DirectionalRays<VirtualShadowMaskScene::LightPages> tracer(
        levels, scene_.Bias(light), scene_.World().Screen().orthographic, pages);
    const Vec3d point = scene_.World().View().cameraLocation + surface.position;
    const uint32 step = tracer.StepAt(surface.position.Length());
    const Vec3d fine = tracer.Project(step, point);
    Reading reading;
    reading.page = IntVec2(math::FloorToInt32(fine.x / rays::PageTexels),
                           math::FloorToInt32(fine.y / rays::PageTexels));
    if (!VirtualShadowMaskPages::IsInMap(0, reading.page)) {
        return reading;
    }

    const rays::Page found = pages.FindPage(step, reading.page);
    reading.found = found.found;
    reading.coarser = found.coarser;
    reading.map = pages.firstMap + step;
    if (!found.found) {
        return reading;
    }

    reading.level = static_cast<uint32>(levels[step + found.coarser].level);
    Vec3d place = fine;
    reading.readPage = reading.page;
    if (found.coarser > 0) {
        // 성긴 맵에서, 물은 페이지의 가운데가 있는 페이지다.
        place = tracer.Project(step + found.coarser, point);
        const double shrink = 1.0 / static_cast<double>(1u << found.coarser);
        const auto pageOf = [shrink](double coarse, double texel, int32 page) noexcept {
            const double center = (page + 0.5) * rays::PageTexels;
            return math::FloorToInt32((coarse + (center - texel) * shrink) / rays::PageTexels);
        };
        reading.readPage = IntVec2(pageOf(place.x, fine.x, reading.page.x),
                                   pageOf(place.y, fine.y, reading.page.y));
    }

    reading.texelInPage =
        Vec2d(place.x - static_cast<double>(reading.readPage.x * rays::PageTexels),
              place.y - static_cast<double>(reading.readPage.y * rays::PageTexels));
    return reading;
}

} // namespace sandbox
