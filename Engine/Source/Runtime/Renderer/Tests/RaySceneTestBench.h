#pragma once

#include "RendererTestInstances.h"
#include "RendererTestMaterials.h"

#include <Core/Memory/SystemAllocator.h>
#include <Graphics/AccelerationStructure.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RayGeometryCache.h>
#include <Renderer/RayHitBins.h>
#include <Renderer/RayOpacityCache.h>
#include <Renderer/RaySceneInstances.h>
#include <Renderer/RaySceneSettings.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>

// 광선 추적 장면의 CPU 쪽 시험이 함께 쓰는 장면이다(Docs/Design/RayScene 4장).
namespace rocks::render::ray_scene_test {

using renderer_test::BoxMesh;
using renderer_test::BoxMeshId;
using renderer_test::InstanceAddOf;
using renderer_test::InstanceId;
using renderer_test::PlainInstanceFlags;
using renderer_test::TestMaterial;
using renderer_test::TestMaterialOptions;
using renderer_test::TranslationOf;

inline constexpr RenderSceneId Scene{12, 1, 0};
inline constexpr ViewId MainView{SlotHandle{1, 1}};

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
    SkyMaterial = 5,
    WavingMaterial = 6,
    WaterMaterial = 7,
    SkinMaterial = 8,
    // 광선의 그림자를 끈 머티리얼이다.
    UnshadowedMaterial = 9,
    UnshadowedTranslucentMaterial = 10
};

// 지형이 없는 MainView다.
inline RaySceneViewDesc ViewAt(const Vec3d& origin) noexcept {
    RaySceneViewDesc view;
    view.view = MainView;
    view.origin = origin;
    return view;
}

inline TestMaterialOptions OptionsOf(uint32 material) noexcept {
    TestMaterialOptions options;
    switch (material) {
    case MaskedMaterial:
        options.blendMode = BlendMode::Masked;
        options.usesOpacityMask = true;
        break;
    case TwoSidedMaterial:
        options.twoSided = true;
        break;
    // 쿠킹한 반투명은 그림자 맵에 그리지 않는다.
    case TranslucentMaterial:
        options.blendMode = BlendMode::Translucent;
        options.castsShadow = false;
        break;
    case AdditiveMaterial:
        options.blendMode = BlendMode::Additive;
        options.castsShadow = false;
        break;
    case SkyMaterial:
        options.isSky = true;
        break;
    case WavingMaterial:
        options.usesWpo = true;
        break;
    case WaterMaterial:
        options.shadingModels = 1u << static_cast<uint32>(ShadingModel::SingleLayerWater);
        break;
    case SkinMaterial:
        options.shadingModels = 1u << static_cast<uint32>(ShadingModel::Subsurface);
        break;
    case UnshadowedMaterial:
        options.castsRayTracedShadow = false;
        break;
    case UnshadowedTranslucentMaterial:
        options.blendMode = BlendMode::Translucent;
        options.castsShadow = false;
        options.castsRayTracedShadow = false;
        break;
    default:
        break;
    }

    return options;
}

// 뼈대가 있는 상자다. 정점 stream 셋이 한 버퍼에 있다.
struct SkinnedBoxMesh {
    explicit SkinnedBoxMesh(double extent) noexcept : box(extent) {
        streams[0] = box.stream;
        streams[1] = {box.stream.buffer, 96, 4, graphics::VertexFormat::UByte4,
                      RenderMeshBoneIndicesLocation};
        streams[2] = {box.stream.buffer, 128, 4, graphics::VertexFormat::UByte4Unorm,
                      RenderMeshBoneWeightsLocation};
        box.desc.streams = streams;
        box.desc.vertexCount = 8;
        box.desc.boneCount = 2;
        box.desc.influencesPerVertex = RenderMeshInfluencesLow;
    }

    BoxMesh box;
    RenderVertexStreamDesc streams[3];
};

