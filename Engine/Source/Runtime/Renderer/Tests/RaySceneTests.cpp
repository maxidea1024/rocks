#include "RaySceneTestBench.h"

#include <Base/InitializerList.h>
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

using namespace ray_scene_test;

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

    // 경로 추적 view는 멀거나 작아도 넣고 그리기 거리만 지킨다(10.2절).
    const RayCullingView keeping = MakeRayKeepingView(Vec3d{}, 1.0);
    CHECK(!IsRayInstanceCulled(keeping, BoundsAt(1.0e7, 1.0), unlimited));
    CHECK(!IsRayInstanceCulled(keeping, BoundsAt(-1.0e7, 1.0), unlimited));
    CHECK(IsRayInstanceCulled(keeping, BoundsAt(2100.0, 40.0), range));
    CHECK(!IsRayInstanceCulled(MakeRayKeepingView(Vec3d{}, 2.0), BoundsAt(2100.0, 40.0), range));
}

// 구획 하나짜리 인스턴스의 마스크와 flag다(1.4절).
TEST(RaySceneInstances_MaskFollowsMaterialsAndFlags) {
    using Flags = graphics::RayInstanceFlags;
    constexpr uint32 Front = static_cast<uint32>(Flags::FrontCounterClockwise);
    constexpr uint32 Forced = Front | static_cast<uint32>(Flags::ForceNonOpaque);
    constexpr uint32 Hidden = RayMaskOpaque | RayMaskOpaqueReflection;
    constexpr uint32 PathRays = RayMaskCamera | RayMaskPathIndirect;
    constexpr uint32 Seen = Hidden | PathRays;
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
        // 간접광에 기여하지 않는 인스턴스도 빛을 가린다. 경로 추적의 튕긴 광선에는 보이지 않는다.
        {OpaqueMaterial, PlainInstanceFlags | RenderInstanceNoDynamicIndirect,
         Hidden | RayMaskCamera | RayMaskOpaqueShadow, Front, RayGeometryCastShadow},
        // main pass에서 뺀 것은 카메라 광선에만 보이지 않는다.
        {OpaqueMaterial, PlainInstanceFlags | RenderInstanceNoMainPass,
         Hidden | RayMaskPathIndirect | RayMaskOpaqueShadow, Front, RayGeometryCastShadow},
        {OpaqueMaterial, RenderInstanceCastShadow, RayMaskOpaqueShadow, Front,
         RayGeometryCastShadow},
        {OpaqueMaterial, RenderInstanceIndirectWhileHidden, Hidden | RayMaskPathIndirect, Front,
         RayGeometryCastShadow},
        // 데칼을 받지 않는 인스턴스는 마스크가 그대로다.
        {OpaqueMaterial, PlainInstanceFlags | RenderInstanceNoDecals, Seen | RayMaskOpaqueShadow,
         Front, RayGeometryCastShadow | RayGeometryNoDecals},
        // holdout도 마스크를 바꾸지 않는다. 카메라 광선이 맞은 뒤에 view를 보고 정한다.
        {OpaqueMaterial, PlainInstanceFlags | RenderInstanceAlphaHoldout,
         Seen | RayMaskOpaqueShadow, Front, RayGeometryCastShadow | RayGeometryHoldout},
        {OpaqueMaterial, 0, 0, 0, 0},
        {MaskedMaterial, PlainInstanceFlags, Seen | RayMaskOpaqueShadow, Forced,
         RayGeometryMasked | RayGeometryCastShadow},
        {TwoSidedMaterial, PlainInstanceFlags, Seen | RayMaskOpaqueShadow,
         Front | static_cast<uint32>(Flags::DisableTriangleCull),
         RayGeometryTwoSided | RayGeometryCastShadow},
        // 반투명한 구획도 경로 추적의 광선에 보인다. 조건은 불투명과 같다.
        {TranslucentMaterial, PlainInstanceFlags,
         RayMaskTranslucent | PathRays | RayMaskTranslucentShadow, Forced,
         RayGeometryTranslucent | RayGeometryCastShadow},
        {TranslucentMaterial, PlainInstanceFlags | RenderInstanceNoDynamicIndirect,
         RayMaskTranslucent | RayMaskCamera | RayMaskTranslucentShadow, Forced,
         RayGeometryTranslucent | RayGeometryCastShadow},
        {TranslucentMaterial, RenderInstanceCastShadow, RayMaskTranslucentShadow, Forced,
         RayGeometryTranslucent | RayGeometryCastShadow},
        {AdditiveMaterial, PlainInstanceFlags, RayMaskTranslucent | PathRays, Forced,
         RayGeometryTranslucent},
        // 광선의 그림자를 끈 머티리얼은 그림자 광선에만 보이지 않는다.
        {UnshadowedMaterial, PlainInstanceFlags, Seen, Front, 0},
        {UnshadowedTranslucentMaterial, PlainInstanceFlags, RayMaskTranslucent | PathRays, Forced,
         RayGeometryTranslucent},
        {UnshadowedMaterial, RenderInstanceCastShadow, 0, 0, 0},
        {SkyMaterial, PlainInstanceFlags, 0, 0, 0},
        // 물은 경로 추적 view에만 있다.
        {WaterMaterial, PlainInstanceFlags, 0, 0, 0},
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

// 물의 구획은 경로 추적 view의 광선에만 보이고 그림자를 드리우지 않는다(10.14.6절). 경로 추적을
// 켜고 끄면 기록도 바뀐다.
TEST(RaySceneInstances_WaterIsSeenByPathRaysOnly) {
    Bench bench;
    REQUIRE(bench.ready);
    bench.shadesHits = true;
    const RenderMaterialId materials[] = {MaterialId(OpaqueMaterial), MaterialId(OpaqueMaterial),
                                          MaterialId(WaterMaterial)};
    RenderInstanceAdd add = InstanceAddOf(0, TranslationOf(0.0), PlainInstanceFlags, BoxMeshId(1));
    add.desc.sectionMaterials = materials;
    REQUIRE(bench.Add(add));
    const RenderMaterialId water = MaterialId(WaterMaterial);
    add = InstanceAddOf(1, TranslationOf(200.0));
    add.desc.sectionMaterials = Span<const RenderMaterialId>(&water, 1);
    REQUIRE(bench.Add(add));
    REQUIRE(bench.instances.Candidates().Size() == 1 && bench.instances.Views().Size() == 1);
    CHECK(!bench.instances.Views()[0].waters);
    CHECK(bench.instances.Records()[bench.FirstRecordOf(0) + 1].y == RayGeometryHidden);

    bench.pathTraced = true;
    REQUIRE(bench.Apply());
    REQUIRE(bench.instances.Candidates().Size() == 2);
    CHECK(bench.instances.Views()[0].waters && !bench.instances.Views()[0].translucents);
    constexpr uint32 Forced =
        static_cast<uint32>(graphics::RayInstanceFlags::FrontCounterClockwise |
                            graphics::RayInstanceFlags::ForceNonOpaque);
    CHECK(bench.MaskOf(1) == (RayMaskCamera | RayMaskPathIndirect) && bench.FlagsOf(1) == Forced);
    CHECK((bench.MaskOf(0) & RayMaskOpaqueShadow) != 0 && bench.FlagsOf(0) == Forced);
    const Span<const shader::ShaderUint4> records = bench.instances.Records();
    CHECK((records[bench.FirstRecordOf(0) + 1].y & RayGeometryFlagMask) == RayGeometryWater);
    // 물도 히트에서 평가할 묶음이 있다.
    CHECK((records[bench.FirstRecordOf(1)].y >> RayGeometryBinShift) != 0);

    bench.pathTraced = false;
    REQUIRE(bench.Apply());
    CHECK(bench.instances.Candidates().Size() == 1 && !bench.instances.Views()[0].waters);
    CHECK(bench.instances.Records()[bench.FirstRecordOf(0) + 1].y == RayGeometryHidden);
}

// 가상 텍스처에만 그리는 물체를 다른 view가 보이라고 하면, 켜지 않은 경로 추적 view는 화면에서 나간
// 광선에서만 뺀다(Docs/Design/VirtualTexture 8.2절).
TEST(RaySceneInstances_VirtualTextureOnlyRowsHideFromCameraRays) {
    Bench bench;
    REQUIRE(bench.ready);
    const RenderVirtualTextureId texture{AssetId{Guid{0x5654, 1}}};
    RenderInstanceAdd add = InstanceAddOf(0, TranslationOf(0.0));
    add.desc.virtualTexture.textures = Span<const RenderVirtualTextureId>(&texture, 1);
    add.desc.virtualTexture.mainPass = RenderVirtualTextureMainPass::Never;
    bench.pathTraced = true;
    REQUIRE(bench.Add(add) && bench.Add(InstanceAddOf(1, TranslationOf(200.0))));
    // 보이라는 view가 있으면 게임의 플래그 그대로다.
    CHECK(!bench.scene.UpdateVirtualTexturePrimitives(false, true));
    REQUIRE(bench.Apply());
    REQUIRE(bench.instances.Candidates().Size() == 2);
    CHECK((bench.MaskOf(1) & RayMaskCamera) != 0);
    CHECK(bench.MaskOf(0) == (bench.MaskOf(1) & ~uint32{RayMaskCamera}));

    // 아무 view도 켜지 않으면 장면에서 빠진다.
    CHECK(bench.scene.UpdateVirtualTexturePrimitives(false, false));
    REQUIRE(bench.Apply());
    CHECK(bench.instances.Candidates().Size() == 1);
}

// 표면 아래로 빛이 드나드는 구획은 경로 추적 view의 기록에만 적힌다(12.5절).
TEST(RaySceneInstances_SubsurfaceIsMarkedForPathRaysOnly) {
    Bench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(InstanceAddOf(0, TranslationOf(0.0))));
    const RenderMaterialId skin = MaterialId(SkinMaterial);
    RenderInstanceAdd add = InstanceAddOf(1, TranslationOf(200.0));
    add.desc.sectionMaterials = Span<const RenderMaterialId>(&skin, 1);
    REQUIRE(bench.Add(add));
    CHECK(!bench.instances.Views()[0].subsurfaces);
    CHECK(bench.instances.Records()[bench.FirstRecordOf(1)].y == RayGeometryCastShadow);

    bench.pathTraced = true;
    REQUIRE(bench.Apply());
    CHECK(bench.instances.Views()[0].subsurfaces);
    CHECK(bench.instances.Records()[bench.FirstRecordOf(0)].y == RayGeometryCastShadow);
    CHECK(bench.instances.Records()[bench.FirstRecordOf(1)].y ==
          (RayGeometryCastShadow | RayGeometrySubsurface));
    CHECK(bench.FlagsOf(1) == bench.FlagsOf(0));

    bench.pathTraced = false;
    REQUIRE(bench.Apply());
    CHECK(!bench.instances.Views()[0].subsurfaces);
}

