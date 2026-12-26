#include "RendererTestInstances.h"
#include "RendererTestMaterials.h"

#include <Core/Math/BoxSphereBounds.h>
#include <Core/Memory/SystemAllocator.h>
#include <Graphics/AccelerationStructure.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RayGeometryCache.h>
#include <Renderer/RaySceneCulling.h>
#include <Renderer/RaySceneInstances.h>
#include <Renderer/RaySceneSettings.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererRayScenes.h>
#include <Shared/RaySceneLayout.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 광선 추적 장면의 CPU 쪽 시험이다(Docs/Design/RayScene 4장): 가려내기, 마스크와 구획 기록, BLAS
// 캐시의 빌드 상한과 놓기, 켜고 끄기.
using namespace rocks;
using namespace rocks::render;

namespace ray_scene_tests_file {

using renderer_test::BoxMesh;
using renderer_test::BoxMeshId;
using renderer_test::InstanceAddOf;
using renderer_test::InstanceId;
using renderer_test::PlainInstanceFlags;
using renderer_test::TestMaterial;
using renderer_test::TestMaterialOptions;
using renderer_test::TranslationOf;

constexpr RenderSceneId Scene{12, 1, 0};
constexpr ViewId MainView{SlotHandle{1, 1}};

constexpr RenderMaterialId MaterialId(uint32 index) noexcept {
    return RenderMaterialId{SlotHandle{index, 1}};
}

// 머티리얼 번호다. 0은 ReadyMaterials의 불투명 머티리얼이다.
enum : uint32 {
    OpaqueMaterial = 0,
    MaskedMaterial = 1,
    TwoSidedMaterial = 2,
    TranslucentMaterial = 3,
    AdditiveMaterial = 4,
    SkyMaterial = 5
};

TestMaterialOptions OptionsOf(uint32 material) noexcept {
    TestMaterialOptions options;
    switch (material) {
    case MaskedMaterial:
        options.blendMode = BlendMode::Masked;
        options.usesOpacityMask = true;
        break;
    case TwoSidedMaterial:
        options.twoSided = true;
        break;
    case TranslucentMaterial:
        options.blendMode = BlendMode::Translucent;
        break;
    case AdditiveMaterial:
        options.blendMode = BlendMode::Additive;
        break;
    case SkyMaterial:
        options.isSky = true;
        break;
    default:
        break;
    }

    return options;
}

// 메시 0은 구획 하나(삼각형 12), 메시 1은 구획 셋이고 가운데가 비었다(삼각형 4 + 0 + 8)이다.
struct Bench {
    Bench() noexcept
        : single(50.0), split(50.0), meshes(allocator), materials(allocator),
          masked(allocator, OptionsOf(MaskedMaterial)),
          twoSided(allocator, OptionsOf(TwoSidedMaterial)),
          translucent(allocator, OptionsOf(TranslucentMaterial)),
          additive(allocator, OptionsOf(AdditiveMaterial)), sky(allocator, OptionsOf(SkyMaterial)),
          scene(allocator, Scene), gpu(allocator, GpuSceneDesc{64, 2}), geometries(allocator),
          instances(allocator) {
        split.desc.sections = splitSections;
        geometries.SetTriangleBudget(settings.buildTrianglesPerFrame);
        ready = materials.ready &&
                materials.table.Add(MaterialId(MaskedMaterial), masked.Desc()).IsOk() &&
                materials.table.Add(MaterialId(TwoSidedMaterial), twoSided.Desc()).IsOk() &&
                materials.table.Add(MaterialId(TranslucentMaterial), translucent.Desc()).IsOk() &&
                materials.table.Add(MaterialId(AdditiveMaterial), additive.Desc()).IsOk() &&
                materials.table.Add(MaterialId(SkyMaterial), sky.Desc()).IsOk() &&
                meshes.Add(BoxMeshId(0), single.desc).IsOk() &&
                meshes.Add(BoxMeshId(1), split.desc).IsOk();
    }

    ~Bench() {
        scene.Clear(meshes, materials);
    }

    bool Apply(const SceneChangeList& changes = {}) noexcept {
        ++frame;
        if (!scene.ApplyInstanceChanges(changes, meshes, materials, frame) ||
            !gpu.Update(scene, meshes, frame)) {
            return false;
        }

        gpu.MarkUploaded();
        geometries.BeginRequests(frame);
        const RaySceneViewDesc view{MainView, origin};
        return instances
            .Update(scene, gpu, meshes, materials, geometries,
                    Span<const RaySceneViewDesc>(&view, traced ? 1u : 0u), settings, frame)
            .IsOk();
    }

