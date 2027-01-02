#include "InstanceRunExpansion.h"
#include "PolyteSceneBench.h"
#include "VirtualShadowCasterBench.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/InstanceVisibility.h>
#include <Renderer/PolyteCullView.h>
#include <Renderer/PolyteVirtualShadowBatch.h>
#include <Renderer/PolyteVirtualShadowView.h>
#include <Renderer/Renderer.h>
#include <Renderer/VirtualShadowCasters.h>
#include <Renderer/VirtualShadowDetail.h>
#include <Renderer/VirtualShadowMapData.h>
#include <Renderer/VirtualShadowScreen.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowProjection.h>
#include <Shared/PolyteCullLayout.h>
#include <Shared/VirtualShadowLayout.h>
#include <Shared/VirtualShadowPageLayout.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 가상 그림자에 Polyte를 그리는 CPU 쪽의 시험이다(Docs/Design/VirtualShadows 5.2절): 물체가 닿는 맵
// 고르기, 맵과 mip을 culling view로 바꾸기, 시전 물체 고르기, 광원을 묶음으로 나누기. GPU가 그린
// 깊이는 Sandbox의 자기 시험이 본다.
using namespace rocks;
using namespace rocks::render;

namespace polyte_virtual_shadow_tests_file {

using polyte_scene_test::PolyteSceneBench;
using renderer_test::DrawMaterialId;
using renderer_test::PlainInstanceFlags;
using test::NFailAllocator;
using virtual_shadow_test::CasterBench;
using virtual_shadow_test::LocalLight;
using virtual_shadow_test::MapBench;
using virtual_shadow_test::SunLight;
using virtual_shadow_test::ThreeLevels;

// 고른 Polyte의 인스턴스를 자리마다 하나씩 편 것이다.
Array<VirtualShadowCaster> PolyteOf(const VirtualShadowCasters& casters,
                                    Allocator& allocator) noexcept {
    Array<VirtualShadowCaster> out(allocator);
    for (const VirtualShadowPolyteChunk& chunk : casters.PolyteChunks()) {
        CHECK(chunk.slots != 0);
        for (uint64 left = chunk.slots; left != 0; left &= left - 1) {
            const uint32 slot =
                static_cast<uint32>(platform::PlatformMath::CountTrailingZeros64(left));
            CHECK(out.TryPushBack(
                VirtualShadowCaster{chunk.firstGpuRow + slot | chunk.flags, chunk.maps}));
        }
    }

    return out;
}

Vec3d PointInCube(RandomStream& random, float half) noexcept {
    return Vec3d(random.NextFloatInRange(-half, half), random.NextFloatInRange(-half, half),
                 random.NextFloatInRange(-half, half));
}

// 점이 맵에 그림자를 드리울 수 있는가다. clip 좌표로 잰다. 방향광은 가까운 면 앞의 것도 그린다.
bool CastsInto(const VirtualShadowMap& map, const Vec3d& point) noexcept {
    const Vec4d clip = VirtualShadowClipOf(map.projection, point);
    if (clip.w <= 0.0 || math::Abs(clip.x) > clip.w || math::Abs(clip.y) > clip.w) {
        return false;
    }

    return map.projection.orthographic ? clip.z >= 0.0
                                       : (point - map.projection.origin).Length() <= map.radius;
}

Vec4d Transformed(const Vec3d& p, const shader::ShaderFloat4x4& matrix) noexcept {
    double out[4] = {};
    const double in[4] = {p.x, p.y, p.z, 1.0};
    for (uint32 column = 0; column < 4; ++column) {
        for (uint32 row = 0; row < 4; ++row) {
            out[column] += in[row] * static_cast<double>(matrix.m[row][column]);
        }
    }

    return Vec4d(out[0], out[1], out[2], out[3]);
}

bool SameClip(const Vec4d& value, const Vec4d& expected) noexcept {
    const double tolerance = 1.0e-4 * math::Max(1.0, math::Abs(expected.w));
    return math::Abs(value.x - expected.x) <= tolerance &&
           math::Abs(value.y - expected.y) <= tolerance &&
           math::Abs(value.z - expected.z) <= tolerance &&
           math::Abs(value.w - expected.w) <= tolerance;
}

// 구 안의 점 하나라도 맵에 그림자를 드리우면 그 맵의 bit가 있다.
TEST(VirtualShadowMapsTouching_NeverMissesACaster) {
    SystemAllocator allocator;
    RandomStream random(17);
    MapBench lights(allocator);
    VirtualShadowMapList spots(allocator);
    spots.Begin(ThreeLevels());
    REQUIRE(spots.AddLocalLight(
        1, LocalLight(RenderLightKind::Spot, Vec3d(1.0e6, 50.0, -70.0), 900.0), 0.0, 10.0));
    REQUIRE(lights.ready && spots.Finish());
    const Span<const VirtualShadowMap> groups[] = {lights.MapsOf(lights.lamp),
                                                   lights.MapsOf(lights.sun), spots.Maps()};
    uint32 casting = 0;
    for (const Span<const VirtualShadowMap>& maps : groups) {
        for (uint32 trial = 0; trial < 1500; ++trial) {
            const Vec3d center = maps[0].projection.origin + PointInCube(random, 2500.0f);
            const double radius = random.NextFloatInRange(0.0f, 700.0f);
            const uint32 touched = VirtualShadowMapsTouching(maps, center, radius);
            uint32 needed = 0;
            for (uint32 sample = 0; sample < 40; ++sample) {
                Vec3d offset = PointInCube(random, 1.0f);
                offset = offset * (radius / math::Max(offset.Length(), 1.0));
                for (usize index = 0; index < maps.Size(); ++index) {
                    needed |= CastsInto(maps[index], center + offset) ? 1u << index : 0u;
                }
            }

            CHECK((needed & ~touched) == 0);
            casting += needed != 0 ? 1 : 0;
        }
    }

    // 견줄 것이 넉넉히 있었다.
    CHECK(casting > 500);
}

// 여유(1 cm)보다 멀리 떨어진 맵은 고르지 않는다. 다 고르면 위의 시험은 늘 통과한다.
TEST(VirtualShadowMapsTouching_LeavesOutFarMaps) {
    SystemAllocator allocator;
    const MapBench lights(allocator);
    REQUIRE(lights.ready);
    const Span<const VirtualShadowMap> lamp = lights.MapsOf(lights.lamp);
    REQUIRE(lamp.Size() == 6);
    uint32 seen = 0;
    for (usize face = 0; face < lamp.Size(); ++face) {
        const VirtualShadowProjection& projection = lamp[face].projection;
        // 면 한가운데의 작은 구는 그 면에만 닿는다.
        CHECK(VirtualShadowMapsTouching(lamp, projection.axisZ * 400.0, 50.0) == 1u << face);
        // 두 면의 경계에서는 둘에 닿고, 구가 경계에서 여유보다 멀어지면 하나다.
        const Vec3d edge = projection.axisZ * 400.0 + projection.axisX * 400.0;
        const uint32 both = VirtualShadowMapsTouching(lamp, edge, 10.0);
        CHECK((both & 1u << face) != 0 && (both & (both - 1)) != 0);
        const Vec3d inward = (projection.axisZ - projection.axisX) * math::Sqrt(0.5);
        CHECK(VirtualShadowMapsTouching(lamp, edge + inward * 11.5, 10.0) == 1u << face);
        // 감쇠 반경 밖이다.
        CHECK(VirtualShadowMapsTouching(lamp, projection.axisZ * 811.5, 10.0) == 0);
        CHECK(VirtualShadowMapsTouching(lamp, projection.axisZ * 809.0, 10.0) == 1u << face);
        seen |= 1u << face;
    }

    CHECK(seen == 0x3fu);

    const Span<const VirtualShadowMap> sun = lights.MapsOf(lights.sun);
    REQUIRE(sun.Size() == 3);
    for (usize index = 0; index < sun.Size(); ++index) {
        const VirtualShadowProjection& projection = sun[index].projection;
        const double half = 1.0 / projection.scale;
        const uint32 bit = 1u << index;
        const auto touches = [&](const Vec3d& offset) noexcept {
            return (VirtualShadowMapsTouching(sun, projection.origin + offset, 10.0) & bit) != 0;
        };
        CHECK(touches(projection.axisX * (half + 9.0)));
        CHECK(!touches(projection.axisX * (half + 11.5)));
        CHECK(!touches(projection.axisY * -(half + 11.5)));
        // 빛이 오는 쪽으로는 끝이 없고, 먼 면 뒤는 뺀다.
        CHECK(touches(projection.axisZ * -(projection.depthRange * 5.0)));
        CHECK(!touches(projection.axisZ * (projection.depthRange + 11.5)));
    }
}

// view의 행렬은 맵의 투영과 같고, 화면은 mip마다 절반이다.
TEST(PolyteVirtualShadowView_MatchesTheMap) {
    SystemAllocator allocator;
    const MapBench lights(allocator, 800.0, 2.0);
    REQUIRE(lights.ready);
    const Vec3d locals[] = {{0.0, 0.0, 300.0}, {120.0, 0.0, 700.0}, {0.0, -250.0, 400.0}};
    const PolyteSettings settings;
    for (uint32 number = 0; number < lights.maps.Maps().Size(); ++number) {
        const VirtualShadowMap& map = lights.maps.Maps()[number];
        const VirtualShadowProjection& projection = map.projection;
        const uint32 mips = PolyteVirtualShadowMips(map);
        CHECK(mips ==
              (map.clipmap ? 1u : virtual_shadow_layout::VirtualShadowMipCount - map.firstMip));
        float firstScale = 0.0f;
        for (uint32 index = 0; index < mips; ++index) {
            const uint32 mip = map.firstMip + index;
            const PolyteCullView view = PolyteVirtualShadowViewOf(map, number, mip, {});
            for (const Vec3d& local : locals) {
                const Vec3d offset = projection.axisX * local.x + projection.axisY * local.y +
                                     projection.axisZ * local.z;
                const Vec4d clip = VirtualShadowClipOf(projection, projection.origin + offset);
                CHECK(SameClip(Transformed(offset, view.current.translatedToClip), clip));
                CHECK(SameClip(Transformed(local, view.current.viewToClip), clip));
            }

            const PolyteCullCamera& camera = view.current;
            const Vec3d position =
                Vec3d(camera.positionHigh.x, camera.positionHigh.y, camera.positionHigh.z) +
                Vec3d(camera.positionLow.x, camera.positionLow.y, camera.positionLow.z);
            CHECK((position - projection.origin).Length() < 1.0e-3);
            const Vec3d forward(view.forward.x, view.forward.y, view.forward.z);
            CHECK((forward - projection.axisZ).Length() < 1.0e-6);
            const int32 side =
                static_cast<int32>(virtual_shadow_layout::VirtualShadowMapTexels >> mip);
            CHECK(camera.viewSize == IntVec2(side, side));
            CHECK(IsOrthographicPolyteCamera(camera) == map.clipmap);
            CHECK(view.nearClip != map.clipmap && !view.occlusion && !view.primary);
            CHECK(view.raster == PolyteRasterMode::Auto && view.cullCameraCount == 0);

            // 셰이더가 보는 행: 맵과 mip, 가까운 면, LOD 배율(mip마다 절반)이다.
            shader::ShaderFloat4 row[polyte_layout::PolyteViewFloat4Count];
            EncodePolyteCullView(view, settings, row);
            CHECK(row[polyte_layout::PolyteViewPreviousCameraLow].w ==
                  static_cast<float>(number * polyte_layout::PolyteViewMapScale + mip));
            const uint32 flags = static_cast<uint32>(row[polyte_layout::PolyteViewForward].w);
            CHECK(((flags & polyte_layout::PolyteViewNoNearClip) != 0) == map.clipmap);
            const float scale = row[polyte_layout::PolyteViewCameraLow].w;
            firstScale = index == 0 ? scale : firstScale;
            CHECK(scale > 0.0f);
            CHECK(math::Abs(scale * static_cast<float>(1u << index) / firstScale - 1.0f) < 1.0e-5f);
        }
    }
}

// 머티리얼이 읽는 view의 축과 변위의 픽셀 수는 맵의 데이터에서
// 얻는다(VirtualShadowMaterialView.rsh). 같은 식을 여기서 풀어, 그리는 view의 축과 배율에 맞는지
// 본다.
TEST(PolyteVirtualShadowView_MaterialViewComesFromTheMap) {
    using namespace virtual_shadow_layout;
    SystemAllocator allocator;
    const MapBench lights(allocator);
    REQUIRE(lights.ready);
    bool sawClipmap = false;
    bool sawPerspective = false;
    for (uint32 number = 0; number < lights.maps.Maps().Size(); ++number) {
        const VirtualShadowMap& map = lights.maps.Maps()[number];
        sawClipmap = sawClipmap || map.clipmap;
        sawPerspective = sawPerspective || !map.clipmap;
        uint32 words[VirtualShadowMapWords] = {};
        EncodeVirtualShadowMap(map, VirtualShadowScreen{Vec3d(100.0, -200.0, 300.0)}, words);
        const auto columnOf = [&words](uint32 column) noexcept {
            const uint32 first = VirtualShadowMapClipRows + column;
            return Vec3d(platform::BitCast<float>(words[first]),
                         platform::BitCast<float>(words[first + 4]),
                         platform::BitCast<float>(words[first + 8]));
        };
        const Vec3d depthW = columnOf(3);
        const Vec3d axisX = columnOf(0) / columnOf(0).Length();
        const Vec3d axisY = columnOf(1) / columnOf(1).Length();
        const Vec3d axisZ =
            depthW.Length() > 0.0 ? depthW : columnOf(2) * (-1.0 / columnOf(2).Length());
        CHECK((axisX - map.projection.axisX).Length() < 1.0e-6);
        CHECK((axisY - map.projection.axisY).Length() < 1.0e-6);
        CHECK((axisZ - map.projection.axisZ).Length() < 1.0e-6);

        const float texelSize = platform::BitCast<float>(words[VirtualShadowMapTexelSize]);
        for (uint32 mip = map.firstMip; mip < map.firstMip + PolyteVirtualShadowMips(map); ++mip) {
            const PolyteCullView view = PolyteVirtualShadowViewOf(map, number, mip, {});
            const double shaderPixels = 1.0 / (static_cast<double>(texelSize) * (1u << mip));
            const double viewPixels = 0.5 * static_cast<double>(view.current.viewToClip.m[1][1]) *
                                      static_cast<double>(view.current.viewSize.y);
            CHECK(math::Abs(shaderPixels / viewPixels - 1.0) < 1.0e-5);
        }
    }

    CHECK(sawClipmap && sawPerspective);
}

// 광원의 view는 맵마다 또렷한 mip부터 이어진다. 후보의 셰이더가 이 차례로 view를 센다.
TEST(PolyteVirtualShadowView_AppendsMapByMap) {
    SystemAllocator allocator;
    const MapBench lights(allocator, 800.0, 3.0);
    REQUIRE(lights.ready);
    Array<RenderViewResult> screens(allocator);
    REQUIRE(screens.TryEmplaceBack(allocator));
    screens[0].view.cameraLocation = Vec3d(30.0, -20.0, 10.0);
    Array<PolyteCullView> views(allocator);
    const uint32 order[] = {lights.sun, lights.lamp};
    for (const uint32 light : order) {
        const uint32 start = static_cast<uint32>(views.Size());
        REQUIRE(AppendPolyteVirtualShadowViews(lights.maps, light, screens.View(), views));
        const uint32 first = lights.maps.FirstMap(light);
        const uint32 count = lights.maps.MapCount(light);
        const uint32 firstMip = lights.maps.Maps()[first].firstMip;
        const uint32 mips = PolyteVirtualShadowMips(lights.maps.Maps()[first]);
        CHECK(PolyteVirtualShadowViewCount(lights.maps, light) == count * mips);
        REQUIRE(views.Size() == start + count * mips);
        for (uint32 map = 0; map < count; ++map) {
            const Vec3d expected =
                screens[0].view.cameraLocation - lights.maps.Maps()[first + map].projection.origin;
            for (uint32 index = 0; index < mips; ++index) {
                const PolyteCullView& view = views[start + map * mips + index];
                CHECK(view.shadowMap == first + map && view.shadowMip == firstMip + index);
                // 그리기 거리는 화면에서 잰다. 자리는 맵의 원점에 상대적이다.
                REQUIRE(view.cullCameraCount == 1);
                const Vec3d camera(view.cullCameras[0].x, view.cullCameras[0].y,
                                   view.cullCameras[0].z);
                CHECK((camera - expected).Length() < 1.0e-2);
            }
        }
    }
}

// 닿는 물체를 Polyte와 보통 메시로 나누고, 후보마다 맵의 bit와 플래그를 준다.
TEST(VirtualShadowCasters_SplitsAndFlags) {
    CasterBench bench;
    PolyteSceneBench& scene = bench.scene;
    REQUIRE(scene.ready && bench.lights.ready);
    REQUIRE(scene.Add(0, DrawMaterialId));
    REQUIRE(scene.Add(1, DrawMaterialId, PlainInstanceFlags | RenderInstanceMovable));
    REQUIRE(scene.Add(2, DrawMaterialId, PlainInstanceFlags, 1));
    REQUIRE(scene.Add(3, DrawMaterialId, PlainInstanceFlags | RenderInstanceCastShadowTwoSided));
    REQUIRE(scene.Add(4, PolyteSceneBench::WorldOffsetId));
    // 원점에서 2000 cm로, 점광원(반경 800)이 닿지 않는다.
    REQUIRE(scene.Add(10, DrawMaterialId) && scene.Apply());
    const uint32 rows[] = {0, 1, 2, 3, 4, 10};
    REQUIRE(bench.Collect(bench.lights.lamp, rows));
    REQUIRE(bench.casters->MeshRows().Size() == 1 && bench.casters->MeshRows()[0].row == 2);
    const Array<VirtualShadowCaster> polyte = PolyteOf(*bench.casters, scene.allocator);
    REQUIRE(polyte.Size() == 4);
    const uint32 expected[] = {0, 1, 3, 4};
    const uint32 flags[] = {polyte_layout::PolyteDrawsStatic, 0u,
                            polyte_layout::PolyteDrawsStatic | polyte_layout::PolyteDrawsTwoSided,
                            polyte_layout::PolyteAlwaysVisible | polyte_layout::PolyteDeforms};
    for (usize index = 0; index < polyte.Size(); ++index) {
        const uint32 row = expected[index];
        CHECK(polyte[index].row ==
              (scene.gpu.GpuRowOf(row) | flags[index] | polyte_layout::PolyteDrawsShadow));
        CHECK(polyte[index].maps == bench.BoundsMaps(bench.lights.lamp, row));
        CHECK(polyte[index].maps != 0);
    }

    // 원점의 물체는 여섯 면에 닿고, 떨어진 물체는 그렇지 않다.
    CHECK(polyte[0].maps == 0x3fu && polyte[3].maps != 0x3fu);

    // 다음 광원의 결과가 앞의 것을 대신한다.
    const uint32 one[] = {10};
    REQUIRE(bench.Collect(bench.lights.sun, one));
    CHECK(bench.casters->MeshRows().IsEmpty());
    const uint32 sunMaps = bench.BoundsMaps(bench.lights.sun, 10);
    CHECK(bench.casters->PolyteChunks().Size() == (sunMaps != 0 ? 1u : 0u));
    REQUIRE(bench.Collect(bench.lights.lamp, one));
    CHECK(bench.casters->PolyteChunks().IsEmpty());
}

// 제외 플래그, 구운 물체, 굽지 않은 물체, 그리기 거리의 규칙이다.
TEST(VirtualShadowCasters_AppliesTheRules) {
    CasterBench bench;
    PolyteSceneBench& scene = bench.scene;
    REQUIRE(scene.ready && bench.lights.ready);
    REQUIRE(scene.Add(0, DrawMaterialId));
    REQUIRE(scene.Add(1, DrawMaterialId, PlainInstanceFlags | RenderInstanceBakedOccluder, 1));
    REQUIRE(scene.Add(2, DrawMaterialId, PlainInstanceFlags | RenderInstanceNoMainPass));
    REQUIRE(scene.Add(3, DrawMaterialId, PlainInstanceFlags | RenderInstanceCastsStaticShadow));
    const RenderMaterialId material = DrawMaterialId;
    RenderInstanceAdd near = renderer_test::InstanceAddOf(4, renderer_test::TranslationOf(400.0));
    near.desc.sectionMaterials = Span<const RenderMaterialId>(&material, 1);
    near.desc.maxDrawDistance = 1000.0;
    SceneChangeList changes;
    changes.adds = Span<const RenderInstanceAdd>(&near, 1);
    REQUIRE(scene.Apply(changes) && scene.Apply());
    const uint32 rows[] = {0, 1, 2, 3, 4};
    // 그린 행의 bit다.
    const auto drawn = [&](const VirtualShadowCasterRules& rules) noexcept {
        if (!bench.Collect(bench.lights.lamp, rows, rules)) {
            return 1u << 31;
        }

        uint32 bits = 0;
        for (const VirtualShadowMeshRow& row : bench.casters->MeshRows()) {
            bits |= 1u << row.row;
        }

        const Array<VirtualShadowCaster> polyte = PolyteOf(*bench.casters, scene.allocator);
        for (const VirtualShadowCaster& caster : polyte) {
            for (const uint32 row : rows) {
                const uint32 gpuRow = caster.row & polyte_layout::PolyteRowMask;
                bits |= gpuRow == scene.gpu.GpuRowOf(row) ? 1u << row : 0u;
            }
        }

        return bits;
    };
    CHECK(drawn({}) == 0b11111u);
    VirtualShadowCasterRules rules;
    rules.excludedFlags = RenderInstanceNoMainPass;
    CHECK(drawn(rules) == 0b11011u);
    rules = {};
    rules.casters = ShadowCasterSet::Baked;
    CHECK(drawn(rules) == 0b00010u);
    rules.casters = ShadowCasterSet::Unbaked;
    CHECK(drawn(rules) == 0b11101u);
    rules = {};
    rules.unbuilt = UnbuiltCasterRule::SkipStatic;
    CHECK(drawn(rules) == 0b10111u);

    Array<RenderViewResult> screens(scene.allocator);
    REQUIRE(screens.TryEmplaceBack(scene.allocator) && screens.TryEmplaceBack(scene.allocator));
    screens[0].view.cameraLocation = Vec3d(400.0, 5000.0, 0.0);
    screens[1].view.cameraLocation = Vec3d(400.0, 500.0, 0.0);
    rules = {};
    rules.distanceViews = screens.View().Slice(0, 1);
    CHECK(drawn(rules) == 0b01111u);
    // 한 화면이라도 거리 안이면 그린다.
    rules.distanceViews = screens.View();
    CHECK(drawn(rules) == 0b11111u);
}

// WPO가 거리로 꺼지는 물체는 맵마다 층이 다르다. 끄는 거리가 2^ceil(단계 - 3 - 치우침)보다 작은
// 단계에서만 움직이지 않는 물체이고, 그 밖의 맵에서는 늘 변하는 물체다.
TEST(VirtualShadowCasters_WorldOffsetsStopPerLevel) {
    using namespace polyte_layout;
    CasterBench bench;
    PolyteSceneBench& scene = bench.scene;
    REQUIRE(scene.ready && bench.lights.ready);
    const RenderMaterialId material = PolyteSceneBench::WorldOffsetId;
    RenderInstanceAdd add = renderer_test::InstanceAddOf(0, renderer_test::TranslationOf(100.0));
    add.desc.sectionMaterials = Span<const RenderMaterialId>(&material, 1);
    SceneChangeList changes;
    changes.adds = Span<const RenderInstanceAdd>(&add, 1);
    const uint32 rows[] = {0};
    const uint32 both = PolyteAlwaysVisible | PolyteDrawsStatic | PolyteDeforms;
    // 단계 8–10에서 문턱이 32, 64, 128 cm다. 문턱과 같으면 끄지 않는다.
    const double distances[] = {20.0, 32.0, 33.0, 64.0, 100.0, 128.0, 5000.0};
    const double biases[] = {0.0, 0.4, 1.0, 1.5, 4.0};
    uint32 stopped = 0;
    uint32 waving = 0;
    for (const double distance : distances) {
        add.desc.worldPositionOffsetDisableDistance = distance;
        ++add.id.slot.generation;
        REQUIRE(scene.Apply(changes));
        REQUIRE(bench.Collect(bench.lights.sun, rows));
        const Array<VirtualShadowCaster> polyte = PolyteOf(*bench.casters, scene.allocator);
        REQUIRE(polyte.Size() == 1);
        const uint32 row = polyte[0].row;
        const uint32 plain = row & (PolyteRowMask | PolyteDrawsShadow);
        CHECK((plain & PolyteDrawsShadow) != 0 && row == (plain | both | PolyteOffsetByDistance));
        const float squared = static_cast<float>(scene.scene.WorldOffsetDisableDistanceSquared(0));
        for (const double bias : biases) {
            bench.lights.maps.SetWorldOffsetShift(bench.lights.sun,
                                                  VirtualShadowWorldOffsetShift(bias, 3));
            for (const VirtualShadowMap& map : bench.lights.MapsOf(bench.lights.sun)) {
                const int32 power = math::CeilToInt32(map.level - 3.0 - bias);
                const bool stops =
                    distance < platform::PlatformMath::Pow(2.0, static_cast<double>(power));
                const uint32 expected = plain | (stops ? uint32{PolyteDrawsStatic}
                                                       : PolyteAlwaysVisible | PolyteDeforms);
                CHECK(VirtualShadowRowInMap(row, squared, map) == expected);
                stopped += stops ? 1u : 0u;
                waving += stops ? 0u : 1u;
                // 이런 물체가 아니면 그대로다.
                CHECK(VirtualShadowRowInMap(plain | PolyteDeforms, squared, map) ==
                      (plain | PolyteDeforms));
            }
        }

        // 지역 광원은 카메라까지의 거리로 끄므로 늘 동적이다.
        for (const VirtualShadowMap& map : bench.lights.MapsOf(bench.lights.lamp)) {
            CHECK(VirtualShadowRowInMap(row, squared, map) ==
                  (plain | PolyteAlwaysVisible | PolyteDeforms));
        }

        const RenderInstanceId id = add.id;
        SceneChangeList removes;
        removes.removes = Span<const RenderInstanceId>(&id, 1);
        REQUIRE(scene.Apply(removes));
    }

    CHECK(stopped > 10 && waving > 10);
}

// 묶음은 chunk마다 닿는 맵을 고른다. 인스턴스를 하나씩 판정해 닿는 맵은 빠지지 않는다.
TEST(VirtualShadowCasters_GroupsSelectChunks) {
    constexpr uint32 Slots = 400;
    CasterBench bench;
    PolyteSceneBench& scene = bench.scene;
    REQUIRE(scene.ready && bench.lights.ready);
    REQUIRE(scene.AddGroup(0, DrawMaterialId, Slots, 20.0));
    REQUIRE(scene.Add(1, DrawMaterialId) && scene.Apply() && scene.Apply());
    const uint32 rows[] = {0, 1};
    const double radius = scene.scene.WorldBounds(1).sphereRadius;
    const uint32 lights[] = {bench.lights.lamp, bench.lights.sun};
    for (const uint32 light : lights) {
        REQUIRE(bench.Collect(light, rows));
        const Span<const VirtualShadowMap> maps = bench.lights.MapsOf(light);
        Array<uint32> found(scene.allocator);
        REQUIRE(found.TryResize(Slots));
        uint32 instances = 0;
        uint32 previousRow = 0;
        // chunk마다 하나다. 인스턴스마다 적지 않는다.
        CHECK(bench.casters->PolyteChunks().Size() <= Slots / InstanceChunkSlots + 2);
        const Array<VirtualShadowCaster> polyte = PolyteOf(*bench.casters, scene.allocator);
        for (const VirtualShadowCaster& caster : polyte) {
            const uint32 row = caster.row & polyte_layout::PolyteRowMask;
            CHECK((caster.row & polyte_layout::PolyteDrawsStatic) != 0 && caster.maps != 0);
            if (row == scene.gpu.GpuRowOf(1)) {
                continue;
            }

            REQUIRE(row >= scene.SlotRow(0, 0) && row < scene.SlotRow(0, 0) + Slots);
            CHECK(instances == 0 || row > previousRow);
            previousRow = row;
            found[row - scene.SlotRow(0, 0)] = caster.maps;
            ++instances;
        }

        for (uint32 slot = 0; slot < Slots; ++slot) {
            const uint32 needed =
                VirtualShadowMapsTouching(maps, Vec3d(20.0 * slot, 0.0, 0.0), radius - 1.0);
            CHECK((needed & ~found[slot]) == 0);
            // 같은 chunk의 인스턴스는 같은 답이다.
            CHECK(found[slot] == found[slot / InstanceChunkSlots * InstanceChunkSlots]);
        }

        if (light == bench.lights.lamp) {
            // 점광원의 반경 밖(8000 cm까지 이어진다)의 chunk는 뺀다.
            CHECK(instances >= InstanceChunkSlots && instances < Slots / 2);
            CHECK(found[Slots - 1] == 0 && found[0] == 0x3fu);
        }
    }
}

// 구멍이 있는 묶음과 뒤집힌 자리와 낱개 물체가 섞여도, 구간을 펴면 장면의 인스턴스를 하나씩 돈 것과
// 차례까지 같다.
TEST(VirtualShadowCasters_RunsMatchTheInstances) {
    constexpr uint32 Slots = 300;
    CasterBench bench(GpuSceneGrowthRows, 9000.0);
    PolyteSceneBench& scene = bench.scene;
    REQUIRE(scene.ready && bench.lights.ready);
    REQUIRE(scene.Add(0, DrawMaterialId, PlainInstanceFlags | RenderInstanceMovable));
    REQUIRE(scene.AddGroup(1, DrawMaterialId, Slots, 20.0) && scene.Add(2, DrawMaterialId));
    renderer_test::GroupUpdate holes(scene.allocator, renderer_test::GroupId(1),
                                     renderer_test::GroupValues(Slots));
    RandomStream random(2027);
    Array<bool> occupied(scene.allocator);
    REQUIRE(occupied.TryResize(Slots));
    for (uint32 slot = 0; slot < Slots; ++slot) {
        // 둘째 chunk는 비우고, 셋째는 모두 채우고, 나머지는 드문드문 비운다.
        const uint32 chunk = slot / InstanceChunkSlots;
        occupied[slot] = chunk == 2 || (chunk != 1 && random.NextUInt32() % 4 != 0);
        if (!occupied[slot]) {
            renderer_test::GroupUpdate::Push(holes.emptied, slot);
        } else if (slot % 5 == 0) {
            render::RenderInstanceMatrix local = renderer_test::GroupLocalAt(20.0 * slot, 0.0, 0.0);
            local.columns[0][0] = -local.columns[0][0];
            holes.Spawn(slot, local);
        }
    }

    REQUIRE(scene.Apply(renderer_test::GroupChanges(holes.View())) && scene.Apply());
    const uint32 rows[] = {0, 1, 2};
    const uint32 still = polyte_layout::PolyteDrawsShadow | polyte_layout::PolyteDrawsStatic;
    Array<instance_run_test::Drawn> expected(scene.allocator);
    const auto add = [&](uint32 gpuRow, uint32 flags) noexcept {
        return expected.TryPushBack(instance_run_test::Drawn{gpuRow, flags, 0}).IsOk();
    };
    REQUIRE(add(scene.gpu.GpuRowOf(0), polyte_layout::PolyteDrawsShadow));
    for (uint32 slot = 0; slot < Slots; ++slot) {
        REQUIRE(!occupied[slot] || add(scene.SlotRow(1, slot), still));
    }

    REQUIRE(add(scene.gpu.GpuRowOf(2), still));
    REQUIRE(bench.Collect(bench.lights.lamp, rows));
    const VirtualShadowCasterTally tally = bench.casters->Tally();
    CHECK(tally.moving == 1 && tally.still == expected.Size() - 1);
    CHECK(tally.deforming == 0 && tally.offsetByDistance == 0);

    PolyteVirtualShadowLight light;
    light.light = bench.lights.lamp;
    light.chunks = bench.casters->PolyteChunks();
    PolyteVirtualShadowBatch batch(scene.allocator);
    usize next = 0;
    REQUIRE(batch.Build(bench.lights.maps, Span<const PolyteVirtualShadowLight>(&light, 1), next));
    Array<instance_run_test::Drawn> found(scene.allocator);
    REQUIRE(instance_run_test::Expand(batch.RunBatches(), batch.Runs(), found));
    REQUIRE(found.Size() == expected.Size());
    for (usize index = 0; index < found.Size(); ++index) {
        CHECK(found[index].row == expected[index].row);
        CHECK(PolyteMapRun::Flags(found[index].payload) == expected[index].payload);
        CHECK(PolyteMapRun::FirstView(found[index].payload) == 0);
        CHECK(found[index].mask != 0);
    }

    // 인스턴스마다 적으면 구간의 수가 인스턴스의 수와 같다.
    CHECK(batch.Runs().Size() < expected.Size() / 2);
}

// GPU 행을 아직 다 받지 못한 물체는 정적 층에 담지 않는다. 담으면 빠진 채로 캐시에 남는다.
TEST(VirtualShadowCasters_WaitingRowsAreNotStatic) {
    CasterBench bench(128);
    PolyteSceneBench& scene = bench.scene;
    REQUIRE(scene.ready && bench.lights.ready && scene.AddGroup(0, DrawMaterialId, 8, 20.0));
    const uint32 rows[] = {0};
    // 후보가 모두 정적(1)인가, 모두 아닌가(0)다. 섞였거나 수가 틀리면 2다.
    const auto stillness = [&]() noexcept {
        if (!bench.Collect(bench.lights.lamp, rows)) {
            return 2u;
        }

        const Array<VirtualShadowCaster> polyte = PolyteOf(*bench.casters, scene.allocator);
        if (polyte.Size() != 8) {
            return 2u;
        }

        uint32 still = 0;
        for (const VirtualShadowCaster& caster : polyte) {
            still += (caster.row & polyte_layout::PolyteDrawsStatic) != 0 ? 1u : 0u;
        }

        return still == 8 ? 1u : (still == 0 ? 0u : 2u);
    };
    REQUIRE(scene.Apply());
    REQUIRE(stillness() == 1 && bench.source->HasAllGpuRows(0));

    // 자라는 묶음은 버퍼가 늘 때까지 가진 행만 그린다.
    renderer_test::GroupUpdate grow(scene.allocator, renderer_test::GroupId(0),
                                    renderer_test::GroupValues(500));
    grow.Spawn(499, renderer_test::GroupLocalAt(9.0e5, 0.0, 0.0));
    REQUIRE(scene.Apply(renderer_test::GroupChanges(grow.View())));
    REQUIRE(stillness() == 0);
    CHECK(!bench.source->HasAllGpuRows(0));
    REQUIRE(scene.Apply());
    CHECK(stillness() == 1);
}

// view 번호가 모자라면 광원의 경계에서 나눈다. 후보는 빠지거나 겹치지 않는다.
TEST(PolyteVirtualShadowBatch_SplitsAtLights) {
    constexpr uint32 Lights = 220;
    SystemAllocator allocator;
    VirtualShadowMapList maps(allocator);
    maps.Begin(ThreeLevels());
    for (uint32 index = 0; index < Lights; ++index) {
        REQUIRE(maps.AddLocalLight(
            index, LocalLight(RenderLightKind::Point, Vec3d(100.0 * index, 0.0, 0.0), 800.0), 0.0,
            10.0 + index));
    }

    REQUIRE(maps.Finish());
    const uint32 flags = polyte_layout::PolyteDrawsStatic | polyte_layout::PolyteAlwaysVisible;
    const VirtualShadowPolyteChunk chunks[] = {{7, 0, 0x3fu, 1}, {64, flags, 4u, 0b1101}};
    const instance_run_test::Drawn instances[] = {
        {7, 0, 0x3fu}, {64, flags, 4u}, {66, flags, 4u}, {67, flags, 4u}};
    Array<PolyteVirtualShadowLight> lights(allocator);
    uint32 total = 0;
    for (uint32 index = 0; index < Lights; ++index) {
        PolyteVirtualShadowLight light;
        light.light = index;
        // 다섯마다 하나는 그릴 것이 없다.
        light.chunks = index % 5 == 0 ? Span<const VirtualShadowPolyteChunk>()
                                      : Span<const VirtualShadowPolyteChunk>(chunks);
        total += index % 5 == 0 ? 0u : PolyteVirtualShadowViewCount(maps, index);
        REQUIRE(lights.TryPushBack(light));
    }

    REQUIRE(total > polyte_layout::PolyteMaxCullViews);
    PolyteVirtualShadowBatch batch(allocator);
    uint32 batches = 0;
    uint32 views = 0;
    usize drawn = 0;
    Array<instance_run_test::Drawn> found(allocator);
    for (usize next = 0; next < lights.Size(); ++batches) {
        const usize start = next;
        REQUIRE(batch.Build(maps, lights.View(), next) && next > start);
        REQUIRE(batch.Views().Size() <= polyte_layout::PolyteMaxCullViews);
        views += static_cast<uint32>(batch.Views().Size());
        found.Clear();
        REQUIRE(instance_run_test::Expand(batch.RunBatches(), batch.Runs(), found));
        usize candidate = 0;
        for (usize index = start; index < next; ++index) {
            for (const instance_run_test::Drawn& wanted : instances) {
                if (lights[index].chunks.IsEmpty()) {
                    break;
                }

                REQUIRE(candidate < found.Size());
                const instance_run_test::Drawn& entry = found[candidate++];
                CHECK(entry.row == wanted.row && entry.mask == wanted.mask);
                // 이 시험의 payload 자리에는 플래그를 적어 두었다.
                CHECK(PolyteMapRun::Flags(entry.payload) == wanted.payload);
                const uint32 firstView = PolyteMapRun::FirstView(entry.payload);
                REQUIRE(firstView < batch.Views().Size());
                const PolyteCullView& view = batch.Views()[firstView];
                CHECK(view.shadowMap == maps.FirstMap(lights[index].light));
                CHECK(view.shadowMip == maps.Maps()[view.shadowMap].firstMip);
            }
        }

        CHECK(candidate == found.Size());
        drawn += candidate;
        // 다음 광원이 들어갈 자리가 있었다면 나누지 않았다.
        CHECK(next == lights.Size() ||
              batch.Views().Size() + PolyteVirtualShadowViewCount(maps, lights[next].light) >
                  polyte_layout::PolyteMaxCullViews);
    }

    CHECK(batches ==
              (total + polyte_layout::PolyteMaxCullViews - 1) / polyte_layout::PolyteMaxCullViews ||
          batches > 1);
    CHECK(views == total && drawn == Lights / 5 * 4 * 4);
    // 모두 비었으면 빈 묶음 하나로 끝난다.
    PolyteVirtualShadowLight empty;
    usize next = 0;
    REQUIRE(batch.Build(maps, Span<const PolyteVirtualShadowLight>(&empty, 1), next));
    CHECK(next == 1 && batch.Views().IsEmpty() && batch.IsEmpty());
}

// 어느 할당이 실패해도 OutOfMemory로 끝나고 목록이 비며, 다음 호출은 온전하다.
TEST(VirtualShadowCasters_SurvivesFailedAllocations) {
    CasterBench bench;
    PolyteSceneBench& scene = bench.scene;
    REQUIRE(scene.ready && bench.lights.ready);
    REQUIRE(scene.AddGroup(0, DrawMaterialId, 130, 20.0));
    REQUIRE(scene.Add(1, DrawMaterialId) && scene.Add(2, DrawMaterialId, PlainInstanceFlags, 1));
    REQUIRE(scene.Apply() && scene.Apply());
    const uint32 rows[] = {0, 1, 2};
    REQUIRE(bench.Collect(bench.lights.lamp, rows));
    const usize expected = bench.casters->PolyteChunks().Size();
    REQUIRE(expected > 1);
    NFailAllocator allocator(scene.allocator);
    bool finished = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; attempt < 200 && !finished; ++attempt) {
        VirtualShadowCasters casters(allocator, scene.scene, *bench.source, bench.state);
        PolyteVirtualShadowBatch batch(allocator);
        const auto run = [&]() noexcept -> Result<void> {
            if (auto done = casters.Collect(bench.lights.MapsOf(bench.lights.lamp), {}, rows,
                                            bench.scheduler);
                !done) {
                return done;
            }

            PolyteVirtualShadowLight light;
            light.light = bench.lights.lamp;
            light.chunks = casters.PolyteChunks();
            usize next = 0;
            return batch.Build(bench.lights.maps, Span<const PolyteVirtualShadowLight>(&light, 1),
                               next);
        };
        allocator.FailOnAttempt(attempt);
        const Result<void> status = run();
        allocator.DisableFailure();
        finished = status.IsOk();
        failures += finished ? 0 : 1;
        CHECK(finished || status.Error() == ErrorCode::OutOfMemory);
        CHECK(finished || casters.PolyteChunks().Size() == expected ||
              (casters.PolyteChunks().IsEmpty() && casters.MeshRows().IsEmpty()));
        REQUIRE(run());
        CHECK(casters.PolyteChunks().Size() == expected && casters.MeshRows().Size() == 1);
        Array<instance_run_test::Drawn> found(scene.allocator);
        REQUIRE(instance_run_test::Expand(batch.RunBatches(), batch.Runs(), found));
        CHECK(found.Size() == PolyteOf(casters, scene.allocator).Size());
    }

    CHECK(finished && failures >= 5);
}

} // namespace polyte_virtual_shadow_tests_file