// 데칼을 받는지가 바뀌면 기록이 바뀐다(10.15.1절).
TEST(RaySceneInstances_DecalFlagReachesTheRecords) {
    Bench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(InstanceAddOf(0, TranslationOf(0.0))));
    CHECK(bench.instances.Records()[bench.FirstRecordOf(0)].y == RayGeometryCastShadow);
    for (const bool receives : {false, true}) {
        bench.instances.MarkUploaded();
        const RenderInstanceFlagsUpdate update{
            InstanceId(0), PlainInstanceFlags | (receives ? 0u : RenderInstanceNoDecals)};
        SceneChangeList changes;
        changes.flagUpdates = Span<const RenderInstanceFlagsUpdate>(&update, 1);
        REQUIRE(bench.Apply(changes));
        const uint32 expected = RayGeometryCastShadow | (receives ? 0u : RayGeometryNoDecals);
        CHECK(bench.instances.Records()[bench.FirstRecordOf(0)].y == expected);
        CHECK(bench.instances.DirtyRecords().Size() == 1);
    }
}

// holdout이 바뀌면 기록이 바뀐다(13.12절).
TEST(RaySceneInstances_HoldoutFlagReachesTheRecords) {
    Bench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(InstanceAddOf(0, TranslationOf(0.0))));
    for (const bool holdout : {true, false}) {
        bench.instances.MarkUploaded();
        const RenderInstanceFlagsUpdate update{
            InstanceId(0), PlainInstanceFlags | (holdout ? RenderInstanceAlphaHoldout : 0u)};
        SceneChangeList changes;
        changes.flagUpdates = Span<const RenderInstanceFlagsUpdate>(&update, 1);
        REQUIRE(bench.Apply(changes));
        const uint32 expected = RayGeometryCastShadow | (holdout ? RayGeometryHoldout : 0u);
        CHECK(bench.instances.Records()[bench.FirstRecordOf(0)].y == expected);
        CHECK(bench.instances.DirtyRecords().Size() == 1);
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

// 메시 섹션의 그림자와 광선 추적 설정, 편집기의 숨김이 구획의 flag에 든다.
TEST(RaySceneInstances_SectionSettingsReachTheRecords) {
    Bench bench;
    REQUIRE(bench.ready);
    RenderMeshSection sections[3] = {{0, 12}, {12, 12}, {24, 12}};
    sections[0].castShadow = false;
    sections[1].visibleInRayTracing = false;
    RenderMeshDesc mesh = bench.single.desc;
    mesh.sections = sections;
    REQUIRE(bench.meshes.Add(BoxMeshId(3), mesh));
    const RenderMaterialId materials[] = {MaterialId(OpaqueMaterial), MaterialId(OpaqueMaterial),
                                          MaterialId(OpaqueMaterial)};
    RenderInstanceAdd add = InstanceAddOf(0, TranslationOf(0.0), PlainInstanceFlags, BoxMeshId(3));
    add.desc.sectionMaterials = materials;
    REQUIRE(bench.Add(add) && bench.instances.Candidates().Size() == 1);
    const uint32 first = bench.FirstRecordOf(0);
    const uint32 both[] = {0u, RayGeometryHidden, RayGeometryCastShadow};
    for (uint32 section = 0; section < 3; ++section) {
        CHECK(bench.instances.Records()[first + section].y == both[section]);
    }

    // 섹션마다 답이 달라 셰이더가 후보를 가린다. 그림자 광선은 셋째 섹션 때문에 들어온다.
    CHECK((bench.FlagsOf(0) & static_cast<uint32>(graphics::RayInstanceFlags::ForceNonOpaque)) !=
          0);
    CHECK((bench.MaskOf(0) & RayMaskOpaqueShadow) != 0);

    const uint8 lastHidden[] = {0, 0, RenderSectionHidden};
    const RenderInstanceSectionStates states{InstanceId(0), lastHidden};
    SceneChangeList changes;
    changes.sectionStateUpdates = Span<const RenderInstanceSectionStates>(&states, 1);
    REQUIRE(bench.Apply(changes) && bench.instances.Candidates().Size() == 1);
    CHECK(bench.instances.Records()[bench.FirstRecordOf(0) + 2].y == RayGeometryHidden);
    CHECK((bench.MaskOf(0) & RayMaskOpaqueShadow) == 0);
}

// 한 면짜리 구획과 양면 구획이 섞이면 어느 쪽인지 셰이더가 본다.
TEST(RaySceneInstances_MixedSidesLeaveCullingToTheShader) {
    Bench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId materials[] = {MaterialId(OpaqueMaterial), MaterialId(OpaqueMaterial),
                                          MaterialId(TwoSidedMaterial)};
    RenderInstanceAdd add = InstanceAddOf(0, TranslationOf(0.0), PlainInstanceFlags, BoxMeshId(1));
    add.desc.sectionMaterials = materials;
    REQUIRE(bench.Add(add));
    REQUIRE(bench.instances.Candidates().Size() == 1);
    using Flags = graphics::RayInstanceFlags;
    CHECK(bench.FlagsOf(0) ==
          static_cast<uint32>(Flags::FrontCounterClockwise | Flags::DisableTriangleCull |
                              Flags::ForceNonOpaque));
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
    // 이 메시의 구획은 셋이다.
    const RenderMaterialId materials[] = {MaterialId(OpaqueMaterial), MaterialId(OpaqueMaterial),
                                          MaterialId(OpaqueMaterial)};
    RenderInstanceAdd other =
        InstanceAddOf(2, TranslationOf(300.0), PlainInstanceFlags, BoxMeshId(1));
    other.desc.sectionMaterials = materials;
    REQUIRE(bench.Add(other));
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
                    Span<const ViewDesc>(&view, 1), {}, bench.frame)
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
    CHECK(ViewTracesIndirectRays(radia, caps, settings) &&
          ViewTracesIndirectRays(forward, caps, settings) &&
          ViewTracesIndirectRays(probesOnly, caps, settings));
    CHECK(!ViewTracesIndirectRays(plain, caps, settings) &&
          !ViewTracesIndirectRays(radia, IndirectLightingCaps{}, settings));

    // 반사만 켜면 추적하는 반사가 있는 view만 쓴다.
    RadiaRayTracingSettings none;
    none.probes = none.reflections = none.directShadows = none.radiosity = false;
    none.worldProbes = none.translucencyVolume = none.shortRangeOcclusion = false;
    settings = none;
    settings.reflections = true;
    CHECK(ViewTracesIndirectRays(radia, caps, settings));
    CHECK(!ViewTracesIndirectRays(forward, caps, settings) &&
          !ViewTracesIndirectRays(probesOnly, caps, settings));

    CHECK(!ViewTracesIndirectRays(radia, caps, none));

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
        CHECK(ViewTracesIndirectRays(forward, caps, settings) &&
              !ViewTracesIndirectRays(plain, caps, settings));
    }

    settings = RadiaRayTracingSettings{};
    settings.enabled = false;
    CHECK(!ViewTracesIndirectRays(radia, caps, settings));

    // 광선 추적 GI는 Radia의 스위치를 보지 않는다. 낮춰진 view는 쓰지 않는다.
    ViewDesc traced = forward;
    traced.post.dynamicGlobalIlluminationMethod = DynamicGiMethod::RayTraced;
    traced.post.reflectionMethod = ReflectionMethod::ScreenSpace;
    IndirectLightingCaps rayCaps;
    rayCaps.rayTracedGiImplemented = rayCaps.rayScene = rayCaps.hitMaterials = true;
    CHECK(ViewTracesIndirectRays(traced, rayCaps, settings));
    rayCaps.rayTracedGiEnabled = false;
    CHECK(!ViewTracesIndirectRays(traced, rayCaps, RadiaRayTracingSettings{}));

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