    bool Add(const RenderInstanceAdd& add) noexcept {
        SceneChangeList changes;
        changes.adds = Span<const RenderInstanceAdd>(&add, 1);
        return Apply(changes);
    }

    bool Remove(uint32 index) noexcept {
        const RenderInstanceId id = InstanceId(index);
        SceneChangeList changes;
        changes.removes = Span<const RenderInstanceId>(&id, 1);
        return Apply(changes);
    }

    // 고른 인스턴스 하나의 값이다(없으면 마스크 0).
    uint32 MaskOf(usize index) const noexcept {
        return index < instances.Candidates().Size() ? instances.Candidates()[index].idAndMask >> 24
                                                     : 0u;
    }

    uint32 FlagsOf(usize index) const noexcept {
        return instances.Candidates()[index].hitGroupOffsetAndFlags >> 24;
    }

    uint32 FirstRecordOf(usize index) const noexcept {
        return instances.Candidates()[index].hitGroupOffsetAndFlags & graphics::MaxRayInstanceValue;
    }

    SystemAllocator allocator;
    RenderMeshSection splitSections[3] = {{0, 12}, {12, 0}, {12, 24}};
    BoxMesh single;
    BoxMesh split;
    RenderMeshTable meshes;
    renderer_test::ReadyMaterials materials;
    TestMaterial masked;
    TestMaterial twoSided;
    TestMaterial translucent;
    TestMaterial additive;
    TestMaterial sky;
    RenderScene scene;
    GpuScene gpu;
    RayGeometryCache geometries;
    RaySceneInstances instances;
    RaySceneSettings settings;
    Vec3d origin{-500.0, 0.0, 0.0};
    uint64 frame = 0;
    bool traced = true;
    bool ready = false;
};

BoxSphereBounds<double> BoundsAt(double distance, double extent) noexcept {
    const Vec3d half = Vec3d::Splat(extent);
    return BoxSphereBounds<double>{Vec3d(distance, 0.0, 0.0), half, half.Length()};
}

// 거리는 상자까지, 크기는 구의 반지름 ÷ 중심 거리로 본다. 어느 하나라도 걸리면 뺀다.
TEST(RaySceneCulling_DropsFarOrSmallInstances) {
    RaySceneSettings settings;
    const RayCullingView view = MakeRayCullingView(settings, Vec3d{}, 1.0);
    const DrawDistanceRange unlimited;
    CHECK(!IsRayInstanceCulled(view, BoundsAt(0.0, 1.0), unlimited));
    CHECK(!IsRayInstanceCulled(view, BoundsAt(30900.0, 1000.0), unlimited));
    CHECK(IsRayInstanceCulled(view, BoundsAt(31100.0, 1000.0), unlimited));
    // 카메라 뒤도 같다.
    CHECK(!IsRayInstanceCulled(view, BoundsAt(-30900.0, 1000.0), unlimited));
    CHECK(IsRayInstanceCulled(view, BoundsAt(-31100.0, 1000.0), unlimited));
    // tan(1°) = 0.017455: 반지름 17.32인 상자는 992 cm에서 1°다.
    CHECK(!IsRayInstanceCulled(view, BoundsAt(980.0, 10.0), unlimited));
    CHECK(IsRayInstanceCulled(view, BoundsAt(1005.0, 10.0), unlimited));

    settings.cullingAngleDegrees = 0.0;
    const RayCullingView byDistance = MakeRayCullingView(settings, Vec3d{}, 1.0);
    CHECK(!IsRayInstanceCulled(byDistance, BoundsAt(20000.0, 1.0), unlimited));

    // 그리기 거리는 설정과 따로 본다. 배율은 둘 다에 곱한다.
    const DrawDistanceRange range{100.0, 2000.0};
    CHECK(IsRayInstanceCulled(view, BoundsAt(50.0, 40.0), range));
    CHECK(!IsRayInstanceCulled(view, BoundsAt(1500.0, 40.0), range));
    CHECK(IsRayInstanceCulled(view, BoundsAt(2100.0, 40.0), range));
    CHECK(!IsRayInstanceCulled(MakeRayCullingView(RaySceneSettings{}, Vec3d{}, 2.0),
                               BoundsAt(2100.0, 40.0), range));
}

// 구획 하나짜리 인스턴스의 마스크와 flag다(1.4절).
TEST(RaySceneInstances_MaskFollowsMaterialsAndFlags) {
    using Flags = graphics::RayInstanceFlags;
    constexpr uint32 Front = static_cast<uint32>(Flags::FrontCounterClockwise);
    constexpr uint32 Forced = Front | static_cast<uint32>(Flags::ForceNonOpaque);
    constexpr uint32 Seen = RayMaskOpaque | RayMaskOpaqueReflection;
    struct Case {
        uint32 material;
        uint32 instanceFlags;
        uint32 mask;
        uint32 flags;
        uint32 section;
    };
    const Case cases[] = {
        {OpaqueMaterial, PlainInstanceFlags, Seen | RayMaskOpaqueShadow, Front,
         RayGeometryCastShadow},
        {OpaqueMaterial, RenderInstanceVisible, Seen, Front, RayGeometryCastShadow},
        // 간접광에 기여하지 않는 인스턴스도 빛을 가린다.
        {OpaqueMaterial, PlainInstanceFlags | RenderInstanceNoDynamicIndirect,
         Seen | RayMaskOpaqueShadow, Front, RayGeometryCastShadow},
        {OpaqueMaterial, RenderInstanceCastShadow, RayMaskOpaqueShadow, Front,
         RayGeometryCastShadow},
        {OpaqueMaterial, RenderInstanceIndirectWhileHidden, Seen, Front, RayGeometryCastShadow},
        {OpaqueMaterial, 0, 0, 0, 0},
        {MaskedMaterial, PlainInstanceFlags, Seen | RayMaskOpaqueShadow, Forced,
         RayGeometryMasked | RayGeometryCastShadow},
        {TwoSidedMaterial, PlainInstanceFlags, Seen | RayMaskOpaqueShadow,
         Front | static_cast<uint32>(Flags::DisableTriangleCull),
         RayGeometryTwoSided | RayGeometryCastShadow},
        {TranslucentMaterial, PlainInstanceFlags, RayMaskTranslucent | RayMaskTranslucentShadow,
         Forced, RayGeometryTranslucent | RayGeometryCastShadow},
        {AdditiveMaterial, PlainInstanceFlags, RayMaskTranslucent, Forced, RayGeometryTranslucent},
        {SkyMaterial, PlainInstanceFlags, 0, 0, 0},
    };
    for (const Case& test : cases) {
        Bench bench;
        REQUIRE(bench.ready);
        const RenderMaterialId material = MaterialId(test.material);
        RenderInstanceAdd add = InstanceAddOf(0, TranslationOf(0.0), test.instanceFlags);
        add.desc.sectionMaterials = Span<const RenderMaterialId>(&material, 1);
        REQUIRE(bench.Add(add));
        CHECK(bench.MaskOf(0) == test.mask);
        if (test.mask == 0) {
            CHECK(bench.instances.Candidates().IsEmpty());
            continue;
        }

        CHECK((bench.instances.Candidates()[0].idAndMask & RayInstanceRowMask) ==
              bench.gpu.GpuRowOf(0));
        CHECK(bench.FlagsOf(0) == test.flags);
        CHECK(bench.instances.Records()[bench.FirstRecordOf(0)].y == test.section);
    }
}

// 거울상 변환도 앞면을 뒤집지 않는다(RYD18).
TEST(RaySceneInstances_MirroredInstancesKeepTheFrontFace) {
    Bench bench;
    REQUIRE(bench.ready);
    const Mat4d mirrored = Mat4d::Scale(Vec3d(-1.0, 1.0, 1.0)) * TranslationOf(100.0);
    REQUIRE(bench.Add(InstanceAddOf(0, mirrored)));
    REQUIRE(bench.scene.NegativeDeterminant(0));
    REQUIRE(bench.instances.Candidates().Size() == 1);
    CHECK(bench.FlagsOf(0) ==
          static_cast<uint32>(graphics::RayInstanceFlags::FrontCounterClockwise));
}

// 빈 구획은 기록이 없고, 기록은 메시의 삼각형 자리와 구획 번호를 갖는다. 머티리얼이 바뀌면 그
// 인스턴스의 기록만 다시 올린다.
TEST(RaySceneInstances_RecordsFollowSections) {
    Bench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(InstanceAddOf(0, TranslationOf(0.0))));
    const RenderMaterialId materials[] = {MaterialId(OpaqueMaterial), MaterialId(OpaqueMaterial),
                                          MaterialId(SkyMaterial)};
    RenderInstanceAdd add =
        InstanceAddOf(1, TranslationOf(200.0), PlainInstanceFlags, BoxMeshId(1));
    add.desc.sectionMaterials = materials;
    REQUIRE(bench.Add(add));
    REQUIRE(bench.instances.Candidates().Size() == 2);
    // 뺀 구획이 있어 셰이더가 후보를 가린다.
    CHECK((bench.FlagsOf(1) & static_cast<uint32>(graphics::RayInstanceFlags::ForceNonOpaque)) !=
          0);
    const uint32 first = bench.FirstRecordOf(1);
    const RayGeometry& geometry = bench.geometries.Slot(bench.instances.Candidates()[1].geometry);
    CHECK(geometry.sectionCount == 2 && geometry.triangleCount == 12);
    const Span<const shader::ShaderUint4> records = bench.instances.Records();
    REQUIRE(records.Size() == 3);
    CHECK(records[first].x == geometry.firstTriangle && records[first].z == 0);
    CHECK(records[first + 1].x == geometry.firstTriangle + 4 && records[first + 1].z == 2);
    CHECK(records[first].y == RayGeometryCastShadow);
    CHECK(records[first + 1].y == RayGeometryHidden);
    REQUIRE(bench.instances.DirtyRecords().Size() == 1);
    CHECK((bench.instances.DirtyRecords()[0] == ElementRange{0, 3}));

