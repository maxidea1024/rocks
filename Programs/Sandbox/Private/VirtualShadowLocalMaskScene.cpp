#include "VirtualShadowLocalMaskScene.h"
#include "VirtualShadowTestSettings.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/VirtualShadowLocalRays.h>
#include <Shared/VirtualShadowPageLayout.h>

namespace sandbox {

using namespace rocks;
using namespace rocks::render::virtual_shadow_layout;

namespace virtual_shadow_local_mask_scene {

constexpr uint32 Seed = 52021;
// 버퍼에 없는 맵 번호다.
constexpr uint32 MissingMap = 1u << 20;
// 광원 자료에서 접촉 그림자와 광선 추적 층이 있는 칸이다.
constexpr uint32 ContactRow = 9;
// 화소마다 이만큼 성긴 mip의 페이지도 둔다. 마지막 mip은 늘 있다.
constexpr uint32 CoarseSteps = 1;

// 넷에 하나를 뺀다.
bool IsDropped(uint32 map, uint32 mip, const IntVec2& page) noexcept {
    const uint32 mixed = (static_cast<uint32>(page.x) * 73856093u) ^
                         (static_cast<uint32>(page.y) * 19349663u) ^ ((map * 8 + mip) * 83492791u);
    return (mixed >> 7) % 4 == 0;
}

} // namespace virtual_shadow_local_mask_scene

VirtualShadowLocalMaskScene::VirtualShadowLocalMaskScene(Allocator& allocator) noexcept
    : world_(allocator, virtual_shadow_local_mask_scene::Seed), pages_(allocator), maps_(allocator),
      grid_(allocator) {
}

bool VirtualShadowLocalMaskScene::Build(uint32 round) noexcept {
    if (!world_.Build(round)) {
        return false;
    }

    BuildMapLights();
    if (!BuildMaps()) {
        return false;
    }

    BuildLights();
    return BuildGrid(round) && BuildPages();
}

void VirtualShadowLocalMaskScene::BuildMapLights() noexcept {
    constexpr render::RenderLightKind Kinds[MapLights] = {
        render::RenderLightKind::Spot, render::RenderLightKind::Point,
        render::RenderLightKind::Rect, render::RenderLightKind::Point};
    const double size = world_.ViewDistance();
    for (uint32 index = 0; index < MapLights; ++index) {
        render::RenderLightDesc& light = mapLights_[index];
        light = render::RenderLightDesc{};
        light.kind = Kinds[index];
        light.position =
            world_.Base() + Vec3d(size * world_.Next(-0.2f, 0.2f), size * world_.Next(-0.2f, 0.2f),
                                  size * world_.Next(0.25f, 0.6f));
        // 빛이 오는 쪽이다. 대체로 아래를 비춘다.
        light.direction = DirectionFromAngles(world_.Next(1.0f, 1.5f), world_.Next(-3.1f, 3.1f));
        const Vec3d side = Cross(light.direction, Vec3d(0.3, 0.9, 0.1));
        light.tangent = side * (1.0 / side.Length());
        light.attenuationRadius = size * 4.0;
        if (light.kind == render::RenderLightKind::Spot) {
            light.cosOuterCone = world_.Next(0.6f, 0.9f);
            light.invCosConeDifference = 10.0f;
        }
    }
}

bool VirtualShadowLocalMaskScene::BuildMaps() noexcept {
    maps_.Begin(PlainVirtualShadowSettings());
    for (uint32 index = 0; index < MapLights; ++index) {
        // 표에 없는 또렷한 mip을 바라는 화소도 생기게 첫 mip을 여러 가지로 둔다.
        auto added = maps_.AddLocalLight(index, mapLights_[index], world_.Next(0.0f, 5.5f),
                                         world_.ViewDistance());
        if (!added) {
            return false;
        }

        // 화면이 작다. 또렷한 mip을 골라 화면이 페이지 여러 개에 걸치게 한다.
        maps_.SetDetailBias(added.Value(), world_.Next(-4.2f, -2.5f));
        mapNumbers_[index] = added.Value();
    }

    if (!maps_.Finish()) {
        return false;
    }

    for (uint32 index = 0; index < MapLights; ++index) {
        for (uint32 face = 0; face < maps_.MapCount(mapNumbers_[index]); ++face) {
            faces_[index][face] =
                maps_.Maps()[maps_.FirstMap(mapNumbers_[index]) + face].projection;
        }
    }

    return true;
}

void VirtualShadowLocalMaskScene::BuildLights() noexcept {
    using namespace virtual_shadow_local_mask_scene;
    const Vec3d camera = world_.View().cameraLocation;
    const double size = world_.ViewDistance();
    // 앞의 방향광도 가상 그림자를 쓴다. 지역 광원의 마스크는 이것을 읽지도 세지도 않는다.
    render::RenderLightDesc sun;
    sun.kind = render::RenderLightKind::Directional;
    sun.castShadows = true;
    render::PackForwardLightData(sun, camera, lightData_, true);
    lightData_[render::ForwardLightShadowRow].y = render::ForwardLightVirtualShadowValue(0);
    for (uint32 index = 0; index < LocalCount; ++index) {
        const uint32 map = world_.NextBelow(MapLights);
        lightMaps_[index] = map;
        render::RenderLightDesc& light = lights_[index];
        light = mapLights_[map];
        light.castShadows = true;
        light.transmission = world_.NextBelow(2) == 0;
        // 화면의 일부만 닿는 것이 있다.
        light.attenuationRadius =
            size * platform::PlatformMath::Pow(2.0, static_cast<double>(world_.Next(-1.5f, 1.5f)));
        const uint32 shape = world_.NextBelow(6);
        light.sourceRadius =
            shape == 0 ? 0.0f : static_cast<float>(size) * world_.Next(0.002f, 0.04f);
        light.softSourceRadius = shape == 1 ? light.sourceRadius * 0.5f : 0.0f;
        light.sourceLength = shape == 2 ? light.sourceRadius : 0.0f;
        const uint32 use = world_.NextBelow(20);
        // 물체와 다른 조명 채널이다. 자리는 쓰고 값은 0이다.
        light.lightingChannels = use == 0 ? 2u : 1u;
        missing_[index] = use == 1;
        shader::ShaderFloat4* const cells =
            lightData_ + (DirectionalCount + index) * render::ForwardLightFloat4Count;
        render::PackForwardLightData(light, camera, cells, true);
        shader::ShaderFloat4& shadow = cells[render::ForwardLightShadowRow];
        shadow.y = render::ForwardLightVirtualShadowValue(
            missing_[index] ? MissingMap : maps_.FirstReadMap(mapNumbers_[map]));
        // 거리로 옅어지는 정도와 가장자리를 세우는 정도다.
        shadow.z = world_.Next(0.4f, 1.0f);
        shadow.w = world_.Next(1.0f, 2.0f);
        // 뒤의 셋은 자리를 쓰지 않는다: 그림자 없음, atlas의 view 여섯, 광선 추적의 층.
        if (use == 2) {
            shadow.y = 0.0f;
        } else if (use == 3) {
            shadow.y = 6.0f;
        } else if (use == 4) {
            cells[ContactRow].w += 2.0f * static_cast<float>(1 + world_.NextBelow(4));
        }
    }
}

bool VirtualShadowLocalMaskScene::BuildGrid(uint32 round) noexcept {
    constexpr uint32 PixelSize = 16;
    const double size = world_.ViewDistance();
    layout_ = render::LightGridLayout{};
    layout_.pixelSize = PixelSize;
    layout_.sizeX = (VirtualShadowMaskWorld::ViewWidth + PixelSize - 1) / PixelSize;
    layout_.sizeY = (VirtualShadowMaskWorld::ViewHeight + PixelSize - 1) / PixelSize;
    layout_.sizeZ = 6;
    layout_.nearPlane = size * 0.5;
    layout_.zParams = render::CalculateLightGridZParams(size * 0.5, size * 1.5, layout_.sizeZ);
    // 반사 capture가 있는 화면은 머리가 두 벌이다.
    layout_.headerSets = 1 + round % 2;
    const uint32 cells = layout_.CellCount();
    grid_.Clear();
    if (!grid_.TryResize(usize{layout_.VirtualCellCount()} * render::LightGridHeaderUints)) {
        return false;
    }

    uint32 start = 0;
    for (uint32 cell = 0; cell < cells; ++cell) {
        const float density = world_.Next(0.05f, 0.9f);
        const bool overflows = world_.NextBelow(8) == 0;
        uint32 count = 0;
        for (uint32 light = 0; light < LocalCount; ++light) {
            if (world_.Next(0.0f, 1.0f) < density) {
                if (!grid_.TryPushBack(light)) {
                    return false;
                }

                ++count;
            }
        }

        grid_[cell * render::LightGridHeaderUints] = start;
        grid_[cell * render::LightGridHeaderUints + 1] =
            count | (overflows ? render::LightGridOverflowBit : 0u);
        start += count;
    }

    // 뒤의 머리는 반사 capture의 것이다. 잘못 읽으면 드러나는 값을 둔다.
    for (uint32 cell = cells; cell < layout_.VirtualCellCount(); ++cell) {
        grid_[cell * render::LightGridHeaderUints + 1] = 1;
    }

    return true;
}

uint32 VirtualShadowLocalMaskScene::LightsIn(uint32 cell) const noexcept {
    const uint32 packed = grid_[cell * render::LightGridHeaderUints + 1];
    return (packed & render::LightGridOverflowBit) != 0 ? LocalCount : packed;
}

uint32 VirtualShadowLocalMaskScene::LightAt(uint32 cell, uint32 entry) const noexcept {
    const uint32 header = cell * render::LightGridHeaderUints;
    if ((grid_[header + 1] & render::LightGridOverflowBit) != 0) {
        return entry;
    }

    return grid_[usize{layout_.VirtualCellCount()} * render::LightGridHeaderUints + grid_[header] +
                 entry];
}

Span<const shader::ShaderFloat4> VirtualShadowLocalMaskScene::LightData() const noexcept {
    return Span<const shader::ShaderFloat4>(lightData_, (DirectionalCount + LocalCount) *
                                                            render::ForwardLightFloat4Count);
}

VirtualShadowLocalMaskScene::LightPages
VirtualShadowLocalMaskScene::PagesOf(uint32 light) const noexcept {
    return LightPages{pages_, maps_.FirstMap(mapNumbers_[lightMaps_[light]])};
}

Span<const render::VirtualShadowProjection>
VirtualShadowLocalMaskScene::Faces(uint32 light) const noexcept {
    const uint32 map = lightMaps_[light];
    return Span<const render::VirtualShadowProjection>(faces_[map],
                                                       maps_.MapCount(mapNumbers_[map]));
}

uint32 VirtualShadowLocalMaskScene::FirstMip(uint32 light) const noexcept {
    return maps_.Maps()[maps_.FirstMap(mapNumbers_[lightMaps_[light]])].firstMip;
}

double VirtualShadowLocalMaskScene::Bias(uint32 light) const noexcept {
    return maps_.Maps()[maps_.FirstMap(mapNumbers_[lightMaps_[light]])].detailBias;
}

bool VirtualShadowLocalMaskScene::BuildPages() noexcept {
    if (!pages_.Begin(maps_, world_)) {
        return false;
    }

    // 면마다 가장 성긴 페이지는 늘 있다. 광선이 어디로 나가도 읽을 것이 있다.
    for (uint32 index = 0; index < MapLights; ++index) {
        const uint32 first = maps_.FirstMap(mapNumbers_[index]);
        for (uint32 face = 0; face < maps_.MapCount(mapNumbers_[index]); ++face) {
            pages_.Add(first + face, VirtualShadowMipCount - 1, IntVec2(0, 0));
        }
    }

    const render::VirtualShadowScreen& screen = world_.Screen();
    const Vec3d forward = render::ViewForwardOf(world_.View());
    for (int32 y = 0; y < VirtualShadowMaskWorld::ViewHeight; ++y) {
        for (int32 x = 0; x < VirtualShadowMaskWorld::ViewWidth; ++x) {
            const IntVec2 pixel(x, y);
            if (world_.PixelAt(pixel).depth > 0.0f) {
                const Vec3d position = world_.PositionOf(pixel);
                const double pixelSize =
                    screen.pixelSize * (screen.orthographic ? 1.0 : Dot(position, forward));
                for (uint32 light = 0; light < MapLights; ++light) {
                    AddPagesOf(light, world_.View().cameraLocation + position, pixelSize);
                }
            }
        }
    }

    pages_.Link();
    return true;
}

void VirtualShadowLocalMaskScene::AddPagesOf(uint32 mapLight, const Vec3d& position,
                                             double pixelSize) noexcept {
    using namespace virtual_shadow_local_mask_scene;
    const uint32 first = maps_.FirstMap(mapNumbers_[mapLight]);
    const render::VirtualShadowMap& map = maps_.Maps()[first];
    const LightPages pages{pages_, first};
    const render::virtual_shadow_rays::LocalRays<LightPages> rays(
        Span<const render::VirtualShadowProjection>(faces_[mapLight],
                                                    maps_.MapCount(mapNumbers_[mapLight])),
        map.firstMip, map.detailBias, pages);
    const uint32 face = rays.FaceOf(position - map.projection.origin);
    const render::VirtualShadowProjection& projection = faces_[mapLight][face];
    const Vec4d clip = render::VirtualShadowClipOf(projection, position);
    if (clip.w < projection.nearZ) {
        return;
    }

    const Vec2d texel = render::VirtualShadowTexelOf(clip);
    const IntVec2 finest(math::FloorToInt32(texel.x / VirtualShadowPageTexels),
                         math::FloorToInt32(texel.y / VirtualShadowPageTexels));
    if (!VirtualShadowMaskPages::IsInMap(0, finest)) {
        return;
    }

    const uint32 read = rays.MipAt(projection, clip.w, pixelSize);
    for (uint32 mip = read; mip < VirtualShadowMipCount && mip <= read + CoarseSteps; ++mip) {
        const IntVec2 page(finest.x >> mip, finest.y >> mip);
        if (mip != read || !IsDropped(first + face, mip, page)) {
            pages_.Add(first + face, mip, page);
        }
    }
}

} // namespace sandbox
