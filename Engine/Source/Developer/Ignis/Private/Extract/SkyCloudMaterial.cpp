#include "SkyCloudMaterial.h"

#include <MaterialCompiler/MaterialIrModule.h>

namespace rocks::bake_extract {

SkyCloudMaterial::SkyCloudMaterial(ExtractState& state) noexcept
    : state_(state), table_(state.allocator), textures_(state), slots_(state.allocator) {
}

Result<void> SkyCloudMaterial::Prepare(const Vec3d& cameraCm,
                                       render::VolumetricCloudTraceInput& input) noexcept {
    const MaterialRecord& record = state_.cloudMaterial;
    if (auto built = table_.Build(bake_material::BakeMaterialUse::Cloud); !built) {
        return built;
    }

    Array<uint32> sources(state_.allocator);
    if (auto listed = ListMaterialTextures(state_, record, sources); !listed) {
        return listed;
    }

    if (auto ready = textures_.Initialize(); !ready) {
        return ready;
    }

    if (auto loaded = textures_.Load(sources.View()); !loaded) {
        return loaded;
    }

    if (auto sized = slots_.TryResize(record.values->slotTextures.Size()); !sized) {
        return sized;
    }

    auto bound = BindMaterialTextures(state_, record, textures_, slots_.View());
    if (!bound) {
        return Result<void>::Failure(bound.Error());
    }

    if (!bound.Value()) {
        return Result<void>::Success();
    }

    program_.module = &state_.translations[record.translation]->translation.module;
    program_.table = &table_;
    program_.values = record.values.Get();
    program_.textures = slots_.View();
    program_.view = state_.bakeView;
    program_.cameraCm = cameraCm;
    return bake_material::LinkBakeCloudProgram(program_, input) ? Result<void>::Success()
                                                                : Fail(material::NoIrValue);
}

Result<void> SkyCloudMaterial::Fail(material::IrValueId value) noexcept {
    const auto values =
        state_.translations[state_.cloudMaterial.translation]->translation.module.Values();
    const Guid node = value < values.Size() ? values[value].site.node : Guid{};
    return AddMaterialDiagnostic(state_, state_.cloudMaterial,
                                 IgnisDiagnosticCode::MaterialTranslationFailed,
                                 IgnisDiagnosticSeverity::Error, MaterialContractViolation, node);
}

} // namespace rocks::bake_extract