    bench.instances.MarkUploaded();
    REQUIRE(bench.Apply());
    CHECK(bench.instances.DirtyRecords().IsEmpty());

    RenderMaterialAssignment assignment;
    assignment.instance = InstanceId(1);
    assignment.section = 2;
    assignment.material = MaterialId(OpaqueMaterial);
    SceneChangeList changes;
    changes.materialAssignments = Span<const RenderMaterialAssignment>(&assignment, 1);
    REQUIRE(bench.Apply(changes));
    REQUIRE(bench.instances.DirtyRecords().Size() == 1);
    CHECK((bench.instances.DirtyRecords()[0] == ElementRange{first, 2}));
    CHECK(bench.instances.Records()[first + 1].y == RayGeometryCastShadow);
    CHECK((bench.FlagsOf(1) & static_cast<uint32>(graphics::RayInstanceFlags::ForceNonOpaque)) ==
          0);
}

// 지운 행의 기록 자리를 다시 쓴다. 멀리 있는 인스턴스는 세기만 한다.
TEST(RaySceneInstances_RemovedRowsReturnTheirRecords) {
    Bench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(InstanceAddOf(0, TranslationOf(0.0))));
    REQUIRE(bench.Add(InstanceAddOf(1, TranslationOf(200.0))));
    REQUIRE(bench.Add(InstanceAddOf(2, TranslationOf(100000.0))));
    CHECK(bench.instances.Candidates().Size() == 2);
    REQUIRE(bench.instances.Views().Size() == 1);
    CHECK(bench.instances.Views()[0].culled == 1);
    CHECK(bench.instances.Records().Size() == 2);
    REQUIRE(bench.Remove(0));
    REQUIRE(bench.Add(InstanceAddOf(3, TranslationOf(-200.0))));
    CHECK(bench.instances.Candidates().Size() == 2);
    CHECK(bench.instances.Records().Size() == 2);
    CHECK(bench.FirstRecordOf(1) == 0);
}

