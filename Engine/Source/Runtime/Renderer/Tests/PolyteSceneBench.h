#pragma once

#include "InstanceGroupBench.h"
#include "PolyteStreamingTestData.h"
#include "RendererTestInstances.h"
#include "RendererTestMaterials.h"
#include "SplineMeshBench.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RenderLightmapAtlasTable.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RendererPolyte.h>

// 메시 0에는 Polyte가 있고 메시 1에는 없는 장면이다. 섹션 상태 표, GPU Scene, view 나누기 시험이
// 함께 쓴다.
//
// 사용 예:
//   PolyteSceneBench bench;
//   REQUIRE(bench.ready && bench.Add(0, PolyteSceneBench::MaskedId));
//   CHECK(!bench.Sections()->IsDrawable(0));
namespace rocks::polyte_scene_test {

inline void BuildPolyteSphere(polyte_streaming_test::StreamedMesh& out) {
    polyte_test::TestMesh sphere(out.tables.GetAllocator());
    polyte_test::MakeSphere(sphere, 24, 48, 1);
    out.Build(sphere, 1);
}

struct PolyteSceneBench {
    static constexpr render::RenderSceneId Scene{12, 1, 0};
    static constexpr render::RenderMaterialId MaskedId{SlotHandle{1, 1}};
    static constexpr render::RenderMaterialId TranslucentId{SlotHandle{2, 1}};
    static constexpr render::RenderMaterialId SkyId{SlotHandle{3, 1}};
    static constexpr render::RenderMaterialId TwoSidedId{SlotHandle{4, 1}};
    static constexpr render::RenderMaterialId AnimatedId{SlotHandle{5, 1}};
    static constexpr render::RenderMaterialId WorldOffsetId{SlotHandle{6, 1}};
    static constexpr render::RenderMaterialId ResponsiveId{SlotHandle{7, 1}};
    static constexpr render::RenderMaterialId MaskedAnimatedId{SlotHandle{8, 1}};
    static constexpr render::RenderMaterialId DisplacedId{SlotHandle{9, 1}};
    // 정적 조명을 받는 머티리얼이다(나머지는 Unlit이다).
    static constexpr render::RenderMaterialId LitId{SlotHandle{10, 1}};
    static constexpr uint32 AtlasCount = 2;
    // 메시 0과 같은 Polyte이고 섹션이 그림자를 드리우지 않는 메시의 번호다.
    static constexpr uint32 UnshadowedMesh = 40;
    static constexpr uint32 FrameSlots = 2;
    // 메시의 한 섹션이 갖는 UV 밀도다.
    static constexpr float UvDensities[render::RenderMeshPolyteUvChannels] = {128.0f, 0.5f, 0.0f,
                                                                              1.0e6f};
    // 묶음 몇 개와 낱개 물체가 들어간다.
    static constexpr uint32 GpuRows = 1024;

    using Options = renderer_test::TestMaterialOptions;

