#pragma once

#include "PolyteSceneBench.h"

#include <Renderer/PolyteOverrideRules.h>

// Polyte 대체 머티리얼(Docs/Design/Polyte 12장)을 쓰는 장면이다. PolyteSceneBench에 섹션이 둘인
// Polyte 메시(TwoSectionMesh), 변위 한도가 다른 WPO 머티리얼, 텍스처를 기다릴 수 있는 머티리얼을
// 더한다. Step은 렌더러와 같은 차례로 한 프레임을 적용한다.
//
// 사용 예:
//   PolyteOverrideBench bench;
//   REQUIRE(bench.ready && bench.AddWith(0, PolyteOverrideBench::TranslucentId, DrawMaterialId));
//   CHECK(bench.scene.UsesPolyteOverride(0));
namespace rocks::polyte_scene_test {

struct PolyteOverrideBench : PolyteSceneBench {
    static constexpr uint32 PlainMesh = 1;
    static constexpr uint32 TwoSectionMesh = 2;
    static constexpr float NearOffset = 30.0f;
    static constexpr float FarOffset = 60.0f;
    static constexpr render::RenderMaterialId NearOffsetId{SlotHandle{20, 1}};
    static constexpr render::RenderMaterialId FarOffsetId{SlotHandle{21, 1}};
    // context.texture가 Pending이면 기다린다.
    static constexpr render::RenderMaterialId TexturedId{SlotHandle{22, 1}};
    static constexpr render::RenderMaterialId WaterId{SlotHandle{23, 1}};
    static constexpr render::RenderMaterialId VolumeId{SlotHandle{24, 1}};
    // 메시가 그릴 수 없는 영역의 머티리얼이다.
    static constexpr render::RenderMaterialId DecalId{SlotHandle{25, 1}};

    PolyteOverrideBench() noexcept
        : nearOffset(allocator, OffsetOptions(NearOffset, 0x90)),
          farOffset(allocator, OffsetOptions(FarOffset, 0x91)),
          textured(allocator, TexturedOptions()), water(allocator, WaterOptions()),
          volume(allocator, VolumeOptions()), decal(allocator, DecalOptions()) {
        sections[0] = render::RenderMeshSection{0, 18};
        sections[1] = render::RenderMeshSection{18, 18};
        render::RenderMeshDesc two = mesh.desc;
        two.sections = sections;
        ready = ready && meshes.Add(renderer_test::BoxMeshId(TwoSectionMesh), two).IsOk() &&
                AddOwned(NearOffsetId, nearOffset) && AddOwned(FarOffsetId, farOffset) &&
                AddOwned(TexturedId, textured) && AddOwned(WaterId, water) &&
                AddOwned(VolumeId, volume) && AddOwned(DecalId, decal);
        if (ready) {
            meshes.SetPolyteRow(renderer_test::BoxMeshId(TwoSectionMesh), PolyteRow(),
                                polyte.AttachmentsOf(0));
        }

        scene.SetPolyteOverrideRules(render::PolyteOverrideRules{true, true, true});
        ready = ready && Step();
    }

    // 머티리얼 변화까지 적용하는 한 프레임이다. GPU Scene과 장면의 바뀐 행 목록은 다음 Step까지
    // 남는다.
    bool Step(const render::SceneChangeList& changes = {}) noexcept {
        gpu.MarkUploaded();
        ++frame;
        materials.table.RefreshWaiting();
        if (!scene.ApplyInstanceChanges(changes, meshes, materials, frame)) {
            return false;
        }

        scene.ApplyMaterialChanges(materials.table, true);
        materials.table.ClearChanged();
        return polyte.Update(frame).IsOk() &&
               polyte.UpdateSections(scene, meshes, materials).IsOk() &&
               gpu.Update(scene, meshes, frame, Sections()).IsOk();
    }

    bool StepWith(const render::PolyteOverrideRules& rules) noexcept {
        scene.SetPolyteOverrideRules(rules);
        return Step();
    }

    // 섹션이 하나인 인스턴스를 대체 머티리얼과 함께 더한다.
    bool AddWith(uint32 index, render::RenderMaterialId original,
                 render::RenderMaterialId polyteMaterial,
                 uint32 flags = renderer_test::PlainInstanceFlags, uint32 meshIndex = 0) noexcept {
        return AddLists(index, Span<const render::RenderMaterialId>(&original, 1),
                        Span<const render::RenderMaterialId>(&polyteMaterial, 1), flags, meshIndex);
    }

    bool AddLists(uint32 index, Span<const render::RenderMaterialId> originals,
                  Span<const render::RenderMaterialId> polyteMaterials,
                  uint32 flags = renderer_test::PlainInstanceFlags,
                  uint32 meshIndex = TwoSectionMesh) noexcept {
        render::RenderInstanceAdd add =
            renderer_test::InstanceAddOf(index, renderer_test::TranslationOf(200.0 * index), flags,
                                         renderer_test::BoxMeshId(meshIndex));
        add.desc.sectionMaterials = originals;
        add.desc.polyteSectionMaterials = polyteMaterials;
        render::SceneChangeList changes;
        changes.adds = Span<const render::RenderInstanceAdd>(&add, 1);
        return Step(changes);
    }

    bool AssignWith(uint32 index, uint32 section, render::RenderMaterialId original,
                    render::RenderMaterialId polyteMaterial) noexcept {
        const render::RenderMaterialAssignment assigned{renderer_test::InstanceId(index), section,
                                                        original, polyteMaterial};
        render::SceneChangeList changes;
        changes.materialAssignments = Span<const render::RenderMaterialAssignment>(&assigned, 1);
        return Step(changes);
    }

    bool SetFlags(uint32 index, uint32 flags) noexcept {
        const render::RenderInstanceFlagsUpdate update{renderer_test::InstanceId(index), flags};
        render::SceneChangeList changes;
        changes.flagUpdates = Span<const render::RenderInstanceFlagsUpdate>(&update, 1);
        return Step(changes);
    }

    uint32 UsersOf(render::RenderMaterialId id) const noexcept {
        return materials.table.UserCount(id);
    }

    renderer_test::TestMaterial nearOffset;
    renderer_test::TestMaterial farOffset;
    renderer_test::TestMaterial textured;
    renderer_test::TestMaterial water;
    renderer_test::TestMaterial volume;
    renderer_test::TestMaterial decal;
    render::RenderMeshSection sections[2];

private:
    static Options OffsetOptions(float extent, uint8 shaderSet) noexcept {
        Options options;
        options.usesWpo = true;
        options.maxWorldPositionOffset = extent;
        options.shaderSet = shaderSet;
        return options;
    }

    static Options TexturedOptions() noexcept {
        Options options;
        options.usesTexture = true;
        options.shaderSet = 0x92;
        return options;
    }

    static Options WaterOptions() noexcept {
        Options options;
        options.shadingModels = 1u << static_cast<uint32>(ShadingModel::SingleLayerWater);
        options.shaderSet = 0x93;
        return options;
    }

    static Options VolumeOptions() noexcept {
        Options options = renderer_test::VolumeMaterialOptions();
        options.shaderSet = 0x95;
        return options;
    }

    static Options DecalOptions() noexcept {
        Options options;
        options.domain = MaterialDomain::DeferredDecal;
        options.blendMode = BlendMode::Translucent;
        options.shaderSet = 0x94;
        return options;
    }

    bool AddOwned(render::RenderMaterialId id,
                  const renderer_test::TestMaterial& material) noexcept {
        return material.ready && materials.table.Add(id, material.Desc()).IsOk();
    }
};

} // namespace rocks::polyte_scene_test
