#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPlatformShaders.h"

#include <MaterialSchema/MaterialTraitEnums.h>
#include <MaterialSchema/MaterialTraitsDesc.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <UiRender/UiShaderTypes.h>

namespace rocks::editor {

namespace {

using enum MaterialPlatformStage;
using render::StaticMeshVertexInputName;

constexpr TextLiteral DecalShaderText = Loc("MaterialEditor.PlatformStats.Decal", "Decal");

constexpr shader::MaterialShaderSlot MeshPixelSlot(shader::VertexInputTypeId vertexInput) noexcept {
    return {.types = {render::LayeredGBufferPixelType.hash, render::GBufferPixelType.hash,
                      render::SingleLayerWaterGBufferPixelType.hash,
                      render::SingleLayerWaterForwardPixelType.hash,
                      render::ForwardOpaquePixelType.hash, render::TranslucentPixelType.hash},
            .vertexInputType = vertexInput};
}

constexpr shader::MaterialShaderSlot
MeshVertexSlot(shader::VertexInputTypeId vertexInput) noexcept {
    return {.types = {render::LayeredGBufferVertexType.hash, render::GBufferVertexType.hash,
                      render::SingleLayerWaterVertexType.hash, render::ForwardOpaqueVertexType.hash,
                      render::TranslucentVertexType.hash},
            .vertexInputType = vertexInput};
}

constexpr MaterialPlatformShader UnlitSurfaceShaders[] = {
    {Pixel, Loc("MaterialEditor.PlatformStats.StationarySurface", "Stationary surface"),
     Loc("MaterialEditor.PlatformStats.UnlitPixelDescription", "Base pass pixel shader, unlit"),
     MeshPixelSlot(StaticMeshVertexInputName.hash)},
};

constexpr MaterialPlatformShader LitSurfaceShaders[] = {
    {Pixel, Loc("MaterialEditor.PlatformStats.LitObject", "Dynamically lit object"),
     Loc("MaterialEditor.PlatformStats.LitPixelDescription",
         "Base pass pixel shader with dynamic lighting"),
     MeshPixelSlot(StaticMeshVertexInputName.hash)},
};

// 정점 입력마다의 행이다. 머티리얼이 쓰는 입력의 행만 보인다(StaticMesh는 늘 보인다).
constexpr MaterialPlatformShader SurfaceVertexShaders[] = {
    {Vertex, Loc("MaterialEditor.PlatformStats.StaticMesh", "Static Mesh"),
     Loc("MaterialEditor.PlatformStats.StaticMeshDescription",
         "Base pass vertex shader for static meshes"),
     MeshVertexSlot(StaticMeshVertexInputName.hash)},
    {Vertex, Loc("MaterialEditor.PlatformStats.SkeletalMesh", "Skeletal Mesh"),
     Loc("MaterialEditor.PlatformStats.SkeletalMeshDescription",
         "Base pass vertex shader for skeletal meshes"),
     MeshVertexSlot(render::SkinnedMeshVertexInputName.hash)},
    {Vertex, Loc("MaterialEditor.PlatformStats.SkinnedCloth", "Skinned Cloth"),
     Loc("MaterialEditor.PlatformStats.SkinnedClothDescription",
         "Base pass vertex shader for the cloth of skeletal meshes"),
     MeshVertexSlot(render::SkinnedMeshClothVertexInputName.hash)},
    {Vertex, Loc("MaterialEditor.PlatformStats.Terrain", "Terrain"),
     Loc("MaterialEditor.PlatformStats.TerrainDescription", "Base pass vertex shader for terrain"),
     MeshVertexSlot(render::TerrainVertexInputName.hash)},
};

constexpr MaterialPlatformShader DecalShaders[] = {
    {Pixel,
     DecalShaderText,
     Loc("MaterialEditor.PlatformStats.DecalPixelDescription", "Decal pixel shader"),
     {.types = {render::DeferredDecalPixelType.hash, render::DBufferDecalPixelType.hash,
                render::DeferredDecalEmissivePixelType.hash,
                render::DeferredDecalAmbientOcclusionPixelType.hash}}},
    {Vertex,
     DecalShaderText,
     Loc("MaterialEditor.PlatformStats.DecalVertexDescription", "Decal vertex shader"),
     {.types = {render::DeferredDecalVertexType.hash}}},
};

constexpr MaterialPlatformShader LightFunctionShaders[] = {
    {Pixel,
     Loc("MaterialEditor.PlatformStats.LightFunction", "Light Function"),
     Loc("MaterialEditor.PlatformStats.LightFunctionDescription",
         "Pixel shader that draws the light function into its atlas"),
     {.types = {render::LightFunctionAtlasPixelType.hash}}},
};

constexpr MaterialPlatformShader VolumeShaders[] = {
    {Pixel,
     Loc("MaterialEditor.PlatformStats.VolumetricFog", "Volumetric Fog"),
     Loc("MaterialEditor.PlatformStats.VolumetricFogDescription",
         "Pixel shader that writes the volume into the volumetric fog"),
     {.types = {render::VolumetricFogVoxelizePixelType.hash},
      .vertexInputType = StaticMeshVertexInputName.hash}},
    {Pixel,
     Loc("MaterialEditor.PlatformStats.VolumetricCloud", "Volumetric Cloud"),
     Loc("MaterialEditor.PlatformStats.VolumetricCloudDescription",
         "Pixel shader that traces the clouds"),
     {.types = {render::VolumetricCloudTracePixelType.hash}}},
    {Compute,
     Loc("MaterialEditor.PlatformStats.HeterogeneousVolume", "Heterogeneous Volume"),
     Loc("MaterialEditor.PlatformStats.HeterogeneousVolumeDescription",
         "Compute shader that lights the heterogeneous volume"),
     {.types = {render::HeterogeneousVolumeSingleScatteringComputeType.hash}}},
};

constexpr MaterialPlatformShader PostProcessShaders[] = {
    {Pixel,
     Loc("MaterialEditor.PlatformStats.PostProcess", "Post Process"),
     Loc("MaterialEditor.PlatformStats.PostProcessDescription", "Post process pixel shader"),
     {.types = {render::PostMaterialPixelType.hash}}},
};

constexpr MaterialPlatformShader UiShaders[] = {
    {Pixel,
     Loc("MaterialEditor.PlatformStats.UiPixel", "UI Pixel Shader"),
     Loc("MaterialEditor.PlatformStats.UiPixelDescription", "User interface pixel shader"),
     {.types = {ui::UiMaterialPixelType.hash}}},
    {Vertex,
     Loc("MaterialEditor.PlatformStats.UiVertex", "UI Vertex Shader"),
     Loc("MaterialEditor.PlatformStats.UiVertexDescription", "User interface vertex shader"),
     {.types = {ui::UiMaterialVertexType.hash}}},
};

bool ContainsInput(Span<const shader::VertexInputTypeId> inputs,
                   shader::VertexInputTypeId input) noexcept {
    for (const shader::VertexInputTypeId item : inputs) {
        if (item == input) {
            return true;
        }
    }

    return false;
}

Result<void> AppendShaders(Span<const MaterialPlatformShader> from,
                           Array<MaterialPlatformShader>& out) noexcept {
    for (const MaterialPlatformShader& item : from) {
        if (auto added = out.TryPushBack(item); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AppendSurfaceShaders(const material::MaterialTraitsDesc& traits,
                                  Span<const shader::VertexInputTypeId> inputs,
                                  Array<MaterialPlatformShader>& out) noexcept {
    const bool isUnlit = traits.shadingModel == material::ShadingModelPreset::Unlit;
    if (auto added = AppendShaders(isUnlit ? Span<const MaterialPlatformShader>(UnlitSurfaceShaders)
                                           : Span<const MaterialPlatformShader>(LitSurfaceShaders),
                                   out);
        !added) {
        return added;
    }

    for (const MaterialPlatformShader& item : SurfaceVertexShaders) {
        const shader::VertexInputTypeId input = item.slot.vertexInputType;
        MaterialPlatformShader row = item;
        bool isUsed = input == StaticMeshVertexInputName.hash || ContainsInput(inputs, input);
        // morph만 쓰는 머티리얼도 스켈레탈 메시의 행이다.
        if (!isUsed && input == render::SkinnedMeshVertexInputName.hash &&
            ContainsInput(inputs, render::SkinnedMeshMorphVertexInputName.hash)) {
            row.slot.vertexInputType = render::SkinnedMeshMorphVertexInputName.hash;
            isUsed = true;
        }

        if (!isUsed) {
            continue;
        }

        if (auto added = out.TryPushBack(row); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> CollectMaterialPlatformShaders(const material::MaterialTraitsDesc& traits,
                                            Span<const shader::VertexInputTypeId> vertexInputs,
                                            Array<MaterialPlatformShader>& out) noexcept {
    out.Clear();
    switch (traits.domain) {
    case MaterialDomain::DeferredDecal:
        return AppendShaders(DecalShaders, out);
    case MaterialDomain::LightFunction:
        return AppendShaders(LightFunctionShaders, out);
    case MaterialDomain::Volume:
        return AppendShaders(VolumeShaders, out);
    case MaterialDomain::PostProcess:
        return AppendShaders(PostProcessShaders, out);
    case MaterialDomain::UserInterface:
        return AppendShaders(UiShaders, out);
    case MaterialDomain::Surface:
        break;
    }

    return AppendSurfaceShaders(traits, vertexInputs, out);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
