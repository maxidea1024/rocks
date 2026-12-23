#include "SkyMaterials.h"

#include "ExtractInstanceSurface.h"
#include "ExtractState.h"

#include <Core/Algorithms.h>
#include <IgnisCore/Estimate/BakeGeometry.h>
#include <MaterialCompiler/MaterialIrModule.h>

namespace rocks::bake_extract {

SkyMaterials::SkyMaterials(ExtractState& state) noexcept
    : state_(state), table_(state.allocator), textures_(state), programs_(state.allocator),
      slots_(state.allocator), instanceIndex_(state.allocator), instances_(state.allocator) {
}

Result<void> SkyMaterials::Prepare(const BakeScene& scene, uint32 resolution) noexcept {
    if (state_.skyMaterials.IsEmpty()) {
        return Result<void>::Success();
    }

    // Static인지는 규칙의 진단 상태만 바꾸고 값은 바꾸지 않는다.
    if (auto built = table_.Build(bake_material::BakeMaterialUse::Sky); !built) {
        return built;
    }

    if (auto prepared = PrepareTextures(); !prepared) {
        return prepared;
    }

    if (auto prepared = PreparePrograms(resolution); !prepared || HasError(state_)) {
        return prepared;
    }

    return PrepareInstances(scene);
}

// 모든 sky 재질의 텍스처를 함께 올린다.
Result<void> SkyMaterials::PrepareTextures() noexcept {
    Array<uint32> wanted(state_.allocator);
    Array<uint32> sources(state_.allocator);
    for (const MaterialRecord& record : state_.skyMaterials) {
        if (auto listed = ListMaterialTextures(state_, record, sources); !listed) {
            return listed;
        }

        for (const uint32 source : sources) {
            if (wanted.Contains(source)) {
                continue;
            }

            if (auto pushed = wanted.TryPushBack(source); !pushed) {
                return pushed;
            }
        }
    }

    algo::Sort(wanted.View());
    if (auto ready = textures_.Initialize(); !ready) {
        return ready;
    }

    return textures_.Load(wanted.View());
}

Result<void> SkyMaterials::PreparePrograms(uint32 resolution) noexcept {
    usize slotCount = 0;
    for (const MaterialRecord& record : state_.skyMaterials) {
        slotCount += record.values->slotTextures.Size();
    }

    if (auto sized = slots_.TryResize(slotCount); !sized) {
        return sized;
    }

    usize firstSlot = 0;
    for (const MaterialRecord& record : state_.skyMaterials) {
        const usize slots = record.values->slotTextures.Size();
        const Span<const bake_texture::BakeTexture*> bound(slots_.Data() + firstSlot, slots);
        firstSlot += slots;
        // 실패해도 나머지 재질의 진단을 마저 모은다.
        if (auto ready = BindMaterialTextures(state_, record, textures_, bound); !ready) {
            return Result<void>::Failure(ready.Error());
        }

        bake_material::BakeSkyProgram program;
        program.module = &state_.translations[record.translation]->translation.module;
        program.table = &table_;
        program.values = record.values.Get();
        program.textures = bound;
        program.view = state_.bakeView;
        program.view.gridSide = resolution;
        bake_material::LinkBakeSkyProgram(program, record.traits);
        if (auto pushed = programs_.TryPushBack(program); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> SkyMaterials::PrepareInstances(const BakeScene& scene) noexcept {
    if (auto sized = instanceIndex_.TryResize(scene.instances.Size()); !sized) {
        return sized;
    }

    for (uint32 number = 0; number < scene.instances.Size(); ++number) {
        instanceIndex_[number] = static_cast<uint32>(instances_.Size());
        const BakeInstance& instance = scene.instances[number];
        const usize sections = scene.meshes[instance.mesh].sections.Size();
        bool isSky = false;
        for (usize section = 0; section < sections; ++section) {
            const uint32 combo = scene.instanceMaterials[instance.firstMaterial + section];
            isSky = isSky || state_.materials[combo].skyMaterial != NoSkyMaterial;
        }

        if (!isSky || !ignis::HasBakeInstanceFlag(instance, BakeInstanceFlags::SkyCapture)) {
            continue;
        }

        const InstanceRecord& record = state_.instances[state_.instanceOrder[number]];
        const MeshAsset& asset = state_.meshes[state_.meshComponents[record.component].mesh];
        const Instance made{.mesh = SupplyMeshOf(asset.lods[record.lod], asset.lightmapChannel),
                            .values = SupplyInstanceOf(state_, record)};
        if (auto pushed = instances_.TryPushBack(made); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> SkyMaterials::Report(const SkyMaterialFailure& failure) noexcept {
    const MaterialRecord& record = state_.skyMaterials[failure.material];
    const auto values = state_.translations[record.translation]->translation.module.Values();
    const Guid node = failure.value < values.Size() ? values[failure.value].site.node : Guid{};
    return AddMaterialDiagnostic(state_, record, IgnisDiagnosticCode::MaterialTranslationFailed,
                                 IgnisDiagnosticSeverity::Error, MaterialContractViolation, node);
}

} // namespace rocks::bake_extract