// 같은 메시는 한 번만 요청되고, 상한을 넘는 빌드는 다음 프레임으로 간다. 첫 빌드는 상한보다 커도
// 된다.
TEST(RayGeometryCache_BuildsWithinTheBudget) {
    Bench bench;
    REQUIRE(bench.ready);
    bench.geometries.SetTriangleBudget(11);
    REQUIRE(bench.Add(InstanceAddOf(0, TranslationOf(0.0))));
    REQUIRE(bench.Add(InstanceAddOf(1, TranslationOf(200.0))));
    REQUIRE(bench.Add(InstanceAddOf(2, TranslationOf(300.0), PlainInstanceFlags, BoxMeshId(1))));
    RayGeometryCache& cache = bench.geometries;
    REQUIRE(cache.Pending().Size() == 2);
    const uint32 first = cache.Pending()[0];
    const uint32 second = cache.Pending()[1];
    REQUIRE(cache.CanBuild(first));
    cache.MarkBuilt(first);
    CHECK(cache.BuiltCount() == 1 && cache.BuiltTriangles() == 12);
    CHECK(!cache.CanBuild(second));

    // 같은 프레임의 다른 장면은 남은 상한을 쓴다.
    cache.BeginRequests(bench.frame);
    CHECK(!cache.CanBuild(second));

    REQUIRE(bench.Apply());
    REQUIRE(cache.Pending().Size() == 1 && cache.Pending()[0] == second);
    CHECK(cache.BuiltCount() == 0 && cache.CanBuild(second));
    cache.MarkBuilt(second);
    REQUIRE(bench.Apply());
    CHECK(cache.Pending().IsEmpty());

    // GPU 자원을 잃으면 같은 프레임에 다시 기다린다.
    cache.ResetBuilds();
    CHECK(cache.Pending().Size() == 2);

    // 빌드할 수 없는 메시는 다시 기다리지 않고 장면에서 빠진다.
    cache.MarkUnusable(second);
    REQUIRE(bench.Apply());
    CHECK(cache.Pending().Size() == 1 && bench.instances.Candidates().Size() == 2);
}

