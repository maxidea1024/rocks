#include <WorldIntegration/Materials/MaterialTextureTable.h>

#include <Core/Diagnostics/Log.h>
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

// type parameter의 표를 만든다(공개 함수 둘의 공통 규칙). accept(index, chosen, fallback)가
// 거짓이면 그 override를 쓰지 않는다.
template <class Accept>
Result<void> BuildTable(material::MaterialParameterType type, Span<const ObjectHandle> base,
                        Span<const ObjectHandle> parameterTextures,
                        Array<material::MaterialParameterInfo>& parameters,
                        Array<ObjectHandle>& table, Accept&& accept) noexcept {
    table.Clear();
    if (auto copied = table.TryAppend(base); !copied) {
        return copied;
    }

    for (usize index = 0; index < parameters.Size() && index < parameterTextures.Size(); ++index) {
        material::MaterialParameterInfo& parameter = parameters[index];
        if (parameter.type != type || parameter.texture >= base.Size()) {
            continue;
        }

        const ObjectHandle chosen = parameterTextures[index];
        const ObjectHandle fallback = base[parameter.texture];
        if (chosen.IsNull() || chosen == fallback || !accept(index, chosen, fallback)) {
            continue;
        }

        if (auto pushed = table.TryPushBack(chosen); !pushed) {
            return pushed;
        }

        parameter.texture = static_cast<uint32>(table.Size() - 1);
    }

    return Result<void>::Success();
}

} // namespace

Result<void> BuildMaterialTextureTable(ObjectRegistry& registry, const ObjectAccessContext& access,
                                       Span<const ObjectHandle> baseTextures,
                                       Span<const ObjectHandle> parameterTextures,
                                       Array<material::MaterialParameterInfo>& parameters,
                                       Array<ObjectHandle>& table) noexcept {
    const auto sameKind = [&](usize index, ObjectHandle chosen, ObjectHandle fallback) noexcept {
        if (KindOf(registry, access, chosen) == KindOf(registry, access, fallback)) {
            return true;
        }

        Log::Error(LogMaterialTextureTable,
                   "Material parameter #{Parameter} overrides a texture of another kind; the root "
                   "texture is used",
                   static_cast<uint64>(index));
        return false;
    };
    return BuildTable(material::MaterialParameterType::Texture, baseTextures, parameterTextures,
                      parameters, table, sameKind);
}

Result<void> BuildMaterialSparseVolumeTextureTable(
    Span<const ObjectHandle> baseSparseVolumeTextures, Span<const ObjectHandle> parameterTextures,
    Array<material::MaterialParameterInfo>& parameters, Array<ObjectHandle>& table) noexcept {
    return BuildTable(material::MaterialParameterType::SparseVolumeTexture,
                      baseSparseVolumeTextures, parameterTextures, parameters, table,
                      [](usize, ObjectHandle, ObjectHandle) noexcept { return true; });
}

Result<void> BuildMaterialVirtualTextureTable(Span<const ObjectHandle> baseVirtualTextures,
                                              Span<const ObjectHandle> parameterTextures,
                                              Array<material::MaterialParameterInfo>& parameters,
                                              Array<ObjectHandle>& table) noexcept {
    return BuildTable(material::MaterialParameterType::RuntimeVirtualTexture, baseVirtualTextures,
                      parameterTextures, parameters, table,
                      [](usize, ObjectHandle, ObjectHandle) noexcept { return true; });
}

} // namespace rocks