// 히트를 그 자리에서 비추는 것은 고른 방식이 비추는 기능 가운데 켜진 것이 있을 때뿐이다(8.4.5절).
TEST(RendererRayScenes_LightingModeChoosesWhatShadesHits) {
    IndirectLightingResolution both;
    both.gi = DynamicGiMethod::Radia;
    both.reflection = ReflectionMethod::Radia;
    IndirectLightingResolution probesOnly = both;
    probesOnly.reflection = ReflectionMethod::ScreenSpace;
    IndirectLightingResolution plain = both;
    plain.gi = DynamicGiMethod::None;

    const PostRadiaSettings view;
    RadiaRayTracingSettings settings;
    CHECK(settings.lighting == RadiaRayLighting::SurfaceCache);
    CHECK(!ProbesShadeHits(settings.lighting) && !ReflectionsShadeHits(settings.lighting));
    CHECK(!ShadesIndirectHits(both, settings, view));

    settings.lighting = RadiaRayLighting::HitLighting;
    CHECK(ProbesShadeHits(settings.lighting) && ReflectionsShadeHits(settings.lighting));
    CHECK(ShadesIndirectHits(both, settings, view) &&
          ShadesIndirectHits(probesOnly, settings, view));
    CHECK(!ShadesIndirectHits(plain, settings, view));
    IndirectLightingResolution traced = plain;
    traced.gi = DynamicGiMethod::RayTraced;
    traced.reflection = ReflectionMethod::None;
    RadiaRayTracingSettings off;
    off.enabled = false;
    CHECK(ShadesIndirectHits(traced, off, view));
    settings.probes = false;
    CHECK(ShadesIndirectHits(probesOnly, settings, view));
    settings.worldProbes = false;
    // radiosity와 그림자의 광선은 비추지 않는다.
    CHECK(settings.radiosity && settings.directShadows);
    CHECK(ShadesIndirectHits(both, settings, view) &&
          !ShadesIndirectHits(probesOnly, settings, view));
    settings.reflections = false;
    CHECK(!ShadesIndirectHits(both, settings, view));

    settings = RadiaRayTracingSettings{};
    settings.lighting = RadiaRayLighting::HitLightingForReflections;
    CHECK(!ProbesShadeHits(settings.lighting) && ReflectionsShadeHits(settings.lighting));
    CHECK(ShadesIndirectHits(both, settings, view) &&
          !ShadesIndirectHits(probesOnly, settings, view));
    settings.enabled = false;
    CHECK(!ShadesIndirectHits(both, settings, view));
}

