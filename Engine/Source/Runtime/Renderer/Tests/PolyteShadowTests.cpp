#include "PolyteSceneBench.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector4.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/PolyteShadowView.h>
#include <Renderer/Renderer.h>
#include <Renderer/ShadowCasterLists.h>
#include <Renderer/ShadowSetup.h>
#include <Renderer/VisibleInstances.h>
#include <Shared/PolyteCullLayout.h>
#include <TestSupport/Test.h>

// Polyte 그림자의 CPU 쪽 시험이다: 그림자 view를 culling view로 바꾸기와, 시전 물체를 보통 메시와
// Polyte로 나누기(Docs/Design/Polyte 5.8.2절).
using namespace rocks;
using namespace rocks::render;

namespace polyte_shadow_tests_file {

using polyte_scene_test::PolyteSceneBench;
using renderer_test::DrawMaterialId;
using renderer_test::InstanceId;
using renderer_test::PlainInstanceFlags;

constexpr uint32 ShadowInner = 504;

RenderLightDesc LocalShadowLight(RenderLightKind kind) noexcept {
    RenderLightDesc light;
    light.kind = kind;
    light.position = Vec3d(500.0, 200.0, 300.0);
    light.direction = Vec3d(0.0, 0.0, 1.0);
    light.tangent = Vec3d(1.0, 0.0, 0.0);
    light.attenuationRadius = 1500.0;
    light.castShadows = true;
    if (kind == RenderLightKind::Spot) {
        light.cosOuterCone = 0.8f;
        light.invCosConeDifference = 10.0f;
    }

    return light;
}

ShadowViewSetup CascadeSetup() noexcept {
    RenderLightDesc sun;
    sun.kind = RenderLightKind::Directional;
    sun.direction = Vec3d(-0.4, 0.2, 0.8).TryNormalize().Value();
    const Vec3d up(0.0, 0.0, 1.0);
    sun.tangent = (up - sun.direction * Dot(up, sun.direction)).TryNormalize().Value();
    sun.castShadows = true;
    CsmCascade cascade;
    cascade.center = Vec3d(1.0e6, -400.0, 50.0);
    cascade.radius = 800.0;
    return MakeCascadeShadow(sun, 0, 0, 0, cascade, ShadowSettings());
}

Vector4<double> Transformed(const Vec3d& p, const shader::ShaderFloat4x4& matrix) noexcept {
    double out[4] = {};
    const double in[4] = {p.x, p.y, p.z, 1.0};
    for (uint32 column = 0; column < 4; ++column) {
        for (uint32 row = 0; row < 4; ++row) {
            out[column] += in[row] * static_cast<double>(matrix.m[row][column]);
        }
    }

    return Vector4<double>(out[0], out[1], out[2], out[3]);
}

bool SameClip(const Vector4<double>& value, const Vector4<double>& shadow) noexcept {
    const double tolerance = 1.0e-4 * math::Max(1.0, math::Abs(shadow.w));
    return math::Abs(value.x - shadow.x) <= tolerance &&
           math::Abs(value.y - shadow.y) <= tolerance &&
           math::Abs(value.z - (shadow.w - shadow.z)) <= tolerance &&
           math::Abs(value.w - shadow.w) <= tolerance;
}

// 두 행렬이 그림자 clip과 같은 화면 자리를 내고 깊이만 뒤집는다.
void CheckView(const ShadowViewSetup& setup) {
    const PolyteCullView view = PolyteShadowViewOf(setup, {});
    const Vec3d camera =
        Vec3d(view.current.positionHigh.x, view.current.positionHigh.y,
              view.current.positionHigh.z) +
        Vec3d(view.current.positionLow.x, view.current.positionLow.y, view.current.positionLow.z);
    CHECK((camera - setup.origin).Length() < 1.0e-3);
    const Vec3d locals[] = {{0.0, 0.0, 300.0}, {120.0, 0.0, 700.0}, {0.0, -250.0, 40.0}};
    for (const Vec3d& local : locals) {
        const Vec3d offset = setup.axisX * local.x + setup.axisY * local.y + setup.axisZ * local.z;
        const Vector4<double> shadow = ShadowClipOf(setup, setup.origin + offset);
        CHECK(SameClip(Transformed(offset, view.current.translatedToClip), shadow));
        CHECK(SameClip(Transformed(local, view.current.viewToClip), shadow));
    }

    const Vec3d forward(view.forward.x, view.forward.y, view.forward.z);
    CHECK((forward - setup.axisZ).Length() < 1.0e-6);
    CHECK(view.current.viewSize == IntVec2(static_cast<int32>(setup.tileResolution),
                                           static_cast<int32>(setup.tileResolution)));
    CHECK(view.raster == PolyteRasterMode::Hardware && !view.occlusion);
}

// 장면 하나의 시전 물체를 나눈다.
struct CasterBench {
    CasterBench()
        : shadows(scene.allocator), chunks(scene.allocator), movingChunks(scene.allocator) {
    }