    // growthRows는 GPU Scene의 처음 행 수이자 늘리는 단위다. 작게 주면 버퍼가 늘기를 기다리는
    // 물체를 만들 수 있다.
    explicit PolyteSceneBench(uint32 growthRows = render::GpuSceneGrowthRows) noexcept
        : encoded(allocator), source(allocator, encoded), mesh(50.0), meshes(allocator),
          materials(allocator), scene(allocator, Scene),
          gpu(allocator, render::GpuSceneDesc{GpuRows, FrameSlots, 0, growthRows}),
          polyte(allocator), atlases(allocator) {
        BuildPolyteSphere(encoded);
        desc = encoded.Desc(&source);
        desc.uvDensities = Span<const float>(UvDensities, render::RenderMeshPolyteUvChannels);
        render::RenderMeshDesc withPolyte = mesh.desc;
        withPolyte.polyte = &desc;
        // 라이트맵을 가진 인스턴스도 이 메시를 쓴다.
        withPolyte.texCoordCount = 1;
        render::PolyteCaps caps;
        caps.supported = true;
        caps.maxBufferBytes = 64ull * 1024ull * 1024ull;
        polyte.SetCaps(caps);
        ready = materials.ready && AddMaterial(MaskedId, [](Options& options) {
                    options.blendMode = BlendMode::Masked;
                    options.usesOpacityMask = true;
                });
        ready = ready && AddMaterial(TranslucentId, [](Options& options) {
                    options.blendMode = BlendMode::Translucent;
                });
        ready = ready && AddMaterial(SkyId, [](Options& options) { options.isSky = true; });
        ready = ready && AddMaterial(TwoSidedId, [](Options& options) { options.twoSided = true; });
        ready = ready &&
                AddMaterial(AnimatedId, [](Options& options) { options.hasPixelAnimation = true; });
        ready =
            ready && AddMaterial(WorldOffsetId, [](Options& options) { options.usesWpo = true; });
        ready = ready && AddMaterial(ResponsiveId, [](Options& options) {
                    options.usesTemporalResponsiveness = true;
                });
        ready = ready && AddMaterial(MaskedAnimatedId, [](Options& options) {
                    options.blendMode = BlendMode::Masked;
                    options.usesOpacityMask = true;
                    options.hasPixelAnimation = true;
                });
        ready = ready &&
                AddMaterial(DisplacedId, [](Options& options) { options.usesDisplacement = true; });
        ready = ready && AddMaterial(LitId, [](Options& options) {
                    options.shadingModels = 1u << static_cast<uint32>(ShadingModel::DefaultLit);
                });
        for (uint32 index = 0; index < AtlasCount; ++index) {
            render::RenderLightmapAtlasDesc atlas;
            atlas.coefficients = render::RenderTextureRef{SlotHandle{index, 1}};
            atlas.width = 64;
            atlas.height = 64;
            ready = ready && atlases.Add(AtlasId(index), atlas).IsOk();
        }

        scene.SetLightmapAtlases(&atlases);
        ready = ready && meshes.Add(renderer_test::BoxMeshId(), withPolyte).IsOk() &&
                meshes.Add(renderer_test::BoxMeshId(1), mesh.desc).IsOk() &&
                AddUnshadowedMesh(withPolyte) && polyte.TrackMesh(0, desc).IsOk();
        if (ready) {
            meshes.SetPolyteRow(renderer_test::BoxMeshId(), polyte.RowOf(0),
                                polyte.AttachmentsOf(0));
            meshes.SetPolyteRow(renderer_test::BoxMeshId(UnshadowedMesh), polyte.RowOf(0),
                                polyte.AttachmentsOf(0));
        }
    }

    PolyteSceneBench(const PolyteSceneBench&) = delete;
    PolyteSceneBench& operator=(const PolyteSceneBench&) = delete;

    ~PolyteSceneBench() {
        scene.Clear(meshes, materials);
        source.CompleteAll();
    }

    // 렌더러와 같은 차례로 한 프레임을 적용한다.
    bool Apply(const render::SceneChangeList& changes = {}) noexcept {
        ++frame;
        if (!scene.ApplyInstanceChanges(changes, meshes, materials, frame) ||
            !polyte.Update(frame) || !polyte.UpdateSections(scene, meshes, materials) ||
            !gpu.Update(scene, meshes, frame, Sections())) {
            return false;
        }

        gpu.MarkUploaded();
        // 렌더러처럼 원하는 크기의 버퍼를 만들어 둔다. 다음 프레임부터 쓴다.
        gpu.SetBufferRows(gpu.WantedRows());
        return true;
    }

    static constexpr render::RenderLightmapAtlasId AtlasId(uint32 index) noexcept {
        return render::RenderLightmapAtlasId{SlotHandle{index, 1}};
    }

    // 인스턴스 하나를 더한다. atlas가 null이 아니면 라이트맵을 가진 인스턴스다.
    bool Add(uint32 index, render::RenderMaterialId material,
             uint32 flags = renderer_test::PlainInstanceFlags, uint32 meshIndex = 0,
             uint32 generation = 1, render::RenderLightmapAtlasId atlas = {}) noexcept {
        render::RenderInstanceAdd add =
            renderer_test::InstanceAddOf(index, renderer_test::TranslationOf(200.0 * index), flags,
                                         renderer_test::BoxMeshId(meshIndex));
        add.id = renderer_test::InstanceId(index, generation);
        add.desc.sectionMaterials = Span<const render::RenderMaterialId>(&material, 1);
        add.desc.staticLighting.atlas = atlas;
        render::SceneChangeList changes;
        changes.adds = Span<const render::RenderInstanceAdd>(&add, 1);
        return Apply(changes);
    }

