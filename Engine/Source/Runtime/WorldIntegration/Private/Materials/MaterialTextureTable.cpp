#include <WorldIntegration/Materials/MaterialTextureTable.h>

#include <Core/Diagnostics/Log.h>
#include <Material/Material.h>
#include <Object/ObjectRegistry.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

namespace rocks {

namespace {

inline constexpr LogCategory LogMaterialTextureTable{"WorldIntegration.Materials"};

// 텍스처 객체의 종류다(클래스 — 쿠킹 전 편집 패키지에서도 같다).
enum class TextureKind : uint8 {
    None,
    Texture2D,
    Cube,
    Array2D,
    CubeArray,
    Volume
};

TextureKind KindOf(ObjectRegistry& registry, const ObjectAccessContext& access,
                   ObjectHandle texture) noexcept {
    if (texture.IsNull()) {
        return TextureKind::None;
    }

    if (registry.Resolve<TextureCube>(access, texture)) {
        return TextureKind::Cube;
    }

    if (registry.Resolve<Texture2DArray>(access, texture)) {
        return TextureKind::Array2D;
    }

    if (registry.Resolve<TextureCubeArray>(access, texture)) {
        return TextureKind::CubeArray;
    }

    if (registry.Resolve<VolumeTexture>(access, texture)) {
        return TextureKind::Volume;
    }

    return TextureKind::Texture2D;
}

} // namespace

Result<void> BuildMaterialTextureTable(ObjectRegistry& registry, const ObjectAccessContext& access,
                                       const Material& root,
                                       Span<const ObjectHandle> parameterTextures,
                                       Array<material::MaterialParameterInfo>& parameters,
                                       Array<ObjectHandle>& table) noexcept {
    table.Clear();
    const usize rootCount = root.referencedTextures.Size();
    if (auto reserved = table.TryEnsureCapacity(rootCount); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < rootCount; ++index) {
        (void)table.TryPushBack(root.referencedTextures[index]);
    }

    for (usize index = 0; index < parameters.Size() && index < parameterTextures.Size(); ++index) {
        material::MaterialParameterInfo& parameter = parameters[index];
        if (parameter.type != material::MaterialParameterType::Texture ||
            parameter.texture >= rootCount) {
            continue;
        }

        const ObjectHandle chosen = parameterTextures[index];
        const ObjectHandle fallback = table[parameter.texture];
        if (chosen.IsNull() || chosen == fallback) {
            continue;
        }

        if (KindOf(registry, access, chosen) != KindOf(registry, access, fallback)) {
            Log::Error(LogMaterialTextureTable,
                       "Material parameter #{Parameter} overrides a texture of another kind; the "
                       "root texture is used",
                       static_cast<uint64>(index));
            continue;
        }

        if (auto pushed = table.TryPushBack(chosen); !pushed) {
            return pushed;
        }

        parameter.texture = static_cast<uint32>(table.Size() - 1);
    }

    return Result<void>::Success();
}

} // namespace rocks