// 광선 추적을 고른 반사는 Radia의 스위치와 간접광의 방식을 보지 않는다(9.2.2절).
TEST(RendererRayScenes_RayTracedReflectionsIgnoreRadiaSwitches) {
    IndirectLightingCaps caps;
    caps.rayScene = caps.hitMaterials = caps.radiaReflectionsImplemented = true;
    RadiaRayTracingSettings settings;
    settings.enabled = false;
    settings.reflections = false;
    ViewDesc view;
    view.renderPath = RenderPath::Deferred;
    view.post.dynamicGlobalIlluminationMethod = DynamicGiMethod::None;
    view.post.reflectionMethod = ReflectionMethod::RayTraced;
    CHECK(ViewTracesIndirectRays(view, caps, settings));
    IndirectLightingResolution methods =
        ResolveIndirectLightingMethods(view.post, view.renderPath, caps);
    CHECK(ShadesIndirectHits(methods, settings, view.post.radia));

    // 낮춘 view는 쏘지 않는다.
    view.renderPath = RenderPath::ForwardPlus;
    CHECK(!ViewTracesIndirectRays(view, caps, settings));
    view.renderPath = RenderPath::Deferred;
    caps.hitMaterials = false;
    CHECK(!ViewTracesIndirectRays(view, caps, settings));
    methods = ResolveIndirectLightingMethods(view.post, view.renderPath, caps);
    CHECK(!ShadesIndirectHits(methods, settings, view.post.radia));

    // 스위치를 켜고 반사의 히트를 비춘다. 더 넓은 방식을 골랐으면 그대로 둔다.
    PostRadiaSettings quality;
    quality.rayLighting = RadiaRayLightingMode::SurfaceCache;
    UseRayTracedReflections(settings, quality);
    CHECK(settings.enabled && settings.reflections);
    CHECK(RadiaRayLightingOf(settings, quality) == RadiaRayLighting::HitLightingForReflections);
    settings.lighting = RadiaRayLighting::HitLighting;
    quality.rayLighting = RadiaRayLightingMode::Default;
    UseRayTracedReflections(settings, quality);
    CHECK(quality.rayLighting == RadiaRayLightingMode::Default);
    CHECK(RadiaRayLightingOf(settings, quality) == RadiaRayLighting::HitLighting);
}