// 요청이 없는 메시는 120 프레임 뒤에, 지운 메시는 바로 놓는다. 다시 얻은 칸은 새 번호다.
TEST(RayGeometryCache_ReleasesUnusedMeshes) {
    Bench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(InstanceAddOf(0, TranslationOf(0.0))));
    RayGeometryCache& cache = bench.geometries;
    const uint32 slot = bench.instances.Candidates()[0].geometry;
    const uint64 serial = cache.Slot(slot).serial;
    cache.MarkBuilt(slot);
    bench.traced = false;
    for (uint64 frame = 0; frame < RayGeometryKeepFrames; ++frame) {
        REQUIRE(bench.Apply());
    }

    CHECK(cache.Slot(slot).state == RayGeometryState::Built);
    REQUIRE(bench.Apply());
    CHECK(cache.Slot(slot).state == RayGeometryState::Free);

    bench.traced = true;
    REQUIRE(bench.Apply());
    REQUIRE(bench.instances.Candidates().Size() == 1);
    const uint32 again = bench.instances.Candidates()[0].geometry;
    CHECK(cache.Slot(again).state == RayGeometryState::Pending);
    CHECK(cache.Slot(again).serial != serial);

    cache.RemoveMesh(BoxMeshId(0, 2));
    CHECK(cache.Slot(again).state == RayGeometryState::Pending);
    cache.RemoveMesh(BoxMeshId(0));
    CHECK(cache.Slot(again).state == RayGeometryState::Free);
    CHECK(cache.Pending().IsEmpty() && cache.TriangleCapacity() == 0);
}

// 시각화를 켠 view가 있을 때만 켜지고, 지원하지 않는 장치와 끈 설정에서는 켜지지 않는다.
TEST(RendererRayScenes_ActiveOnlyWhileRequested) {
    Bench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(InstanceAddOf(0, TranslationOf(0.0))));
    RendererRayScenes scenes(bench.allocator);
    ViewDesc view;
    view.id = MainView;
    view.cameraLocation = bench.origin;
    const auto update = [&]() noexcept {
        ++bench.frame;
        return scenes
            .Update(bench.scene, bench.gpu, bench.meshes, bench.materials,
                    Span<const ViewDesc>(&view, 1), bench.frame)
            .IsOk();
    };
    REQUIRE(update());
    CHECK(!scenes.IsActive());

    view.raySceneVisualization = RaySceneVisualization::Normals;
    REQUIRE(update());
    CHECK(!scenes.IsActive() && scenes.FindScene(Scene) == nullptr);

    scenes.SetCaps(RaySceneCaps{true});
    REQUIRE(update());
    REQUIRE(scenes.IsActive() && scenes.FindScene(Scene) != nullptr);
    CHECK(scenes.FindScene(Scene)->Candidates().Size() == 1);

    view.raySceneVisualization = RaySceneVisualization::None;
    for (uint64 frame = 0; frame < RaySceneKeepFrames; ++frame) {
        REQUIRE(update());
    }

    CHECK(scenes.IsActive() && scenes.FindScene(Scene)->Views().IsEmpty());
    REQUIRE(update());
    CHECK(!scenes.IsActive() && scenes.FindScene(Scene) == nullptr);

    view.raySceneVisualization = RaySceneVisualization::Normals;
    REQUIRE(update());
    CHECK(scenes.IsActive());
    RaySceneSettings settings;
    settings.enabled = false;
    scenes.SetSettings(settings);
    REQUIRE(update());
    CHECK(!scenes.IsActive());

    settings.enabled = true;
    scenes.SetSettings(settings);
    view.raySceneVisualization = static_cast<RaySceneVisualization>(LastRaySceneVisualization + 1);
    view.renderSize = IntVec2(64, 64);
    view.bufferSize = view.renderSize;
    view.outputSize = view.renderSize;
    view.nearPlane = 10.0f;
    CHECK(ValidateViewDesc(view) != nullptr);
    view.raySceneVisualization = RaySceneVisualization::Masks;
    CHECK(ValidateViewDesc(view) == nullptr);
}

