#include "PlumeSpriteMaterials.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <EnginePlume/PlumeSystemRuntimeData.h>
#include <GraphicsTypes/TextureDimension.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <MaterialSchema/MaterialParameterType.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <MaterialSchema/MaterialShaderTraitsFixed.h>
#include <MaterialSchema/MaterialTextureKind.h>
#include <MaterialSchema/MaterialTextureSlot.h>
#include <Plume/PlumeLimits.h>
#include <Plume/PlumeTypeId.h>
#include <PlumeRender/PlumeRenderAssetLookup.h>
#include <RenderData/RenderMaterialDesc.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Textures/TextureRenderInfo.h>

#include "PlumeRenderLog.h"

namespace rocks {

namespace {

// 항목 종류의 경고 문구 이름이다.
const char* SpriteMaterialKindName(PlumeSpriteMaterialValueKind kind) noexcept {
    switch (kind) {
    case PlumeSpriteMaterialValueKind::Scalar:
        return "scalar";
    case PlumeSpriteMaterialValueKind::Vector:
    case PlumeSpriteMaterialValueKind::Position:
        return "vector";
    case PlumeSpriteMaterialValueKind::Texture:
        break;
    }

    return "texture";
}

// 항목이 머티리얼 매개변수 종류에 들어가는가(10.18.6절 — static 종류는 셰이더가 달라 받지 않는다).
bool SpriteMaterialAccepts(PlumeSpriteMaterialValueKind kind,
                           material::MaterialParameterType type) noexcept {
    switch (kind) {
    case PlumeSpriteMaterialValueKind::Scalar:
        return type == material::MaterialParameterType::Scalar ||
               type == material::MaterialParameterType::DynamicBool;
    case PlumeSpriteMaterialValueKind::Vector:
    case PlumeSpriteMaterialValueKind::Position:
        return type == material::MaterialParameterType::Vector ||
               type == material::MaterialParameterType::DoubleVector;
    case PlumeSpriteMaterialValueKind::Texture:
        break;
    }

    return type == material::MaterialParameterType::Texture;
}

// 이름·종류가 맞는 첫 desc 매개변수 번호다(없으면 −1).
int32 FindSpriteMaterialParameter(Span<const material::MaterialParameterInfo> parameters,
                                  const PlumeSpriteMaterialEntry& entry) noexcept {
    for (usize index = 0; index < parameters.Size(); ++index) {
        if (parameters[index].name == entry.parameter &&
            SpriteMaterialAccepts(entry.kind, parameters[index].type)) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

// 수 binding의 성분 수다(vec2·vec3는 빈 성분을 1로 채운다 — NR:514–555).
uint32 SpriteMaterialComponents(PlumeTypeId type) noexcept {
    if (type == PlumeTypes::Vec2) {
        return 2;
    }

    if (type == PlumeTypes::Vec3) {
        return 3;
    }

    return 4;
}

// binding 항목의 값이다(10.18.6절 — 못 읽으면 1, 위치는 LWC tile을 더한 월드 위치이고 못 읽으면
// tile 원점).
Vec4 SpriteMaterialBoundValue(const PlumeRendererMaterialSettings& settings,
                              const PlumeRendererMaterialState& state,
                              const PlumeSpriteMaterialEntry& entry, const Vec3& lwcTile) noexcept {
    const PlumeRendererParameterValue& read = state.values[entry.read];
    const bool readable = read.state == PlumeRendererParameterState::Value;
    if (entry.kind == PlumeSpriteMaterialValueKind::Position) {
        // UE는 위치만 0으로 시작해 LWC 변환을 거친다(NR:532–541) — 못 읽으면 tile 원점, w = 1.
        const double tile = static_cast<double>(PlumeLwcTileSize);
        const float* p = read.floats;
        const double x = readable ? static_cast<double>(p[0]) : 0.0;
        const double y = readable ? static_cast<double>(p[1]) : 0.0;
        const double z = readable ? static_cast<double>(p[2]) : 0.0;
        return Vec4(static_cast<float>(x + lwcTile.x * tile),
                    static_cast<float>(y + lwcTile.y * tile),
                    static_cast<float>(z + lwcTile.z * tile), 1.0f);
    }

    if (!readable) {
        return Vec4(1.0f, 1.0f, 1.0f, 1.0f);
    }

    const float* f = read.floats;
    switch (entry.kind) {
    case PlumeSpriteMaterialValueKind::Scalar:
        return Vec4(f[0], 0.0f, 0.0f, 0.0f);
    case PlumeSpriteMaterialValueKind::Position:
    case PlumeSpriteMaterialValueKind::Vector:
    case PlumeSpriteMaterialValueKind::Texture:
        break;
    }

    const uint32 components = SpriteMaterialComponents(settings.valueBindings[entry.read].type);
    return Vec4(f[0], f[1], components > 2 ? f[2] : 1.0f, components > 3 ? f[3] : 1.0f);
}

// 머티리얼이 그 Texture 매개변수를 읽는 slot의 종류다(어느 artifact에도 없으면 None — 읽지 않는
// 매개변수라 종류 조건이 없다).
material::MaterialTextureKind SpriteMaterialTextureKind(const render::RenderMaterialDesc& desc,
                                                        uint32 parameter) noexcept {
    for (const material::MaterialArtifact& artifact : desc.artifacts) {
        for (const material::MaterialTextureSlot& slot : artifact.textures) {
            if (slot.parameter == parameter) {
                return slot.kind;
            }
        }
    }

    return material::MaterialTextureKind::None;
}

// 텍스처가 매개변수 slot 종류에 묶일 수 있는가(RenderParticleMaterialOverride — 종류가 같아야
// 한다).
bool SpriteMaterialTextureFits(material::MaterialTextureKind kind,
                               const TextureRenderInfo& info) noexcept {
    if (!ReadsAsFloat(info)) {
        return false;
    }

    switch (kind) {
    case material::MaterialTextureKind::None:
        return true;
    case material::MaterialTextureKind::Texture2D:
        return info.dimension == graphics::TextureDimension::Texture2D;
    case material::MaterialTextureKind::TextureCube:
        return info.dimension == graphics::TextureDimension::TextureCube;
    case material::MaterialTextureKind::Texture2DArray:
        return info.dimension == graphics::TextureDimension::Texture2DArray;
    case material::MaterialTextureKind::TextureCubeArray:
        return info.dimension == graphics::TextureDimension::TextureCubeArray;
    case material::MaterialTextureKind::Texture3D:
        return info.dimension == graphics::TextureDimension::Texture3D;
    case material::MaterialTextureKind::External:
    case material::MaterialTextureKind::SparseVolumeTexture:
    case material::MaterialTextureKind::RuntimeVirtualTexture:
        break;
    }

    return false;
}

// 텍스처의 원래 크기다(RenderTextureExtent 규칙 — z는 배열 층 수·볼륨 깊이, 나머지 1).
render::RenderTextureExtent SpriteMaterialExtent(const TextureRenderInfo& info) noexcept {
    const bool volume = info.dimension == graphics::TextureDimension::Texture3D;
    const bool array = info.dimension == graphics::TextureDimension::Texture2DArray ||
                       info.dimension == graphics::TextureDimension::TextureCubeArray;
    return {info.width, info.height, volume ? info.depth : array ? info.slices : 1u};
}

// 렌더러 상태의 머티리얼 사본이다(Sprite·Ribbon — 다른 종류는 아직 묶음 머티리얼이 없어 null).
const PlumeRendererMaterialSettings*
PlumeRendererMaterialOf(const PlumeSystemRuntimeData& data,
                        const PlumeRendererState& state) noexcept {
    switch (state.kind) {
    case PlumeRendererKind::Sprite:
        return &data.spriteRenderers[state.index].material;
    case PlumeRendererKind::Ribbon:
        return &data.ribbonRenderers[state.index].material;
    case PlumeRendererKind::Mesh:
    case PlumeRendererKind::Light:
        break;
    }

    return nullptr;
}

// 항목 index의 경고를 한 번만 남긴다(bit가 이미 섰으면 거짓).
bool SpriteMaterialFirstWarning(PlumeRendererMaterialState& state, usize index,
                                uint8 bit) noexcept {
    if ((state.flags[index] & bit) != 0) {
        return false;
    }

    state.flags[index] = static_cast<uint8>(state.flags[index] | bit);
    return true;
}

// 항목 하나의 덮어쓰기를 만든다(뺄 항목이면 거짓 — 경고는 여기서 남긴다).
bool MakeSpriteMaterialOverride(const PlumeRendererMaterialSettings& settings,
                                PlumeRendererKind kind, PlumeRendererMaterialState& state,
                                usize index, const render::RenderMaterialDesc& desc,
                                const Vec3& lwcTile, const RenderSceneSubsystem& scene,
                                RenderPrimitiveId primitive, StringView system, uint32 renderer,
                                render::RenderParticleMaterialOverride& out) noexcept {
    const PlumeSpriteMaterialEntry& entry = settings.entries[index];
    const StringView name = settings.entryNames[index].View();
    out = render::RenderParticleMaterialOverride{};
    out.parameter = static_cast<uint32>(state.parameters[index]);
    if (entry.kind == PlumeSpriteMaterialValueKind::Texture) {
        // 값이 없거나 Ready가 아니면 덮지 않는다(부모 머티리얼 기본값 — UE 같은 함수).
        TextureRenderInfo info;
        // 칸 번호가 아니라 에셋으로 묶음이 지금 답하는 칸에서 찾는다(옛 묶음을 보여 주는
        // 동안·보내기 실패 뒤에도 다른 텍스처를 싣지 않는다 — 10.21.3절).
        if (!scene.FindParticleTexture(primitive, state.slot, state.textureAssets[index], info)) {
            return false;
        }

        if (!SpriteMaterialTextureFits(SpriteMaterialTextureKind(desc, out.parameter), info)) {
            if (SpriteMaterialFirstWarning(state, index, PlumeRendererMaterialWarnedTextureKind)) {
                Log::Warning(
                    LogPlumeRender,
                    "Plume system {System} {RendererKind} renderer {Renderer} material texture "
                    "parameter {Parameter} gets a texture of another kind; the override "
                    "is not applied",
                    system, PlumeRendererKindName(kind), renderer, name);
            }

            return false;
        }

        out.texture = render::RenderTextureRef{info.handle.slot};
        out.textureExtent = SpriteMaterialExtent(info);
        return true;
    }

    out.value =
        entry.bound ? SpriteMaterialBoundValue(settings, state, entry, lwcTile) : entry.value;
    if (math::IsFinite(out.value.x) && math::IsFinite(out.value.y) && math::IsFinite(out.value.z) &&
        math::IsFinite(out.value.w)) {
        return true;
    }

    if (SpriteMaterialFirstWarning(state, index, PlumeRendererMaterialWarnedValue)) {
        Log::Warning(LogPlumeRender,
                     "Plume system {System} {RendererKind} renderer {Renderer} material parameter "
                     "{Parameter} value is not finite; the override is not applied",
                     system, PlumeRendererKindName(kind), renderer, name);
    }

    return false;
}

} // namespace

Result<void> PlumeCollectRendererMaterialResources(
    const PlumeSystemRuntimeData& data, const PlumeRenderAssetLookup& lookup, StringView system,
    Span<PlumeRendererState> states, Array<SceneMaterialRef>& materials, Array<AssetId>& textures,
    Array<PlumeResourceGroupRange>& groups) noexcept {
    materials.Clear();
    textures.Clear();
    groups.Clear();
    if (auto reserved = materials.TryReserve(states.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = groups.TryReserve(states.Size()); !reserved) {
        return reserved;
    }

    for (PlumeRendererState& state : states) {
        // 묶음은 렌더러 상태마다 하나다(묶음 번호 = 상태 번호). Sprite·Ribbon이 머티리얼 하나와
        // 텍스처를 담는다(Mesh 칸은 PlumeCollectMeshResources, Light 묶음은 빈다).
        (void)groups.TryPushBack(PlumeResourceGroupRange{});
        PlumeResourceGroupRange& group = groups.Last();
        group.materialBegin = static_cast<uint32>(materials.Size());
        group.textureBegin = static_cast<uint32>(textures.Size());
        const PlumeRendererMaterialSettings* found = PlumeRendererMaterialOf(data, state);
        if (found == nullptr) {
            continue;
        }

        const PlumeRendererMaterialSettings& settings = *found;
        PlumeRendererMaterialState& material = state.material;
        // User 값이 머티리얼이면 먼저다(UE GetUsedMaterials). 쓸 수 없는 값은 알리고 렌더러
        // material을 쓴다.
        AssetId asset;
        if (material.user.wrongSpace) {
            if (!material.userWarned) {
                material.userWarned = true;
                Log::Warning(
                    LogPlumeRender,
                    "Plume system {System} {RendererKind} renderer {Renderer} User material "
                    "{Binding} holds an object of another object space; the renderer "
                    "material is used",
                    system, PlumeRendererKindName(state.kind), state.index,
                    settings.userBinding.View());
            }
        } else if (!material.user.handle.IsNull()) {
            asset = lookup.MaterialAsset(material.user.handle);
            if (asset.IsNull() && !material.userMaterialWarned) {
                material.userMaterialWarned = true;
                Log::Warning(
                    LogPlumeRender,
                    "Plume system {System} {RendererKind} renderer {Renderer} User material "
                    "{Binding} is not a material asset; the renderer material is used",
                    system, PlumeRendererKindName(state.kind), state.index,
                    settings.userBinding.View());
            }
        }

        if (asset.IsNull() && !settings.material.IsNull()) {
            asset = lookup.MaterialAsset(settings.material);
            if (asset.IsNull() && !material.rendererMaterialWarned) {
                material.rendererMaterialWarned = true;
                Log::Warning(
                    LogPlumeRender,
                    "Plume system {System} {RendererKind} renderer {Renderer} material is not a "
                    "material asset; it is drawn with the default material",
                    system, PlumeRendererKindName(state.kind), state.index);
            }
        }

        material.asset = asset;
        (void)materials.TryPushBack(SceneMaterialRef(asset));
        group.materialCount = 1;
        for (usize index = 0; index < settings.entries.Size(); ++index) {
            const PlumeSpriteMaterialEntry& entry = settings.entries[index];
            material.textureAssets[index] = AssetId();
            if (entry.kind != PlumeSpriteMaterialValueKind::Texture) {
                continue;
            }

            ObjectHandle object = entry.texture;
            bool wrongSpace = false;
            if (entry.bound) {
                const PlumeUserObjectValue& value = material.objects[entry.read];
                object = value.handle;
                wrongSpace = value.wrongSpace;
            }

            const AssetId texture = object.IsNull() ? AssetId() : lookup.TextureAsset(object);
            if (wrongSpace || (!object.IsNull() && texture.IsNull())) {
                if (SpriteMaterialFirstWarning(material, index,
                                               PlumeRendererMaterialWarnedTexture)) {
                    Log::Warning(
                        LogPlumeRender,
                        "Plume system {System} {RendererKind} renderer {Renderer} material "
                        "texture parameter {Parameter} value is not a texture asset; "
                        "the override is not applied",
                        system, PlumeRendererKindName(state.kind), state.index,
                        settings.entryNames[index].View());
                }

                continue;
            }

            if (texture.IsNull()) {
                continue;
            }

            material.textureAssets[index] = texture;
            if (auto pushed = textures.TryPushBack(texture); !pushed) {
                return pushed;
            }

            ++group.textureCount;
        }
    }

    return Result<void>::Success();
}

bool PlumeSpriteMaterialBlend(const MaterialRenderInfo& info, BlendMode& out) noexcept {
    if (info.desc == nullptr || info.desc->artifacts.IsEmpty()) {
        return false;
    }

    material::MaterialShaderTraitsFixed traits;
    usize consumed = 0;
    if (!material::ReadMaterialShaderTraitsFixed(info.desc->artifacts[0].traits.View(), traits,
                                                 consumed)) {
        return false;
    }

    out = traits.blendMode;
    return true;
}

Result<void>
PlumeAppendRendererMaterialOverrides(const PlumeRendererMaterialSettings& settings,
                                     PlumeRendererState& state, const MaterialRenderInfo& info,
                                     const Vec3& lwcTile, const RenderSceneSubsystem& scene,
                                     RenderPrimitiveId primitive, StringView system,
                                     Array<render::RenderParticleMaterialOverride>& out) noexcept {
    PlumeRendererMaterialState& material = state.material;
    if (info.desc == nullptr || settings.entries.IsEmpty()) {
        return Result<void>::Success();
    }

    // 머티리얼 판이 바뀌었으면 이름을 다시 찾는다(못 찾은 항목은 렌더러·항목마다 Warning 한 번).
    if (material.revision != info.revision) {
        for (usize index = 0; index < settings.entries.Size(); ++index) {
            const PlumeSpriteMaterialEntry& entry = settings.entries[index];
            material.parameters[index] = FindSpriteMaterialParameter(info.desc->parameters, entry);
            if (material.parameters[index] < 0 &&
                SpriteMaterialFirstWarning(material, index, PlumeRendererMaterialWarnedParameter)) {
                Log::Warning(
                    LogPlumeRender,
                    "Plume system {System} {RendererKind} renderer {Renderer} material has no "
                    "{Kind} parameter named {Parameter}; the override is not applied",
                    system, PlumeRendererKindName(state.kind), state.index,
                    SpriteMaterialKindName(entry.kind), settings.entryNames[index].View());
            }
        }

        material.revision = info.revision;
    }

    const usize first = out.Size();
    for (usize index = 0; index < settings.entries.Size(); ++index) {
        if (material.parameters[index] < 0) {
            continue;
        }

        render::RenderParticleMaterialOverride value;
        if (!MakeSpriteMaterialOverride(settings, state.kind, material, index, *info.desc, lwcTile,
                                        scene, primitive, system, state.index, value)) {
            continue;
        }

        // 같은 매개변수는 나중 값이 이긴다(UE MID와 같은 결과 — 묶음에는 하나만).
        bool replaced = false;
        for (usize at = first; at < out.Size(); ++at) {
            if (out[at].parameter == value.parameter) {
                out[at] = value;
                replaced = true;
                break;
            }
        }

        if (!replaced) {
            if (auto pushed = out.TryPushBack(value); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