// view가 방식을 고르면 프로젝트의 설정보다 먼저다(8.4.8절).
TEST(RendererRayScenes_ViewChoosesTheLightingMode) {
    IndirectLightingResolution methods;
    methods.gi = DynamicGiMethod::Radia;
    methods.reflection = ReflectionMethod::Radia;
    RadiaRayTracingSettings settings;
    PostRadiaSettings view;
    CHECK(RadiaRayLightingOf(settings, view) == RadiaRayLighting::SurfaceCache);
    view.rayLighting = RadiaRayLightingMode::HitLightingForReflections;
    CHECK(RadiaRayLightingOf(settings, view) == RadiaRayLighting::HitLightingForReflections);
    CHECK(ShadesIndirectHits(methods, settings, view));
    view.rayLighting = RadiaRayLightingMode::HitLighting;
    CHECK(RadiaRayLightingOf(settings, view) == RadiaRayLighting::HitLighting);

    settings.lighting = RadiaRayLighting::HitLighting;
    view.rayLighting = RadiaRayLightingMode::Default;
    CHECK(RadiaRayLightingOf(settings, view) == RadiaRayLighting::HitLighting);
    view.rayLighting = RadiaRayLightingMode::SurfaceCache;
    CHECK(RadiaRayLightingOf(settings, view) == RadiaRayLighting::SurfaceCache);
    CHECK(!ShadesIndirectHits(methods, settings, view));
}

} // namespace ray_scene_tests_file