    // rows를 차례로 넣는다.
    bool Split(Span<const uint32> rows, bool split, bool usePolyte = true) {
        const PolyteRowSource source(scene.scene, scene.gpu, scene.meshes, scene.polyte);
        ShadowCasterLists lists(scene.allocator, scene.scene, source);
        range = ShadowViewBatches();
        shadows.staticCasters.Clear();
        meshes[0].Clear();
        meshes[1].Clear();
        if (!lists.Begin(split, usePolyte)) {
            return false;
        }

        for (const uint32 row : rows) {
            if (!lists.Add(row, shadows.staticCasters)) {
                return false;
            }
        }

        return meshes[0].TryAppend(lists.Meshes(false)).IsOk() &&
               meshes[1].TryAppend(lists.Meshes(true)).IsOk() &&
               lists.AppendPolyte(chunks, movingChunks, shadows, range).IsOk();
    }

    // PolyteDrawsShadow를 뺀 값이다. 모든 후보가 그 bit를 가져야 하므로 없으면 맞는 행이 없는
    // 값이다.
    uint32 Caster(uint32 index) const noexcept {
        const uint32 caster = shadows.polyteCasters[range.polyteOffset + index];
        return (caster & polyte_layout::PolyteDrawsShadow) != 0
                   ? caster & ~polyte_layout::PolyteDrawsShadow
                   : ~0u;
    }

    uint32 GpuRow(uint32 row) const noexcept {
        return scene.gpu.GpuRowOf(row);
    }