    // 자리 slotCount개가 모두 찬 인스턴스 묶음을 더한다. 자리 s는 묶음의 원점 (200 × index, 0,
    // 0)에서 (step × s, 0, 0)이다.
    bool AddGroup(uint32 index, render::RenderMaterialId material, uint32 slotCount, double step,
                  uint32 flags = renderer_test::PlainInstanceFlags, uint32 meshIndex = 0) noexcept {
        render::RenderInstanceAdd add =
            renderer_test::GroupAddOf(index, renderer_test::TranslationOf(200.0 * index), flags);
        add.desc.mesh = renderer_test::BoxMeshId(meshIndex);
        add.desc.sectionMaterials = Span<const render::RenderMaterialId>(&material, 1);
        const render::RenderInstanceGroupUpdate update = renderer_test::AllSlots(
            renderer_test::InstanceId(index), renderer_test::GroupValues(slotCount),
            renderer_test::MakeLinePayload(allocator, slotCount, step));
        return Apply(renderer_test::GroupChanges(update, &add));
    }

    // 스플라인 메시 하나를 더한다. atlas가 null이 아니면 라이트맵을 가진 인스턴스다.
    bool AddSpline(uint32 index, render::RenderMaterialId material,
                   uint32 flags = renderer_test::PlainInstanceFlags,
                   render::RenderLightmapAtlasId atlas = {}) noexcept {
        render::RenderInstanceAdd add =
            renderer_test::SplineAddOf(index, renderer_test::TranslationOf(200.0 * index),
                                       renderer_test::BentSpline(100.0f), flags);
        add.desc.sectionMaterials = Span<const render::RenderMaterialId>(&material, 1);
        add.desc.staticLighting.atlas = atlas;
        render::SceneChangeList changes;
        changes.adds = Span<const render::RenderInstanceAdd>(&add, 1);
        return Apply(changes);
    }

    // 묶음 자리의 GPU Scene 행이다.
    uint32 SlotRow(uint32 index, uint32 slot) const noexcept {
        return gpu.GroupRowsOf(index).first + slot;
    }

    bool Assign(uint32 index, render::RenderMaterialId material) noexcept {
        render::RenderMaterialAssignment assigned;
        assigned.instance = renderer_test::InstanceId(index);
        assigned.material = material;
        render::SceneChangeList changes;
        changes.materialAssignments = Span<const render::RenderMaterialAssignment>(&assigned, 1);
        return Apply(changes);
    }

    // generation은 그 인스턴스를 더할 때의 것이다. 다르면 장면이 제거를 무시한다.
    bool Remove(uint32 index, uint32 generation = 1) noexcept {
        const render::RenderInstanceId id = renderer_test::InstanceId(index, generation);
        render::SceneChangeList changes;
        changes.removes = Span<const render::RenderInstanceId>(&id, 1);
        return Apply(changes);
    }

    // 머티리얼 하나를 더한다. edit가 TestMaterialOptions를 고친다.
    template <typename Edit>
    bool AddMaterial(render::RenderMaterialId id, Edit edit) noexcept {
        Options options;
        options.shaderSet = static_cast<uint8>(0x60 + id.slot.index);
        edit(options);
        auto material =
            UniquePtr<renderer_test::TestMaterial>::TryMake(allocator, allocator, options);
        return material && material.Value()->ready &&
               materials.table.Add(id, material.Value()->Desc()).IsOk() &&
               kept.TryPushBack(Move(material.Value())).IsOk();
    }

    render::PolyteSectionTable* Sections() noexcept {
        return polyte.FindSections(Scene);
    }

    uint32 PolyteRow() const noexcept {
        return polyte.RowOf(0);
    }

    SystemAllocator allocator;
    polyte_streaming_test::StreamedMesh encoded;
    polyte_streaming_test::PageSource source;
    render::RenderMeshPolyteDesc desc;
    renderer_test::BoxMesh mesh;
    render::RenderMeshTable meshes;
    renderer_test::ReadyMaterials materials;
    render::RenderScene scene;
    render::GpuScene gpu;
    render::RendererPolyte polyte;
    render::RenderLightmapAtlasTable atlases;
    uint64 frame = 0;
    bool ready = false;

private:
    bool AddUnshadowedMesh(render::RenderMeshDesc copy) noexcept {
        render::RenderMeshSection section = copy.sections[0];
        section.castShadow = false;
        copy.sections = Span<const render::RenderMeshSection>(&section, 1);
        return meshes.Add(renderer_test::BoxMeshId(UnshadowedMesh), copy).IsOk();
    }

    // 머티리얼 표는 desc의 배열을 가리키기만 한다.
    Array<UniquePtr<renderer_test::TestMaterial>> kept{allocator};
};

} // namespace rocks::polyte_scene_test
