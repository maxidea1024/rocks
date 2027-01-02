#include "VirtualShadowMaskScene.h"
#include "VirtualShadowTestSettings.h"

#include <Core/Math/MathUtility.h>
#include <Renderer/VirtualShadowDetail.h>
#include <Shared/VirtualShadowPageLayout.h>

namespace sandbox {

using namespace rocks;
using namespace rocks::render::virtual_shadow_layout;

namespace virtual_shadow_mask_scene {

constexpr uint32 Seed = 40961;
// 화소마다 이만큼 성긴 단계의 페이지도 둔다. 광선이 화소가 읽지 않는 페이지로 나가도 읽을 것이
// 있다.
constexpr uint32 CoarseSteps = 3;

// 넷에 하나를 뺀다.
bool IsDropped(uint32 map, const IntVec2& page) noexcept {
    const uint32 mixed = (static_cast<uint32>(page.x) * 73856093u) ^
                         (static_cast<uint32>(page.y) * 19349663u) ^ (map * 83492791u);
    return (mixed >> 7) % 4 == 0;
}

IntVec2 PageOf(const Vec2d& texel) noexcept {
    return IntVec2(math::FloorToInt32(texel.x / VirtualShadowPageTexels),
                   math::FloorToInt32(texel.y / VirtualShadowPageTexels));
}

} // namespace virtual_shadow_mask_scene

VirtualShadowMaskScene::VirtualShadowMaskScene(Allocator& allocator) noexcept
    : world_(allocator, virtual_shadow_mask_scene::Seed), pages_(allocator), maps_(allocator),
      levels_(allocator) {
}

bool VirtualShadowMaskScene::Build(uint32 round) noexcept {
    missingLight_ = round % 4 == 3 ? round / 4 % LightCount : LightCount;
    if (!world_.Build(round)) {
        return false;
    }

    BuildLights();
    if (!BuildMaps()) {
        return false;
    }

    BuildLightData();
    return BuildPages();
}

void VirtualShadowMaskScene::BuildLights() noexcept {
    for (uint32 index = 0; index < LightCount; ++index) {
        render::RenderLightDesc& light = lights_[index];
        light = render::RenderLightDesc{};
        light.kind = render::RenderLightKind::Directional;
        light.direction = DirectionFromAngles(world_.Next(0.4f, 1.4f), world_.Next(-3.1f, 3.1f));
        const Vec3d side = Cross(light.direction, Vec3d(0.3, 0.9, 0.1));
        light.tangent = side * (1.0 / side.Length());
        // 방향광의 sourceRadius는 각반지름의 sin이다. 넓은 해는 받는 곳 mask를 쓰지 않는다.
        light.sourceRadius = index == 0 ? world_.Next(0.002f, 0.02f) : world_.Next(0.05f, 0.2f);
        light.castShadows = true;
        light.transmission = world_.NextBelow(2) == 0;
    }
}

bool VirtualShadowMaskScene::BuildMaps() noexcept {
    maps_.Begin(PlainVirtualShadowSettings());
    for (uint32 index = 0; index < LightCount; ++index) {
        auto added = maps_.AddClipmap(index, 0, 1, lights_[index], world_.View().cameraLocation);
        if (!added) {
            return false;
        }

        // 화면이 작다. 또렷한 단계를 골라 화면이 페이지 여러 개에 걸치게 한다.
        const double setting = world_.Next(-4.5f, -3.0f);
        const double screen = render::VirtualShadowScreenBias(world_.View());
        maps_.SetDetailBias(added.Value(),
                            world_.View().projection == render::ViewProjection::Orthographic
                                ? setting + screen
                                : render::VirtualShadowClipmapBias(setting, screen, 0.0));
        lightNumbers_[index] = added.Value();
    }

    if (!maps_.Finish()) {
        return false;
    }

    levels_.Clear();
    for (const render::VirtualShadowMap& map : maps_.Maps()) {
        render::VirtualShadowClipmapLevel level;
        level.level = map.level;
        level.projection = map.projection;
        if (!levels_.TryPushBack(level)) {
            return false;
        }
    }

    return true;
}

void VirtualShadowMaskScene::BuildLightData() noexcept {
    // 버퍼에 없는 맵 번호다.
    constexpr uint32 MissingMap = 1u << 20;
    for (uint32 index = 0; index < LightCount; ++index) {
        shader::ShaderFloat4* const cells = lightData_ + index * render::ForwardLightFloat4Count;
        render::PackForwardLightData(lights_[index], world_.View().cameraLocation, cells, true);
        shader::ShaderFloat4& shadow = cells[render::ForwardLightShadowRow];
        shadow.y = render::ForwardLightVirtualShadowValue(
            HasMaps(index) ? maps_.FirstReadMap(lightNumbers_[index]) : MissingMap);
        // 거리로 옅어지는 정도와 가장자리를 세우는 정도다.
        shadow.z = world_.Next(0.4f, 1.0f);
        shadow.w = world_.Next(1.0f, 2.0f);
    }
}

Span<const shader::ShaderFloat4> VirtualShadowMaskScene::LightData() const noexcept {
    return Span<const shader::ShaderFloat4>(lightData_,
                                            LightCount * render::ForwardLightFloat4Count);
}

Span<const render::VirtualShadowClipmapLevel>
VirtualShadowMaskScene::Levels(uint32 light) const noexcept {
    return levels_.View().Slice(maps_.FirstMap(lightNumbers_[light]),
                                maps_.MapCount(lightNumbers_[light]));
}

double VirtualShadowMaskScene::Bias(uint32 light) const noexcept {
    return maps_.Maps()[maps_.FirstMap(lightNumbers_[light])].detailBias;
}

bool VirtualShadowMaskScene::UsesMask(uint32 light) const noexcept {
    return maps_.Maps()[maps_.FirstMap(lightNumbers_[light])].mask != VirtualShadowNone;
}

bool VirtualShadowMaskScene::BuildPages() noexcept {
    if (!pages_.Begin(maps_, world_)) {
        return false;
    }

    for (int32 y = 0; y < VirtualShadowMaskWorld::ViewHeight; ++y) {
        for (int32 x = 0; x < VirtualShadowMaskWorld::ViewWidth; ++x) {
            const IntVec2 pixel(x, y);
            if (world_.PixelAt(pixel).depth > 0.0f) {
                for (uint32 light = 0; light < LightCount; ++light) {
                    AddPagesOf(light, world_.PositionOf(pixel));
                }
            }
        }
    }

    pages_.Link();
    return true;
}

// position은 카메라에서 잰 점이다.
void VirtualShadowMaskScene::AddPagesOf(uint32 light, const Vec3d& position) noexcept {
    using namespace virtual_shadow_mask_scene;
    const uint32 first = maps_.FirstMap(lightNumbers_[light]);
    const uint32 count = maps_.MapCount(lightNumbers_[light]);
    const LightPages pages = PagesOf(light);
    const render::virtual_shadow_rays::DirectionalRays<LightPages> rays(
        Levels(light), Bias(light), world_.Screen().orthographic, pages);
    const uint32 read = rays.StepAt(position.Length());
    for (uint32 step = read; step < count && step <= read + CoarseSteps; ++step) {
        const Vec3d texel = rays.Project(step, world_.View().cameraLocation + position);
        const IntVec2 page = PageOf(Vec2d(texel.x, texel.y));
        // 가장 성긴 것은 늘 둔다.
        if (VirtualShadowMaskPages::IsInMap(0, page) &&
            (step == read + CoarseSteps || !IsDropped(first + step, page))) {
            pages_.Add(first + step, 0, page);
        }
    }
}

} // namespace sandbox