// 메시 0은 구획 하나(삼각형 12), 메시 1은 구획 셋이고 가운데가 비었다(삼각형 4 + 0 + 8), 메시 2는
// 뼈대가 있는 상자다.
//
// 사용 예:
//   Bench bench;
//   REQUIRE(bench.ready);
//   REQUIRE(bench.Add(InstanceAddOf(0, TranslationOf(0.0))));
//   CHECK(bench.instances.Candidates().Size() == 1);
struct Bench {
    explicit Bench(uint32 maxRows = 64, uint32 growthRows = 4096) noexcept
        : single(50.0), split(50.0), skinned(50.0), meshes(allocator), materials(allocator),
          masked(allocator, OptionsOf(MaskedMaterial)),
          twoSided(allocator, OptionsOf(TwoSidedMaterial)),
          translucent(allocator, OptionsOf(TranslucentMaterial)),
          additive(allocator, OptionsOf(AdditiveMaterial)), sky(allocator, OptionsOf(SkyMaterial)),
          waving(allocator, OptionsOf(WavingMaterial)), water(allocator, OptionsOf(WaterMaterial)),
          skin(allocator, OptionsOf(SkinMaterial)),
          unshadowed(allocator, OptionsOf(UnshadowedMaterial)),
          unshadowedTranslucent(allocator, OptionsOf(UnshadowedTranslucentMaterial)),
          scene(allocator, Scene), gpu(allocator, GpuSceneDesc{maxRows, 2, 0, growthRows}),
          geometries(allocator), opacity(allocator, geometries), hits(allocator),
          instances(allocator) {
        split.desc.sections = splitSections;
        geometries.SetTriangleBudget(settings.buildTrianglesPerFrame);
        opacity.SetLimits(uint64{settings.opacityMemoryMegabytes} << 20,
                          settings.opacityEvaluationsPerFrame);
        ready = materials.ready &&
                materials.table.Add(MaterialId(MaskedMaterial), masked.Desc()).IsOk() &&
                materials.table.Add(MaterialId(TwoSidedMaterial), twoSided.Desc()).IsOk() &&
                materials.table.Add(MaterialId(TranslucentMaterial), translucent.Desc()).IsOk() &&
                materials.table.Add(MaterialId(AdditiveMaterial), additive.Desc()).IsOk() &&
                materials.table.Add(MaterialId(SkyMaterial), sky.Desc()).IsOk() &&
                materials.table.Add(MaterialId(WavingMaterial), waving.Desc()).IsOk() &&
                materials.table.Add(MaterialId(WaterMaterial), water.Desc()).IsOk() &&
                materials.table.Add(MaterialId(SkinMaterial), skin.Desc()).IsOk() &&
                materials.table.Add(MaterialId(UnshadowedMaterial), unshadowed.Desc()).IsOk() &&
                materials.table
                    .Add(MaterialId(UnshadowedTranslucentMaterial), unshadowedTranslucent.Desc())
                    .IsOk() &&
                meshes.Add(BoxMeshId(0), single.desc).IsOk() &&
                meshes.Add(BoxMeshId(1), split.desc).IsOk() &&
                meshes.Add(BoxMeshId(2), skinned.box.desc).IsOk();
    }

    ~Bench() {
        scene.Clear(meshes, materials);
    }

    bool Apply(const SceneChangeList& changes = {}) noexcept {
        ++frame;
        scene.ReleaseSettledMeshPrepares(meshes, materials);
        if (!scene.ApplyInstanceChanges(changes, meshes, materials, frame) ||
            !gpu.Update(scene, meshes, frame)) {
            return false;
        }

        gpu.MarkUploaded();
        geometries.BeginRequests(frame);
        opacity.BeginRequests(frame);
        hits.BeginRequests(frame);
        RaySceneViewDesc view = ViewAt(origin);
        view.pathTraced = pathTraced;
        const Span<const RaySceneViewDesc> views(&view, traced ? 1u : 0u);
        if (!instances.Update(scene, gpu, meshes, materials, geometries, opacity, views, settings,
                              frame, shadesHits ? &hits : nullptr)) {
            return false;
        }

        instances.JudgeMeshPrepares(scene, meshes, materials, geometries, opacity, views, settings,
                                    frame, scene.MeshPrepares());
        return true;
    }

    bool Add(const RenderInstanceAdd& add) noexcept {
        SceneChangeList changes;
        changes.adds = Span<const RenderInstanceAdd>(&add, 1);
        return Apply(changes);
    }

    bool Remove(uint32 index, uint32 generation = 1) noexcept {
        const RenderInstanceId id = InstanceId(index, generation);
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
    SkinnedBoxMesh skinned;
    RenderMeshTable meshes;
    renderer_test::ReadyMaterials materials;
    TestMaterial masked;
    TestMaterial twoSided;
    TestMaterial translucent;
    TestMaterial additive;
    TestMaterial sky;
    TestMaterial waving;
    TestMaterial water;
    TestMaterial skin;
    TestMaterial unshadowed;
    TestMaterial unshadowedTranslucent;
    RenderScene scene;
    GpuScene gpu;
    RayGeometryCache geometries;
    RayOpacityCache opacity;
    RayHitBins hits;
    RaySceneInstances instances;
    RaySceneSettings settings;
    Vec3d origin{-500.0, 0.0, 0.0};
    uint64 frame = 0;
    bool traced = true;
    // MainView가 경로 추적 view다.
    bool pathTraced = false;
    // 히트에서 머티리얼을 평가하는 view가 있다.
    bool shadesHits = false;
    bool ready = false;
};

} // namespace rocks::render::ray_scene_test