    PolyteSceneBench scene;
    ShadowFrame shadows;
    ShadowViewBatches range;
    // 정적 몫(나누지 않으면 모두)과 움직임 몫의 묶음에서 그리는 chunk다. 비었으면 모두다.
    VisibleInstances chunks;
    VisibleInstances movingChunks;
    // 정적 몫과 움직임 몫이다.
    Array<uint32> meshes[2] = {Array<uint32>(scene.allocator), Array<uint32>(scene.allocator)};
};

TEST(PolyteShadowView_LocalLightsKeepTheNearPlane) {
    const ShadowSettings settings;
    const ShadowViewSetup spot =
        MakeSpotShadow(LocalShadowLight(RenderLightKind::Spot), 0, ShadowInner, 1.0f, settings);
    CheckView(spot);
    const PolyteCullView view = PolyteShadowViewOf(spot, {});
    CHECK(view.nearClip && view.nearPlane == static_cast<float>(spot.nearZ));
    for (uint32 face = 0; face < ShadowPointFaceCount; ++face) {
        CheckView(MakePointFaceShadow(LocalShadowLight(RenderLightKind::Point), 0, face,
                                      ShadowInner, 1.0f, settings));
    }
}

// 방향광은 가까운 평면 앞의 물체도 그린다. 원점이 멀어도 자리를 잃지 않는다.
TEST(PolyteShadowView_DirectionalHasNoNearPlane) {
    const ShadowViewSetup setup = CascadeSetup();
    CheckView(setup);
    CHECK(!PolyteShadowViewOf(setup, {}).nearClip);
}

// 인스턴스의 거리는 그림자를 보는 화면에서 잰다. 위치는 그림자의 원점에 상대적이다.
TEST(PolyteShadowView_MeasuresFromTheScreens) {
    const ShadowViewSetup setup = CascadeSetup();
    SystemAllocator allocator;
    Array<RenderViewResult> views(allocator);
    for (uint32 index = 0; index < 2; ++index) {
        REQUIRE(views.TryEmplaceBack(allocator));
        views[index].view.cameraLocation = setup.origin + Vec3d(100.0 + index, 20.0, -5.0);
    }

    const PolyteCullView view = PolyteShadowViewOf(setup, views.View());
    REQUIRE(view.cullCameraCount == 2);
    CHECK(math::Abs(view.cullCameras[0].x - 100.0f) < 1.0e-3f);
    CHECK(math::Abs(view.cullCameras[1].x - 101.0f) < 1.0e-3f);
    CHECK(math::Abs(view.cullCameras[1].z + 5.0f) < 1.0e-3f);
    CHECK(PolyteShadowViewOf(setup, {}).cullCameraCount == 0);
}

TEST(PolyteShadowSettings_BiasScalesTheAllowedError) {
    PolyteSettings settings;
    settings.maxPixelsPerEdge = 1.5f;
    ShadowSettings shadows;
    shadows.polyteLodBias = 0.0f;
    CHECK(PolyteShadowSettingsOf(settings, shadows).maxPixelsPerEdge == 1.5f);
    shadows.polyteLodBias = 2.0f;
    CHECK(math::Abs(PolyteShadowSettingsOf(settings, shadows).maxPixelsPerEdge - 6.0f) < 1.0e-4f);
    shadows.polyteLodBias = -1.0f;
    CHECK(math::Abs(PolyteShadowSettingsOf(settings, shadows).maxPixelsPerEdge - 0.75f) < 1.0e-4f);
}

// 정적 몫이 앞이고, 움직이는 물체는 서명에 들지 않는다. 번호는 GPU Scene 행이다.
TEST(ShadowCasterLists_SplitsMeshesAndMovers) {
    CasterBench bench;
    PolyteSceneBench& scene = bench.scene;
    constexpr uint32 Movable = PlainInstanceFlags | RenderInstanceMovable;
    REQUIRE(scene.ready && scene.Add(0, DrawMaterialId, Movable));
    REQUIRE(scene.Add(1, DrawMaterialId, PlainInstanceFlags, 1));
    REQUIRE(scene.Add(2, DrawMaterialId, Movable, 1));
    REQUIRE(scene.Add(3, PolyteSceneBench::MaskedId));
    REQUIRE(scene.Add(4, PolyteSceneBench::TwoSidedId, Movable));
    REQUIRE(scene.Apply());
    const uint32 rows[] = {0, 1, 2, 3, 4};
    REQUIRE(bench.Split(rows, true));
    REQUIRE(bench.meshes[0].Size() == 1 && bench.meshes[1].Size() == 1);
    CHECK(bench.meshes[0][0] == 1 && bench.meshes[1][0] == 2);
    REQUIRE(bench.range.polyteCount == 3 && bench.range.polyteStaticCount == 1);
    CHECK(bench.Caster(0) == bench.GpuRow(3) && bench.Caster(1) == bench.GpuRow(0));
    CHECK(bench.Caster(2) == bench.GpuRow(4));
    CHECK(bench.range.polyteBinCount == 3);
    const Array<ShadowStaticCaster>& casters = bench.shadows.staticCasters;
    REQUIRE(casters.Size() == 2);
    CHECK(casters[0].row == 1 && casters[0].polyteRevision == 0);
    CHECK(casters[1].row == 3 && casters[1].polyteRevision != 0);

    // 나누지 않는 view는 순서대로 한 몫이고 서명이 없다. 앞 view의 범위 뒤에 붙는다.
    REQUIRE(bench.Split(rows, false));
    CHECK(bench.range.polyteOffset == 3 && bench.range.polyteBinOffset == 3);
    REQUIRE(bench.range.polyteCount == 3 && bench.range.polyteStaticCount == 0);
    CHECK(bench.Caster(0) == bench.GpuRow(0) && bench.Caster(1) == bench.GpuRow(3));
    CHECK(bench.meshes[0].Size() == 2 && bench.meshes[1].IsEmpty());
    CHECK(bench.shadows.staticCasters.IsEmpty());
}

// 스플라인 메시도 Polyte로 그린다. 움직이지 않으면 정적 몫이고, 곡선이 바뀌면 다시 그린다.
TEST(ShadowCasterLists_SplineMeshesArePolyte) {
    CasterBench bench;
    PolyteSceneBench& scene = bench.scene;
    REQUIRE(scene.ready && scene.AddSpline(0, DrawMaterialId));
    REQUIRE(scene.AddSpline(1, DrawMaterialId, PlainInstanceFlags | RenderInstanceMovable));
    REQUIRE(scene.Add(2, DrawMaterialId) && scene.Apply());
    const uint32 rows[] = {0, 1, 2};
    REQUIRE(bench.Split(rows, true));
    CHECK(bench.meshes[0].IsEmpty() && bench.meshes[1].IsEmpty());
    REQUIRE(bench.range.polyteCount == 3 && bench.range.polyteStaticCount == 2);
    CHECK(bench.Caster(0) == bench.GpuRow(0) && bench.Caster(1) == bench.GpuRow(2));
    CHECK(bench.Caster(2) == bench.GpuRow(1));
    // 곡선이 바뀌면 캐시가 보는 모양 프레임이 달라진다.
    REQUIRE(bench.shadows.staticCasters.Size() == 2);
    CHECK(bench.shadows.staticCasters[0].row == 0);
    CHECK(bench.shadows.staticCasters[0].polyteRevision != 0);
    const uint64 before = bench.shadows.staticCasters[0].shapeFrame;
    const RenderSplineMeshUpdate update =
        renderer_test::SplineUpdateOf(0, renderer_test::BentSpline(120.0f));
    SceneChangeList changes;
    changes.splineMeshUpdates = Span<const RenderSplineMeshUpdate>(&update, 1);
    REQUIRE(scene.Apply(changes) && bench.Split(rows, true));
    CHECK(bench.shadows.staticCasters[0].shapeFrame > before);
}

// Forward+만 보는 그림자는 모두 보통 메시다. 화면과 그림자가 같은 모양이어야 한다.
TEST(ShadowCasterLists_MeshOnlyViewsKeepEveryRow) {
    CasterBench bench;
    REQUIRE(bench.scene.ready && bench.scene.Add(0, DrawMaterialId));
    REQUIRE(bench.scene.Add(1, PolyteSceneBench::MaskedId) && bench.scene.Apply());
    const uint32 rows[] = {0, 1};
    REQUIRE(bench.Split(rows, true, false));
    CHECK(bench.meshes[0].Size() == 2 && bench.range.polyteCount == 0);
    CHECK(bench.range.polyteBinCount == 0 && bench.shadows.polyteCasters.IsEmpty());
    REQUIRE(bench.shadows.staticCasters.Size() == 2);
    CHECK(bench.shadows.staticCasters[0].polyteRevision == 0);
}

// 화면에서 숨겼지만 그림자는 드리우는 물체도 Polyte로 그리고, 양면 그림자는 표시를 얻는다.
TEST(ShadowCasterLists_FlagsTwoSidedCasters) {
    CasterBench bench;
    REQUIRE(bench.scene.ready &&
            bench.scene.Add(0, DrawMaterialId, PlainInstanceFlags | RenderInstanceNoMainPass));
    REQUIRE(
        bench.scene.Add(1, DrawMaterialId, PlainInstanceFlags | RenderInstanceCastShadowTwoSided));
    REQUIRE(bench.scene.Apply());
    const uint32 rows[] = {0, 1};
    REQUIRE(bench.Split(rows, false) && bench.range.polyteCount == 2);
    CHECK(bench.Caster(0) == bench.GpuRow(0));
    CHECK(bench.Caster(1) == (bench.GpuRow(1) | polyte_layout::PolyteDrawsTwoSided));
}

// 변위 한도가 없는 WPO는 타일 밖의 상자에서 타일 안으로 움직일 수 있어 늘 그린다.
TEST(ShadowCasterLists_UnboundedOffsetsStayVisible) {
    CasterBench bench;
    REQUIRE(bench.scene.ready && bench.scene.Add(0, PolyteSceneBench::WorldOffsetId));
    REQUIRE(bench.scene.Add(1, DrawMaterialId) && bench.scene.Apply());
    const uint32 rows[] = {0, 1};
    REQUIRE(bench.Split(rows, false) && bench.range.polyteCount == 2);
    CHECK(bench.Caster(0) == (bench.GpuRow(0) | polyte_layout::PolyteAlwaysVisible));
    CHECK(bench.Caster(1) == bench.GpuRow(1));
}

// 묶음은 그리는 인스턴스마다 후보 하나이고, 정적 몫의 수도 인스턴스로 센다.
TEST(ShadowCasterLists_GroupsGiveACandidatePerInstance) {
    CasterBench bench;
    PolyteSceneBench& scene = bench.scene;
    REQUIRE(scene.ready && scene.AddGroup(0, DrawMaterialId, 5, 100.0,
                                          PlainInstanceFlags | RenderInstanceMovable));
    REQUIRE(scene.AddGroup(1, DrawMaterialId, 70, 100.0,
                           PlainInstanceFlags | RenderInstanceCastShadowTwoSided));
    REQUIRE(scene.Apply() && scene.Apply());
    const uint32 rows[] = {0, 1};
    REQUIRE(bench.Split(rows, true));
    REQUIRE(bench.range.polyteCount == 75 && bench.range.polyteStaticCount == 70);
    for (uint32 slot = 0; slot < 70; ++slot) {
        CHECK(bench.Caster(slot) == (scene.SlotRow(1, slot) | polyte_layout::PolyteDrawsTwoSided));
    }

    for (uint32 slot = 0; slot < 5; ++slot) {
        CHECK(bench.Caster(70 + slot) == scene.SlotRow(0, slot));
    }

    // 서명은 묶음마다 하나다.
    REQUIRE(bench.shadows.staticCasters.Size() == 1);
    CHECK(bench.shadows.staticCasters[0].row == 1);

    // 그림자에 닿는 chunk의 인스턴스만 넣는다.
    REQUIRE(bench.chunks.SetOnly(1, 64).IsOk() && bench.Split(rows, false));
    REQUIRE(bench.range.polyteCount == 6 && bench.range.polyteStaticCount == 0);
    CHECK(bench.Caster(5) == (scene.SlotRow(1, 64) | polyte_layout::PolyteDrawsTwoSided));

    // 두 몫은 저마다의 chunk 목록을 쓴다. 다른 몫의 목록에 있는 묶음은 상관없다.
    REQUIRE(bench.chunks.SetOnly(1, 3).IsOk() && bench.movingChunks.SetOnly(0, 2).IsOk());
    REQUIRE(bench.Split(rows, true));
    REQUIRE(bench.range.polyteCount == 2 && bench.range.polyteStaticCount == 1);
    CHECK(bench.Caster(0) == (scene.SlotRow(1, 3) | polyte_layout::PolyteDrawsTwoSided));
    CHECK(bench.Caster(1) == scene.SlotRow(0, 2));
}

// page가 더 올라오면 서명이 달라져 정적 그림자 캐시를 다시 그린다.
TEST(ShadowCasterLists_SignaturesFollowThePages) {
    CasterBench bench;
    PolyteSettings settings;
    settings.loadAllPages = true;
    bench.scene.polyte.SetSettings(settings);
    REQUIRE(bench.scene.ready && bench.scene.Add(0, DrawMaterialId) && bench.scene.Apply());
    const uint32 rows[] = {0};
    REQUIRE(bench.Split(rows, true) && bench.shadows.staticCasters.Size() == 1);
    const ShadowStaticCaster before = bench.shadows.staticCasters[0];
    REQUIRE(bench.scene.Apply() && bench.Split(rows, true));
    CHECK(bench.shadows.staticCasters[0] == before);
    REQUIRE(!bench.scene.source.pending.IsEmpty());
    // 렌더러는 page를 올린 뒤에만 다음 것을 잇는다.
    bench.scene.polyte.Streaming().MarkUploaded();
    bench.scene.source.CompleteAll();
    REQUIRE(bench.scene.Apply() && bench.Split(rows, true));
    CHECK(!(bench.shadows.staticCasters[0] == before));
}
} // namespace polyte_shadow_tests_file