// Radia로 그리는 view는 켜진 기능이 하나라도 광선을 쏠 때만 장면을 쓴다. Forward+에는 추적하는
// 반사가 없다.
TEST(RendererRayScenes_RadiaViewsTraceRays) {
    IndirectLightingCaps caps;
    caps.radiaImplemented = caps.radiaDevice = caps.meshDistanceFields = true;
    caps.radiaReflectionsImplemented = true;
    ViewDesc radia;
    radia.post.dynamicGlobalIlluminationMethod = DynamicGiMethod::Radia;
    radia.post.reflectionMethod = ReflectionMethod::Radia;
    radia.renderPath = RenderPath::Deferred;
    ViewDesc forward = radia;
    forward.renderPath = RenderPath::ForwardPlus;
    ViewDesc probesOnly = radia;
    probesOnly.post.reflectionMethod = ReflectionMethod::ScreenSpace;
    ViewDesc plain = radia;
    plain.post.dynamicGlobalIlluminationMethod = DynamicGiMethod::None;

    RadiaRayTracingSettings settings;
    CHECK(ViewTracesRadiaRays(radia, caps, settings) &&
          ViewTracesRadiaRays(forward, caps, settings) &&
          ViewTracesRadiaRays(probesOnly, caps, settings));
    CHECK(!ViewTracesRadiaRays(plain, caps, settings) &&
          !ViewTracesRadiaRays(radia, IndirectLightingCaps{}, settings));

    // 반사만 켜면 추적하는 반사가 있는 view만 쓴다.
    RadiaRayTracingSettings none;
    none.probes = none.reflections = none.directShadows = none.radiosity = false;
    none.worldProbes = none.translucencyVolume = none.shortRangeOcclusion = false;
    settings = none;
    settings.reflections = true;
    CHECK(ViewTracesRadiaRays(radia, caps, settings));
    CHECK(!ViewTracesRadiaRays(forward, caps, settings) &&
          !ViewTracesRadiaRays(probesOnly, caps, settings));

    CHECK(!ViewTracesRadiaRays(radia, caps, none));

    // 나머지는 하나만 켜도 모든 Radia view가 쓴다.
    bool RadiaRayTracingSettings::* const features[] = {
        &RadiaRayTracingSettings::probes,
        &RadiaRayTracingSettings::directShadows,
        &RadiaRayTracingSettings::radiosity,
        &RadiaRayTracingSettings::worldProbes,
        &RadiaRayTracingSettings::translucencyVolume,
        &RadiaRayTracingSettings::shortRangeOcclusion};
    for (bool RadiaRayTracingSettings::* const feature : features) {
        settings = none;
        settings.*feature = true;
        CHECK(ViewTracesRadiaRays(forward, caps, settings) &&
              !ViewTracesRadiaRays(plain, caps, settings));
    }

    settings = RadiaRayTracingSettings{};
    settings.enabled = false;
    CHECK(!ViewTracesRadiaRays(radia, caps, settings));

    // 장치와 장면 설정이 모두 되어야 한다.
    SystemAllocator allocator;
    RendererRayScenes scenes(allocator);
    scenes.SetIndirectLightingCaps(caps);
    CHECK(!scenes.ViewTracesRays(radia));
    scenes.SetCaps(RaySceneCaps{true});
    CHECK(scenes.ViewTracesRays(radia) && !scenes.ViewTracesRays(plain));
    scenes.SetRadia(settings);
    CHECK(!scenes.ViewTracesRays(radia));
}

} // namespace ray_scene_tests_file
