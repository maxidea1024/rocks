#include "VirtualShadowTestReads.h"

#if SANDBOX_POLYTE_BUILD
#include "SandboxShaders.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/VirtualShadowDetail.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowProjection.h>
#include <Renderer/VirtualShadowScreen.h>
#include <Shared/VirtualShadowPageLayout.h>
#include <stdio.h>

namespace sandbox {

using namespace rocks;

namespace virtual_shadow_test_reads {

using namespace render::virtual_shadow_layout;
using shader::ShaderFloat4;

TraceScopeName ReadPassName("SelfTest.VirtualShadowReads");

// 셰이더의 그룹 크기와, 점 하나의 입력(float4)과 답(uint)의 수다.
constexpr uint32 GroupSize = 64;
constexpr uint32 PointValues = 4;
constexpr uint32 ResultWords = 2;
constexpr uint32 FlagPushes = 1;
constexpr uint32 FlagCoarse = 2;
constexpr uint32 ResultFound = 1;
constexpr uint32 ResultOccluded = 2;

// 점의 종류다. 구의 표면이 절반이다.
constexpr uint32 KindCount = 4;
constexpr uint32 PlaneKind = 2;
constexpr uint32 SpaceKind = 3;
// 평면의 높이(카메라에서 잰 cm)다. 모든 구의 아래다.
constexpr double PlaneHeight = -450.0;
// 빈 공간의 점을 고르는 깊이(cm)다. 직교 맵은 단계의 중심에서 앞뒤로 잰다.
constexpr double SpaceNear = 50.0;
constexpr double SpaceFar = 1800.0;
constexpr double SpaceHalf = 900.0;
constexpr uint32 PointTries = 64;

// 셰이더(VirtualShadowSampling.rsh)의 치우침 식의 값이다.
constexpr double MinNormalBias = 0.02;
constexpr double MaxSlopeBias = 100.0;
constexpr double SlopeBiasScale = 2.0;

// 셰이더의 float와 답이 갈릴 수 있는 경계의 폭이다: texel(mip 0)과 단계(log2)다.
constexpr double TexelMargin = 0.03;
constexpr double LevelMargin = 1.0e-3;
// 면이 빛과 이보다 나란하면(cos) 치우침이 끝없이 커져 견주지 않는다.
constexpr double MinSlopeCosine = 1.0e-2;
// 원근의 깊이를 float로 담아 잃는 양이다. 거리의 비율이다.
constexpr double DepthShare = 2.0e-6;
constexpr double DepthSlack = 0.01;
constexpr double BiasShare = 1.0e-3;
constexpr uint32 MaxReported = 4;

const char* const LightNames[VirtualShadowTestLightCount] = {"point", "spot", "directional"};
constexpr render::RenderLightKind LightKinds[VirtualShadowTestLightCount] = {
    render::RenderLightKind::Point, render::RenderLightKind::Spot,
    render::RenderLightKind::Directional};

// 맵의 ndc를 지나는 광선이다. 깊이 z(맵의 축으로 잰 cm)인 점은 start + direction × z다.
struct MapRay {
    Vec3d start;
    Vec3d direction;
};

MapRay RayOf(const render::VirtualShadowProjection& projection, const Vec2d& ndc) noexcept {
    const Vec3d side = projection.axisX * (ndc.x / projection.scale) +
                       projection.axisY * (ndc.y / projection.scale);
    if (projection.orthographic) {
        return {projection.origin + side, projection.axisZ};
    }

    return {projection.origin, side + projection.axisZ};
}

// mip의 texel 자리(왼쪽 위가 0)를 ndc로 옮긴다.
Vec2d NdcOf(const Vec2d& texel, uint32 mip) noexcept {
    const double side = static_cast<double>(VirtualShadowMapTexels >> mip);
    return Vec2d(texel.x / side * 2.0 - 1.0, 1.0 - texel.y / side * 2.0);
}

Vec3d InAxes(const render::VirtualShadowProjection& projection, const Vec3d& value) noexcept {
    return Vec3d(Dot(value, projection.axisX), Dot(value, projection.axisY),
                 Dot(value, projection.axisZ));
}

bool IsNearInteger(double value, double margin) noexcept {
    return math::Abs(value - math::Floor(value + 0.5)) < margin;
}

// texel(mip 0)이 한 변 size인 칸의 경계에 있는가다.
bool IsAtEdge(const Vec2d& texel, double size) noexcept {
    return IsNearInteger(texel.x / size, TexelMargin / size) ||
           IsNearInteger(texel.y / size, TexelMargin / size);
}

// 맵 안에서 페이지의 칸이다(3.2절).
uint32 CellOf(const render::VirtualShadowMap& map, uint32 mip, uint32 x, uint32 y) noexcept {
    uint32 cell = map.table;
    for (uint32 before = map.firstMip; before < mip; ++before) {
        const uint32 side = VirtualShadowMapPages >> before;
        cell += side * side;
    }

    return cell + y * (VirtualShadowMapPages >> mip) + x;
}

// 광선이 구에 닿는 깊이다. back이면 뒤쪽이다. 닿지 않으면 0이다.
double HitDepth(const MapRay& ray, const PolyteShadowSphere& sphere, bool back) noexcept {
    const Vec3d offset = sphere.center - ray.start;
    const double squared = Dot(ray.direction, ray.direction);
    const double along = Dot(ray.direction, offset);
    const double rest =
        along * along - squared * (Dot(offset, offset) - sphere.radius * sphere.radius);
    if (rest < 0.0) {
        return 0.0;
    }

    return (along + (back ? math::Sqrt(rest) : -math::Sqrt(rest))) / squared;
}

// 셰이더가 견주는 깊이 z(cm)다. 이보다 앞에 그려진 것이 점을 가린다. point와 normal은 맵의 축으로
// 잰 값이고 ndc는 texel의 가운데다. 면이 빛과 너무 나란하면 isSure가 거짓이 된다.
double ThresholdOf(const render::VirtualShadowProjection& projection, const Vec3d& point,
                   const Vec3d& normal, const Vec2d& ndc, bool& isSure) noexcept {
    if (Dot(normal, normal) == 0.0) {
        return point.z;
    }

    const double x = ndc.x / projection.scale;
    const double y = ndc.y / projection.scale;
    if (projection.orthographic) {
        isSure = math::Abs(normal.z) >= MinSlopeCosine;
        if (!isSure) {
            return point.z;
        }

        const double plane =
            point.z - (normal.x * (x - point.x) + normal.y * (y - point.y)) / normal.z;
        return point.z - math::Min(SlopeBiasScale * math::Max(point.z - plane, 0.0), MaxSlopeBias);
    }

    // 원근의 깊이는 거리의 역수다. 면 위에서 화면 자리의 일차식이다.
    const double facing = Dot(normal, point);
    isSure = math::Abs(facing) >= MinSlopeCosine * point.Length();
    if (!isSure) {
        return point.z;
    }

    const double depth = 1.0 / point.z;
    const double plane = Dot(normal, Vec3d(x, y, 1.0)) / facing;
    return 1.0 / (depth + math::Min(SlopeBiasScale * math::Max(plane - depth, 0.0),
                                    MaxSlopeBias * depth * depth));
}

} // namespace virtual_shadow_test_reads

VirtualShadowTestReads::VirtualShadowTestReads(PolyteTestLog& log, PolyteTestRenderer& renderer,
                                               Allocator& allocator) noexcept
    : test_(log), renderer_(renderer), points_(allocator), values_(allocator), results_(allocator) {
}

bool VirtualShadowTestReads::MakePoint(const VirtualShadowTestStage& stage,
                                       Span<const PolyteShadowSphere> spheres, uint32 kind,
                                       Point& out) noexcept {
    using namespace virtual_shadow_test_reads;
    const Span<const render::VirtualShadowPageMark> marks = stage.Marks();
    const render::VirtualShadowPageMark& mark =
        marks[random_.NextUInt32Below(static_cast<uint32>(marks.Size()))];
    const render::VirtualShadowMap& map = stage.Maps().Maps()[mark.map];
    const render::VirtualShadowProjection& projection = map.projection;
    out = Point{};
    for (uint32 light = 0; light < VirtualShadowTestLightCount; ++light) {
        const uint32 first = stage.Maps().FirstMap(stage.LightNumber(light));
        out.light =
            mark.map >= first && mark.map - first < stage.MapsOf(light).Size() ? light : out.light;
    }

    const Vec2d texel(Next(mark.firstX, mark.lastX + 1.0) * VirtualShadowPageTexels,
                      Next(mark.firstY, mark.lastY + 1.0) * VirtualShadowPageTexels);
    const MapRay ray = RayOf(projection, NdcOf(texel, mark.mip));
    const Vec3d camera = stage.View().cameraLocation;
    double depth = 0.0;
    if (kind == SpaceKind) {
        out.coarse = random_.NextUInt32Below(2) == 0;
        depth = map.clipmap ? Next(-SpaceHalf, SpaceHalf) : Next(SpaceNear, SpaceFar);
    } else if (kind == PlaneKind) {
        out.normal = Vec3d(0.0, 0.0, 1.0);
        out.pushes = true;
        if (math::Abs(ray.direction.z) < MinSlopeCosine) {
            return false;
        }

        depth = (camera.z + PlaneHeight - ray.start.z) / ray.direction.z;
    } else {
        const PolyteShadowSphere& sphere =
            spheres[random_.NextUInt32Below(static_cast<uint32>(spheres.Size()))];
        depth = HitDepth(ray, sphere, random_.NextUInt32Below(2) == 0);
        out.normal = (ray.start + ray.direction * depth - sphere.center) * (1.0 / sphere.radius);
        // 절반은 밀지 않아 기울기 치우침만으로 자기 그림자를 피하게 한다.
        out.pushes = random_.NextUInt32Below(2) == 0;
        // 카메라에서 너무 먼 구는 float로 옮기며 잃는 자리가 크다.
        if (depth == 0.0 || sphere.slack != 0.0) {
            return false;
        }
    }

    if (!map.clipmap && (depth <= projection.nearZ || depth > map.radius)) {
        return false;
    }

    out.position = ray.start + ray.direction * depth;
    // 고를 mip을 정하고 그 mip이 나올 화면 깊이를 준다. 방향광은 화면 깊이를 쓰지 않는다.
    const double wanted =
        render::VirtualShadowTexelSize(projection, depth) *
        static_cast<double>(1u << random_.NextUInt32Below(VirtualShadowMipCount)) * Next(1.0, 2.0);
    out.viewDepth = wanted / render::VirtualShadowPixelSize(stage.View(), 1.0);
    return true;
}

bool VirtualShadowTestReads::Build(const VirtualShadowTestStage& stage,
                                   Span<const PolyteShadowSphere> spheres) noexcept {
    using namespace virtual_shadow_test_reads;
    points_.Clear();
    values_.Clear();
    if (!test_.Check(points_.TryReserve(PointCount).IsOk() &&
                         values_.TryReserve(usize{PointCount} * PointValues).IsOk(),
                     "the read points allocate")) {
        return false;
    }

    const Vec3d camera = stage.View().cameraLocation;
    for (uint32 index = 0; index < PointCount; ++index) {
        Point point;
        bool made = false;
        for (uint32 attempt = 0; !made && attempt < PointTries; ++attempt) {
            made = MakePoint(stage, spheres, index % KindCount, point);
        }

        // 요청한 페이지에 그 종류의 점이 거의 없으면 빈 공간의 점으로 채운다.
        for (uint32 attempt = 0; !made && attempt < PointTries; ++attempt) {
            made = MakePoint(stage, spheres, SpaceKind, point);
        }

        if (!test_.Check(made, "a read point is found")) {
            return false;
        }

        const Vec3d place = point.position - camera;
        const uint32 flags = (point.pushes ? FlagPushes : 0u) | (point.coarse ? FlagCoarse : 0u);
        const ShaderFloat4 rows[PointValues] = {
            {static_cast<float>(place.x), static_cast<float>(place.y), static_cast<float>(place.z),
             static_cast<float>(point.viewDepth)},
            {static_cast<float>(point.normal.x), static_cast<float>(point.normal.y),
             static_cast<float>(point.normal.z), static_cast<float>(flags)},
            {static_cast<float>(stage.Maps().FirstReadMap(stage.LightNumber(point.light))),
             static_cast<float>(LightKinds[point.light]), 0.0f, 0.0f},
            {0.0f, 0.0f, 0.0f, 0.0f}};
        bool added = points_.TryPushBack(point).IsOk();
        for (const ShaderFloat4& row : rows) {
            added = added && values_.TryPushBack(row).IsOk();
        }

        if (!test_.Check(added, "the read points are listed")) {
            return false;
        }
    }

    return true;
}

bool VirtualShadowTestReads::AddPass(const render::SceneGpuFrame& frame,
                                     const render::VirtualShadowPageBuffers& pages) noexcept {
    using namespace virtual_shadow_test_reads;
    if (pipeline_.IsNull()) {
        graphics::ComputePipelineDesc desc;
        desc.bindings.bufferViews[0] = "Pages";
        desc.bindings.bufferViews[1] = "Points";
        desc.bindings.writableBuffers[0] = "Results";
        auto made =
            shaders::CreateComputePipeline(frame.device, shaders::VirtualShadowSampleCS, desc);
        if (!test_.Check(made.IsOk(), "the shadow read pipeline is created")) {
            return false;
        }

        pipeline_ = made.Value();
    }

    render::RenderGraph& graph = frame.graph;
    graphics::BufferDesc resultsDesc;
    resultsDesc.size = uint64{PointCount} * ResultWords * sizeof(uint32);
    resultsDesc.usage = graphics::BufferUsage::ShaderWrite | graphics::BufferUsage::Raw;
    graphics::BufferViewDesc raw;
    raw.kind = graphics::BufferViewKind::Raw;
    graphics::BufferViewDesc rawWrite = raw;
    rawWrite.access = graphics::ViewAccess::ReadWrite;
    auto results = graph.CreateBuffer(resultsDesc, "SelfTestShadowReads");
    auto table = graph.CreateBufferView(pages.table, raw);
    auto points = render::UploadFloat4Buffer(graph, values_.View(), "SelfTestShadowPoints");
    if (!test_.Check(results && table && points, "the shadow read buffers are made")) {
        return false;
    }

    auto write = graph.CreateBufferView(results.Value(), rawWrite);
    if (!test_.Check(write.IsOk(), "the shadow read view is made")) {
        return false;
    }

    const render::GraphBufferView tableView = table.Value();
    const render::GraphBufferView pointsView = points.Value();
    const render::GraphBufferView resultsView = write.Value();
    const render::GraphTexture pool = pages.depths;
    const graphics::PipelineHandle pipeline = pipeline_;
    const uint32 poolSlot = shaders::TextureSlot(shaders::VirtualShadowSampleCS, "Pool");
    render::GraphPassAccesses accesses(graph);
    accesses.BufferView(tableView, graphics::ResourceAccess::SrvCompute)
        .BufferView(pointsView, graphics::ResourceAccess::SrvCompute)
        .Texture(pool, graphics::ResourceAccess::SrvCompute)
        .BufferView(resultsView, graphics::ResourceAccess::UavCompute);
    auto added = graph.AddPass(
        ReadPassName, render::GraphPassKind::Compute, render::GraphPassFlags::None, accesses,
        [=](render::GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(pipeline);
            commands.SetBufferView(0, pass.View(tableView));
            commands.SetBufferView(1, pass.View(pointsView));
            commands.SetTexture(graphics::ShaderStage::Compute, poolSlot, pass.Texture(pool));
            commands.SetWritableBufferView(0, pass.View(resultsView));
            commands.Dispatch(PointCount / GroupSize, 1);
        });
    if (!test_.Check(added.IsOk(), "the shadow reads are recorded")) {
        return false;
    }

    auto exported = graph.ExportBuffer(results.Value(), graphics::ResourceAccess::CopySource);
    resultsHandle_ = exported ? exported.Value() : render::RenderHandle{};
    return test_.Check(exported.IsOk(), "the shadow reads are exported");
}

VirtualShadowTestReads::Place
VirtualShadowTestReads::FindPlace(const VirtualShadowTestStage& stage, const Point& point,
                                  Span<const uint32> table) const noexcept {
    using namespace virtual_shadow_test_reads;
    const render::VirtualShadowScreen screen = stage.Screen();
    const Span<const render::VirtualShadowMap> maps = stage.MapsOf(point.light);
    Place place;
    place.position = point.position;
    if (point.pushes) {
        const double distance = (point.position - screen.camera).Length();
        place.position =
            point.position + point.normal * math::Max(screen.normalBias * distance, MinNormalBias);
    }

    const bool clipmap = maps[0].clipmap;
    uint32 index = 0;
    if (clipmap) {
        // 단계는 밀기 전의 점으로 고른다.
        const double distance = (point.position - screen.camera).Length();
        const double level = platform::PlatformMath::Log2(distance) + maps[0].detailBias;
        place.unsure = !point.coarse && IsNearInteger(level, LevelMargin);
        const int32 step =
            render::VirtualShadowClipmapLevelAt(distance, maps[0].detailBias) - maps[0].level;
        const int32 last = static_cast<int32>(maps[0].stepsLeft);
        index = static_cast<uint32>(point.coarse ? last : math::Clamp(step, 0, last));
    } else if (maps.Size() > 1) {
        // 축이 점과 가장 나란한 면이다.
        double most = 0.0;
        for (uint32 face = 0; face < static_cast<uint32>(maps.Size()); ++face) {
            const double along =
                Dot(place.position - maps[face].projection.origin, maps[face].projection.axisZ);
            place.unsure = place.unsure || math::Abs(along - most) < MinNormalBias;
            index = along > most ? face : index;
            most = math::Max(most, along);
        }
    }

    Vec4d clip = render::VirtualShadowClipOf(maps[index].projection, place.position);
    if (!clipmap && clip.w < maps[index].projection.nearZ) {
        return place;
    }

    Vec2d texel = render::VirtualShadowTexelOf(clip);
    uint32 mip = 0;
    if (!clipmap && point.coarse) {
        mip = VirtualShadowMipCount - 1;
    } else if (!clipmap) {
        const double wanted = render::VirtualShadowLocalMip(
            maps[index].projection, clip.w,
            render::VirtualShadowPixelSize(stage.View(), point.viewDepth), maps[index].detailBias);
        place.unsure = place.unsure || IsNearInteger(wanted, LevelMargin);
        mip = static_cast<uint32>(math::Clamp(math::FloorToInt32(wanted),
                                              static_cast<int32>(maps[index].firstMip),
                                              static_cast<int32>(VirtualShadowMipCount) - 1));
    }

    const double mapTexels = static_cast<double>(VirtualShadowMapTexels);
    place.unsure = place.unsure || IsAtEdge(texel, static_cast<double>(VirtualShadowPageTexels) *
                                                       static_cast<double>(1u << mip));
    if (texel.x < 0.0 || texel.y < 0.0 || texel.x >= mapTexels || texel.y >= mapTexels) {
        return place;
    }

    // 이 단계부터 성긴 쪽으로 가며 페이지가 있는 첫 단계다.
    for (;;) {
        const render::VirtualShadowMap& map = maps[index];
        const uint32 size = 1u << mip;
        const uint32 pageTexels = VirtualShadowPageTexels * size;
        const uint32 cell = CellOf(map, mip, static_cast<uint32>(texel.x) / pageTexels,
                                   static_cast<uint32>(texel.y) / pageTexels);
        if ((table[cell] & VirtualShadowTableHere) != 0) {
            place.found = true;
            place.map = &map;
            place.mip = mip;
            place.unsure = place.unsure || IsAtEdge(texel, static_cast<double>(size));
            // 받는 곳 mask가 켜지 않은 칸은 그리지 않는다.
            place.unsure = place.unsure || !stage.IsLit(map, texel);
            const Vec2d center(math::Floor(texel.x / size) + 0.5,
                               math::Floor(texel.y / size) + 0.5);
            place.ndc = NdcOf(center, mip);
            return place;
        }

        place.coarser = true;
        if (clipmap) {
            if (++index == maps.Size()) {
                return place;
            }

            clip = render::VirtualShadowClipOf(maps[index].projection, place.position);
            texel = render::VirtualShadowTexelOf(clip);
        } else if (++mip == VirtualShadowMipCount) {
            return place;
        }
    }
}

void VirtualShadowTestReads::ComparePoint(const Point& point, const Place& place,
                                          Span<const PolyteShadowSphere> spheres,
                                          const uint32* words, Tally& tally) const noexcept {
    using namespace virtual_shadow_test_reads;
    const bool found = (words[0] & ResultFound) != 0;
    const bool occluded = (words[0] & ResultOccluded) != 0;
    const double distance = static_cast<double>(platform::BitCast<float>(words[1]));
    if (!place.found) {
        ++tally.missing;
        const bool same = !found && !occluded && words[1] == 0;
        if (!same && tally.wrong++ < MaxReported) {
            printf("    %s light at (%.3f, %.3f, %.3f): state %u where no page is given\n",
                   LightNames[point.light], point.position.x, point.position.y, point.position.z,
                   words[0]);
        }

        return;
    }

    // 보통 메시는 줄이지 않는다.
    const render::VirtualShadowProjection& projection = place.map->projection;
    const PolyteShadowExpectation expectation(*place.map, place.mip, spheres, 0.0);
    const PolyteShadowExpectation::Range drawn = expectation.RangeAt(place.ndc, false);
    const Vec3d local = InAxes(projection, place.position - projection.origin);
    bool isSure = true;
    const double threshold =
        ThresholdOf(projection, local, InAxes(projection, point.normal), place.ndc, isSure);
    const double slack =
        (projection.orthographic ? projection.depthRange * VirtualShadowTestDepthShare
                                 : DepthSlack + local.z * DepthShare) +
        (local.z - threshold) * BiasShare;
    const bool shaded = isSure && drawn.back < threshold - slack;
    const bool lit = isSure && drawn.front > threshold + slack;
    if (!shaded && !lit) {
        ++tally.unsure;
        return;
    }

    bool same = found && occluded == shaded;
    if (shaded) {
        ++tally.shaded;
        const double spread = slack + (local.z - drawn.front) * DepthShare;
        // 셰이더는 지역 광원의 거리를 광원에서 점으로 가는 광선을 따라 잰다. 맵의 축으로 잰 깊이로
        // 바꿔 견준다.
        const double along =
            projection.orthographic ? distance : distance * local.z / local.Length();
        same = same && along >= local.z - drawn.back - spread &&
               along <= local.z - drawn.front + spread;
    } else {
        ++tally.lit;
        tally.saved += drawn.back < local.z - slack ? 1u : 0u;
        same = same && words[1] == 0;
    }

    tally.coarser += place.coarser ? 1u : 0u;
    if (!same && tally.wrong++ < MaxReported) {
        printf("    %s light at (%.3f, %.3f, %.3f), level %d, mip %u: state %u, distance %.3f "
               "cm, expected %s, drawn from %.3f to %.3f, compared at %.3f of %.3f\n",
               LightNames[point.light], point.position.x, point.position.y, point.position.z,
               place.map->level, place.mip, words[0], distance, shaded ? "shade" : "light",
               drawn.front, drawn.back, threshold, local.z);
    }
}

void VirtualShadowTestReads::Compare(const VirtualShadowTestStage& stage,
                                     Span<const PolyteShadowSphere> spheres,
                                     Span<const uint32> table) noexcept {
    using namespace virtual_shadow_test_reads;
    const bool read =
        results_.TryResize(usize{PointCount} * ResultWords).IsOk() &&
        renderer_.ReadWords(resultsHandle_, 0, Span<uint32>(results_.Data(), results_.Size()));
    renderer_.Retire(resultsHandle_);
    resultsHandle_ = render::RenderHandle{};
    if (!test_.Check(read, "the shadow reads read back")) {
        return;
    }

    Tally tallies[VirtualShadowTestLightCount];
    for (uint32 index = 0; index < PointCount; ++index) {
        const Point& point = points_[index];
        Tally& tally = tallies[point.light];
        const Place place = FindPlace(stage, point, table);
        if (place.unsure) {
            ++tally.unsure;
            continue;
        }

        ComparePoint(point, place, spheres, &results_[usize{index} * ResultWords], tally);
    }

    for (uint32 light = 0; light < VirtualShadowTestLightCount; ++light) {
        const Tally& tally = tallies[light];
        Tally& total = totals_[light];
        printf("    %s %s: %s light reads: %u shaded, %u lit (%u kept by the slope bias), %u from "
               "coarser pages, %u without a page, %u not compared, wrong %u\n",
               test_.backend, test_.area, LightNames[light], tally.shaded, tally.lit, tally.saved,
               tally.coarser, tally.missing, tally.unsure, tally.wrong);
        (void)test_.Check(tally.wrong == 0, "each shadow read matches the spheres");
        total.missing += tally.missing;
        total.lit += tally.lit;
        total.shaded += tally.shaded;
        total.coarser += tally.coarser;
        total.saved += tally.saved;
    }
}

void VirtualShadowTestReads::CheckTotals(bool checksEveryCase) noexcept {
    // 시험이 빈 채로 통과하지 않는다.
    constexpr uint32 Enough = 200;
    for (uint32 light = 0; light < VirtualShadowTestLightCount; ++light) {
        const Tally& total = totals_[light];
        // 직교 깊이의 반올림(VirtualShadowTestDepthShare)은 texel 하나보다 길다. 방향광에서는
        // 치우침이 막은 자기 그림자를 이 오차와 가려낼 수 없다.
        const bool saves = light == VirtualShadowTestSun || total.saved > Enough;
        // spot의 점은 모두 맵 하나 안에서 고르고, 그 맵의 가장 거친 페이지는 맵 전체다. 그래서 늘
        // 페이지를 찾는다.
        const bool misses = light == VirtualShadowTestSpot || total.missing > Enough;
        (void)test_.Check(total.shaded > Enough && total.lit > Enough,
                          "the shadow reads cover shaded and lit points");
        (void)test_.Check(!checksEveryCase || (saves && misses && total.coarser > Enough),
                          "the shadow reads cover each case");
    }
}

void VirtualShadowTestReads::Close() noexcept {
    if (!pipeline_.IsNull()) {
        renderer_.Device().Retire(pipeline_);
        pipeline_ = graphics::PipelineHandle{};
    }
}

} // namespace sandbox
#endif
