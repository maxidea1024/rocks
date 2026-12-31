#include "VirtualShadowMaskScene.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <RenderData/MaterialEnums.h>
#include <Renderer/GBufferEncoding.h>
#include <Renderer/LightGrid.h>
#include <Renderer/VirtualShadowDetail.h>
#include <Renderer/VirtualShadowMapData.h>
#include <Renderer/VirtualShadowProjection.h>
#include <Shared/VirtualShadowPageLayout.h>

namespace sandbox {

using namespace rocks;
using namespace rocks::render::virtual_shadow_layout;

namespace virtual_shadow_mask_scene {

constexpr double Pi = 3.14159265358979323846;
constexpr uint32 PoolTexels = VirtualShadowMaskScene::PoolRowPages * VirtualShadowPageTexels;
constexpr uint32 PoolPages =
    VirtualShadowMaskScene::PoolRowPages * VirtualShadowMaskScene::PoolRowPages;
// 화소마다 이만큼 성긴 단계의 페이지도 둔다. 광선이 화소가 읽지 않는 페이지로 나가도 읽을 것이
// 있다.
constexpr uint32 CoarseSteps = 3;

Vec3d FromAngles(double pitch, double yaw) noexcept {
    const double level = math::Cos(pitch);
    return Vec3d(level * math::Cos(yaw), level * math::Sin(yaw), math::Sin(pitch));
}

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

bool IsInMap(const IntVec2& page) noexcept {
    constexpr int32 Pages = static_cast<int32>(VirtualShadowMapPages);
    return page.x >= 0 && page.y >= 0 && page.x < Pages && page.y < Pages;
}

} // namespace virtual_shadow_mask_scene

VirtualShadowMaskScene::VirtualShadowMaskScene(Allocator& allocator) noexcept
    : maps_(allocator), pixels_(allocator), words_(allocator), depths_(allocator),
      levels_(allocator) {
}

bool VirtualShadowMaskScene::Build(uint32 round) noexcept {
    missingLight_ = round % 4 == 3 ? round / 4 % LightCount : LightCount;
    hasOpacity_ = round % 5 != 4;
    if (!BuildView(round)) {
        return false;
    }

    BuildWorld();
    if (!BuildMaps() || !BuildPixels()) {
        return false;
    }

    BuildLightData();
    return BuildPages();
}

bool VirtualShadowMaskScene::BuildView(uint32 round) noexcept {
    using namespace virtual_shadow_mask_scene;
    viewDistance_ = platform::PlatformMath::Pow(2.0, static_cast<double>(Next(8.5f, 11.5f)));
    base_ = Vec3d(Next(-1.0e6f, 1.0e6f), Next(-1.0e6f, 1.0e6f), Next(-1.0e4f, 1.0e4f));
    const double pitch = Next(-1.4f, -0.5f);
    const double yaw = Next(-3.1f, 3.1f);
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.cameraLocation = base_ - FromAngles(pitch, yaw) * viewDistance_;
    desc.cameraRotation = Rotator<double>(pitch * 180.0 / Pi, yaw * 180.0 / Pi, 0.0);
    desc.renderSize = IntVec2(ViewWidth, ViewHeight);
    desc.bufferSize = IntVec2(SceneWidth, SceneHeight);
    desc.viewRectMin = IntVec2(ViewLeft, ViewTop);
    if (round % 3 == 2) {
        desc.projection = render::ViewProjection::Orthographic;
        desc.orthoWidth = viewDistance_ * 0.5;
        desc.orthoFarPlane = viewDistance_ * 8.0;
    } else {
        desc.horizontalFov = 0.5;
        desc.nearPlane = 10.0;
    }

    auto view = render::MakeRenderView(desc);
    if (!view) {
        return false;
    }

    view_ = view.Value();
    screen_ = render::VirtualShadowScreenOf(view_, 0.5f);
    return true;
}

void VirtualShadowMaskScene::BuildWorld() noexcept {
    using namespace virtual_shadow_mask_scene;
    for (Box& box : boxes_) {
        const Vec3d center(viewDistance_ * static_cast<double>(Next(-0.2f, 0.2f)),
                           viewDistance_ * static_cast<double>(Next(-0.2f, 0.2f)), 0.0);
        const double half = viewDistance_ * static_cast<double>(Next(0.01f, 0.05f));
        // 땅에 선 것과 떠 있는 것이 섞인다.
        const double low = math::Max(static_cast<double>(Next(-0.1f, 0.1f)), 0.0) * viewDistance_;
        const double height = viewDistance_ * static_cast<double>(Next(0.02f, 0.15f));
        box.low = base_ + center + Vec3d(-half, -half, low);
        box.high = base_ + center + Vec3d(half, half, low + height);
    }

    for (uint32 index = 0; index < LightCount; ++index) {
        render::RenderLightDesc& light = lights_[index];
        light = render::RenderLightDesc{};
        light.kind = render::RenderLightKind::Directional;
        light.direction = FromAngles(Next(0.4f, 1.4f), Next(-3.1f, 3.1f));
        const Vec3d side = Cross(light.direction, Vec3d(0.3, 0.9, 0.1));
        light.tangent = side * (1.0 / side.Length());
        // 방향광의 sourceRadius는 각반지름의 sin이다. 넓은 해는 받는 곳 mask를 쓰지 않는다.
        light.sourceRadius = index == 0 ? Next(0.002f, 0.02f) : Next(0.05f, 0.2f);
        light.castShadows = true;
        light.transmission = random_.NextUInt32Below(2) == 0;
    }
}

bool VirtualShadowMaskScene::BuildMaps() noexcept {
    maps_.Begin(render::VirtualShadowSettings{});
    for (uint32 index = 0; index < LightCount; ++index) {
        auto added = maps_.AddClipmap(index, 0, 1, lights_[index], view_.cameraLocation);
        if (!added) {
            return false;
        }

        // 화면이 작다. 또렷한 단계를 골라 화면이 페이지 여러 개에 걸치게 한다.
        const double setting = Next(-4.5f, -3.0f);
        const double screen = render::VirtualShadowScreenBias(view_);
        maps_.SetDetailBias(added.Value(),
                            view_.projection == render::ViewProjection::Orthographic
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

Vec3d VirtualShadowMaskScene::Unproject(double x, double y, double depth) const noexcept {
    const Vec4d point = view_.clipToTranslatedWorld.TransformVector4(Vec4d(x, y, depth, 1.0));
    return Vec3d(point.x, point.y, point.z) * (1.0 / point.w);
}

VirtualShadowMaskScene::Hit VirtualShadowMaskScene::Trace(const Vec3d& origin,
                                                          const Vec3d& direction,
                                                          double first) const noexcept {
    constexpr double Parallel = 1.0e-12;
    Hit hit;
    hit.distance = NumericLimits<double>::Max();
    if (math::Abs(direction.z) > Parallel) {
        const double ground = (base_.z - origin.z) / direction.z;
        if (ground > first) {
            hit = Hit{true, ground, Vec3d(0.0, 0.0, 1.0)};
        }
    }

    for (const Box& box : boxes_) {
        const double lows[3] = {box.low.x - origin.x, box.low.y - origin.y, box.low.z - origin.z};
        const double highs[3] = {box.high.x - origin.x, box.high.y - origin.y,
                                 box.high.z - origin.z};
        const double along[3] = {direction.x, direction.y, direction.z};
        double enter = -NumericLimits<double>::Max();
        double leave = NumericLimits<double>::Max();
        uint32 enterAxis = 0;
        for (uint32 axis = 0; axis < 3; ++axis) {
            if (math::Abs(along[axis]) <= Parallel) {
                if (lows[axis] > 0.0 || highs[axis] < 0.0) {
                    leave = -NumericLimits<double>::Max();
                }

                continue;
            }

            const double a = lows[axis] / along[axis];
            const double b = highs[axis] / along[axis];
            if (math::Min(a, b) > enter) {
                enter = math::Min(a, b);
                enterAxis = axis;
            }

            leave = math::Min(leave, math::Max(a, b));
        }

        if (enter < leave && enter > first && enter < hit.distance) {
            const double side = along[enterAxis] > 0.0 ? -1.0 : 1.0;
            hit = Hit{true, enter,
                      Vec3d(enterAxis == 0 ? side : 0.0, enterAxis == 1 ? side : 0.0,
                            enterAxis == 2 ? side : 0.0)};
        }
    }

    return hit;
}

bool VirtualShadowMaskScene::BuildPixels() noexcept {
    constexpr ShadingModel Models[] = {ShadingModel::DefaultLit,
                                       ShadingModel::DefaultLit,
                                       ShadingModel::DefaultLit,
                                       ShadingModel::DefaultLit,
                                       ShadingModel::Cloth,
                                       ShadingModel::Subsurface,
                                       ShadingModel::TwoSidedFoliage,
                                       ShadingModel::SubsurfaceProfile,
                                       ShadingModel::Hair,
                                       ShadingModel::Eye,
                                       ShadingModel::Unlit};
    if (!pixels_.TryResize(ScenePixels)) {
        return false;
    }

    for (int32 y = 0; y < SceneHeight; ++y) {
        for (int32 x = 0; x < SceneWidth; ++x) {
            // 사각형 밖도 같은 장면으로 채운다. 셰이더가 다른 화소를 읽으면 드러난다.
            const double ndcX = (x - ViewLeft + 0.5) / ViewWidth * 2.0 - 1.0;
            const double ndcY = 1.0 - (y - ViewTop + 0.5) / ViewHeight * 2.0;
            const Vec3d from = Unproject(ndcX, ndcY, 1.0);
            const Vec3d along = Unproject(ndcX, ndcY, 0.5) - from;
            const Hit hit = Trace(view_.cameraLocation + from, along, 0.0);
            Texels& texels = pixels_[static_cast<usize>(y * SceneWidth + x)];
            texels = Texels{};
            render::GBufferSurface surface;
            if (hit.found && random_.NextUInt32Below(20) != 0) {
                const Vec3d point = from + along * hit.distance;
                const Vec4d clip = view_.translatedWorldToClip.TransformVector4(
                    Vec4d(point.x, point.y, point.z, 1.0));
                texels.depth = static_cast<float>(clip.z / clip.w);
                surface.normal =
                    Vec3(static_cast<float>(hit.normal.x), static_cast<float>(hit.normal.y),
                         static_cast<float>(hit.normal.z));
            }

            constexpr uint32 ModelCount = sizeof(Models) / sizeof(Models[0]);
            surface.shadingModel = static_cast<uint32>(Models[random_.NextUInt32Below(ModelCount)]);
            surface.opacity = Next(0.0f, 1.0f);
            const render::GBufferTexels encoded = render::EncodeGBuffer(surface, {});
            texels.a = encoded.a;
            platform::MemoryCopy(texels.b, encoded.b, sizeof(texels.b));
            if (hasOpacity_) {
                platform::MemoryCopy(texels.d, encoded.d, sizeof(texels.d));
            }
        }
    }

    return true;
}

void VirtualShadowMaskScene::BuildLightData() noexcept {
    // 버퍼에 없는 맵 번호다.
    constexpr uint32 MissingMap = 1u << 20;
    for (uint32 index = 0; index < LightCount; ++index) {
        shader::ShaderFloat4* const cells = lightData_ + index * render::ForwardLightFloat4Count;
        render::PackForwardLightData(lights_[index], view_.cameraLocation, cells, true);
        shader::ShaderFloat4& shadow = cells[render::ForwardLightShadowRow];
        shadow.y = render::ForwardLightVirtualShadowValue(
            HasMaps(index) ? maps_.FirstReadMap(lightNumbers_[index]) : MissingMap);
        // 거리로 옅어지는 정도와 가장자리를 세우는 정도다.
        shadow.z = Next(0.4f, 1.0f);
        shadow.w = Next(1.0f, 2.0f);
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

uint32& VirtualShadowMaskScene::Cell(uint32 map, const IntVec2& page) noexcept {
    // 방향광의 맵은 mip이 하나다.
    return words_[maps_.Maps()[map].table + static_cast<uint32>(page.y) * VirtualShadowMapPages +
                  static_cast<uint32>(page.x)];
}

bool VirtualShadowMaskScene::BuildPages() noexcept {
    using namespace virtual_shadow_mask_scene;
    const usize tableWords = maps_.Blocks().Size() * VirtualShadowBlockCells;
    const usize mapWords = maps_.Maps().Size() * VirtualShadowMapWords;
    words_.Clear();
    depths_.Clear();
    if (!words_.TryResize(tableWords + mapWords) ||
        !depths_.TryResize(usize{PoolTexels} * PoolTexels)) {
        return false;
    }

    pageCount_ = 0;
    const Span<uint32> words(words_.Data(), words_.Size());
    for (usize map = 0; map < maps_.Maps().Size(); ++map) {
        render::EncodeVirtualShadowMap(
            maps_.Maps()[map], screen_,
            words.Slice(tableWords + map * VirtualShadowMapWords, VirtualShadowMapWords));
    }

    for (int32 y = 0; y < ViewHeight; ++y) {
        for (int32 x = 0; x < ViewWidth; ++x) {
            const usize index = static_cast<usize>((y + ViewTop) * SceneWidth + x + ViewLeft);
            const float depth = pixels_[index].depth;
            if (depth > 0.0f) {
                const Vec3d point = Unproject((x + 0.5) / ViewWidth * 2.0 - 1.0,
                                              1.0 - (y + 0.5) / ViewHeight * 2.0, depth);
                for (uint32 light = 0; light < LightCount; ++light) {
                    AddPagesOf(light, point);
                }
            }
        }
    }

    LinkPages();
    return true;
}

// position은 카메라에서 잰 점이다.
void VirtualShadowMaskScene::AddPagesOf(uint32 light, const Vec3d& position) noexcept {
    using namespace virtual_shadow_mask_scene;
    const uint32 first = maps_.FirstMap(lightNumbers_[light]);
    const uint32 count = maps_.MapCount(lightNumbers_[light]);
    const LightPages pages{*this, light};
    const render::virtual_shadow_rays::DirectionalRays<LightPages> rays(
        Levels(light), Bias(light), screen_.orthographic, pages);
    const uint32 read = rays.StepAt(position.Length());
    for (uint32 step = read; step < count && step <= read + CoarseSteps; ++step) {
        const Vec3d texel = rays.Project(step, view_.cameraLocation + position);
        const IntVec2 page = PageOf(Vec2d(texel.x, texel.y));
        // 가장 성긴 것은 늘 둔다.
        if (IsInMap(page) && (step == read + CoarseSteps || !IsDropped(first + step, page))) {
            AddPage(first + step, page);
        }
    }
}

void VirtualShadowMaskScene::AddPage(uint32 map, const IntVec2& page) noexcept {
    using namespace virtual_shadow_mask_scene;
    uint32& cell = Cell(map, page);
    if ((cell & VirtualShadowTableHere) != 0 || pageCount_ >= PoolPages) {
        return;
    }

    const uint32 slot = pageCount_++;
    cell = VirtualShadowTableAny | VirtualShadowTableHere |
           (slot % PoolRowPages) << VirtualShadowTablePageXShift |
           (slot / PoolRowPages) << VirtualShadowTablePageYShift;
    FillPage(map, page, slot);
}

void VirtualShadowMaskScene::FillPage(uint32 map, const IntVec2& page, uint32 slot) noexcept {
    using namespace virtual_shadow_mask_scene;
    // 맵의 면은 장면보다 한참 뒤에서 시작한다. 그 앞에 있는 표면도 모두 담는다.
    constexpr double Behind = -1.0e12;
    const render::VirtualShadowProjection& projection = maps_.Maps()[map].projection;
    for (uint32 y = 0; y < VirtualShadowPageTexels; ++y) {
        for (uint32 x = 0; x < VirtualShadowPageTexels; ++x) {
            const double texelX = page.x * static_cast<double>(VirtualShadowPageTexels) + x + 0.5;
            const double texelY = page.y * static_cast<double>(VirtualShadowPageTexels) + y + 0.5;
            const double u = (texelX * 2.0 / VirtualShadowMapTexels - 1.0) / projection.scale;
            const double v = (1.0 - texelY * 2.0 / VirtualShadowMapTexels) / projection.scale;
            const Hit hit = Trace(projection.origin + projection.axisX * u + projection.axisY * v,
                                  projection.axisZ, Behind);
            const double depth =
                hit.found
                    ? math::Clamp(0.5 - hit.distance / (2.0 * projection.depthRange), 0.0, 1.0)
                    : 0.0;
            const uint32 poolX = slot % PoolRowPages * VirtualShadowPageTexels + x;
            const uint32 poolY = slot / PoolRowPages * VirtualShadowPageTexels + y;
            depths_[usize{poolY} * PoolTexels + poolX] =
                platform::BitCast<uint32>(static_cast<float>(depth));
        }
    }
}

void VirtualShadowMaskScene::LinkPages() noexcept {
    using namespace virtual_shadow_mask_scene;
    constexpr int32 Pages = static_cast<int32>(VirtualShadowMapPages);
    for (usize index = maps_.Maps().Size(); index-- > 0;) {
        const uint32 map = static_cast<uint32>(index);
        if (maps_.Maps()[map].stepsLeft == 0) {
            continue;
        }

        const IntVec2 offset = maps_.Maps()[map].nextOffset;
        for (int32 y = 0; y < Pages; ++y) {
            for (int32 x = 0; x < Pages; ++x) {
                uint32& cell = Cell(map, IntVec2(x, y));
                const IntVec2 next((x >> 1) + offset.x, (y >> 1) + offset.y);
                if ((cell & VirtualShadowTableHere) != 0 || !IsInMap(next)) {
                    continue;
                }

                const uint32 coarse = Cell(map + 1, next);
                if ((coarse & VirtualShadowTableAny) != 0) {
                    const uint32 step =
                        (coarse & VirtualShadowTableHere) != 0
                            ? 0
                            : (coarse >> VirtualShadowTableStepShift) & VirtualShadowTableStepMask;
                    constexpr uint32 Place =
                        VirtualShadowTablePageMask << VirtualShadowTablePageXShift |
                        VirtualShadowTablePageMask << VirtualShadowTablePageYShift;
                    cell = VirtualShadowTableAny | (coarse & Place) |
                           (step + 1) << VirtualShadowTableStepShift;
                }
            }
        }
    }
}

render::virtual_shadow_rays::Page
VirtualShadowMaskScene::FindPage(uint32 light, uint32 step, const IntVec2& page) const noexcept {
    const uint32 map = maps_.FirstMap(lightNumbers_[light]) + step;
    const uint32 cell =
        words_[maps_.Maps()[map].table + static_cast<uint32>(page.y) * VirtualShadowMapPages +
               static_cast<uint32>(page.x)];
    render::virtual_shadow_rays::Page found;
    found.found = (cell & VirtualShadowTableAny) != 0;
    found.coarser = (cell & VirtualShadowTableHere) != 0
                        ? 0
                        : (cell >> VirtualShadowTableStepShift) & VirtualShadowTableStepMask;
    return found;
}

double VirtualShadowMaskScene::LoadDepth(uint32 light, uint32 step,
                                         const IntVec2& texel) const noexcept {
    using namespace virtual_shadow_mask_scene;
    const uint32 map = maps_.FirstMap(lightNumbers_[light]) + step;
    constexpr int32 PageSize = static_cast<int32>(VirtualShadowPageTexels);
    const uint32 cell = words_[maps_.Maps()[map].table +
                               static_cast<uint32>(texel.y / PageSize) * VirtualShadowMapPages +
                               static_cast<uint32>(texel.x / PageSize)];
    const uint32 poolX = ((cell >> VirtualShadowTablePageXShift) & VirtualShadowTablePageMask) *
                             VirtualShadowPageTexels +
                         static_cast<uint32>(texel.x % PageSize);
    const uint32 poolY = ((cell >> VirtualShadowTablePageYShift) & VirtualShadowTablePageMask) *
                             VirtualShadowPageTexels +
                         static_cast<uint32>(texel.y % PageSize);
    return static_cast<double>(
        platform::BitCast<float>(depths_[usize{poolY} * PoolTexels + poolX]));
}

} // namespace sandbox
