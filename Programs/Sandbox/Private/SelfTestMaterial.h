#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialFormatArtifact.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/RenderMaterialTable.h>

namespace sandbox {

using namespace rocks;

// self-test 머티리얼이다(Renderer 23.4절 — section 판정이 Draw여야 그린다). Unlit·Opaque·단면이고
// 상수·텍스처가 없다. RS0a pass(위치 전용 depth·velocity·HZB)는 머티리얼 셰이더를 쓰지 않으므로
// 묶음 판정 hook은 늘 Complete다. 형식 id는 이 self-test 안에서만 쓰는 이름이다.
inline constexpr StringView SelfTestMaterialFormat = "SANDBOX_SELF_TEST";
inline constexpr render::RenderMaterialId SelfTestMaterialId{SlotHandle{0, 1}};
inline constexpr render::RenderMaterialId SelfTestSectionMaterials[1] = {SelfTestMaterialId};

struct SelfTestMaterial {
    explicit SelfTestMaterial(Allocator& allocator) noexcept
        : SelfTestMaterial(allocator, SelfTestMaterialId, BlendMode::Opaque, false) {
    }

    // 여러 머티리얼을 함께 쓰는 시험은 다른 번호를 준다.
    SelfTestMaterial(Allocator& allocator, render::RenderMaterialId materialId, BlendMode blendMode,
                     bool twoSided) noexcept
        : id(materialId), parameters(allocator), artifacts(allocator), formatArtifacts(allocator) {
        material::MaterialShaderTraits traits(allocator);
        traits.blendMode = blendMode;
        traits.twoSided = twoSided;
        traits.usesOpacityMask = blendMode == BlendMode::Masked;
        traits.shadingModels = 1u << static_cast<uint32>(ShadingModel::Unlit);
        ready = artifacts.TryEmplaceBack(allocator).IsOk() &&
                material::WriteMaterialShaderTraits(traits, artifacts[0].traits).IsOk() &&
                formatArtifacts.TryEmplaceBack(allocator).IsOk() &&
                formatArtifacts[0].formatId.TryAppend(SelfTestMaterialFormat).IsOk();
        (void)shader::SetShaderFormatFactsId(context.format, SelfTestMaterialFormat);
        context.bundleState = [](void*, uint64, shader::VertexInputTypeId,
                                 const material::MaterialShaderTraitsFixed&) noexcept {
            return render::MaterialBundleState::Complete;
        };
    }

    render::RenderMaterialAdd Add() const noexcept {
        render::RenderMaterialAdd add;
        add.id = id;
        add.desc.parameters = parameters.View();
        add.desc.artifacts = artifacts.View();
        add.desc.formatArtifacts = formatArtifacts.View();
        return add;
    }

    render::RenderMaterialId id;
    Array<material::MaterialParameterInfo> parameters;
    Array<material::MaterialArtifact> artifacts;
    Array<material::MaterialFormatArtifact> formatArtifacts;
    render::RendererMaterialContext context;
    bool ready = false;
};

} // namespace sandbox
