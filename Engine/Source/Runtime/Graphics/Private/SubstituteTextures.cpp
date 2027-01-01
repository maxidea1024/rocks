#include <Graphics/SubstituteTextures.h>

namespace rocks::graphics {

namespace substitute_textures {

namespace {

constexpr uint32 ValueKinds = 3;
constexpr uint32 TexelBytes = 4;

constexpr TextureDimension Dimensions[] = {
    TextureDimension::Texture2D, TextureDimension::Texture2DArray, TextureDimension::Texture3D,
    TextureDimension::TextureCube, TextureDimension::TextureCubeArray};
constexpr PixelFormat Formats[ValueKinds] = {PixelFormat::RGBA8Unorm, PixelFormat::RGBA8Uint,
                                             PixelFormat::R32Sint};
constexpr uint8 Texels[ValueKinds] = {255, 0, 0};

static_assert(sizeof(Dimensions) / sizeof(Dimensions[0]) * ValueKinds == SubstituteTextureCount);

uint32 ShapeIndex(shader::ShaderResourceShape shape) noexcept {
    using Shape = shader::ShaderResourceShape;
    switch (shape) {
    case Shape::Texture2D:
        return 0;
    case Shape::Texture2DArray:
        return 1;
    case Shape::Texture3D:
        return 2;
    case Shape::TextureCube:
        return 3;
    case Shape::TextureCubeArray:
        return 4;
    default:
        return NoSubstituteTexture;
    }
}

uint32 ValueIndex(shader::ShaderComponentType component) noexcept {
    using Component = shader::ShaderComponentType;
    switch (component) {
    case Component::Float:
        return 0;
    case Component::Uint:
        return 1;
    case Component::Int:
        return 2;
    default:
        return NoSubstituteTexture;
    }
}

} // namespace

} // namespace substitute_textures

uint32 SubstituteTextureIndex(shader::ShaderResourceShape shape,
                              shader::ShaderComponentType component) noexcept {
    using namespace substitute_textures;
    const uint32 at = ShapeIndex(shape);
    const uint32 value = ValueIndex(component);
    return at != NoSubstituteTexture && value != NoSubstituteTexture ? at * ValueKinds + value
                                                                     : NoSubstituteTexture;
}

Result<void> SubstituteTextures::Create(Device& device) noexcept {
    using namespace substitute_textures;
    const bool cubeArrays = device.Caps().features.textureCubeArray;
    for (uint32 index = 0; index < SubstituteTextureCount; ++index) {
        TextureDesc desc;
        desc.dimension = Dimensions[index / ValueKinds];
        if (desc.dimension == TextureDimension::TextureCubeArray && !cubeArrays) {
            continue;
        }

        const uint32 value = index % ValueKinds;
        desc.width = 1;
        desc.height = 1;
        desc.format = Formats[value];
        uint8 texels[CubeFaceCount * TexelBytes] = {};
        for (uint8& texel : texels) {
            texel = Texels[value];
        }

        const usize bytes = usize{TextureSliceCount(desc)} * TexelBytes;
        auto created = device.CreateTexture(desc, Span<const uint8>(texels, bytes));
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        textures_[index] = created.Value();
    }

    return Result<void>::Success();
}

bool SubstituteTextures::Contains(TextureHandle texture) const noexcept {
    for (const TextureHandle& kept : textures_) {
        if (!(kept == TextureHandle{}) && kept == texture) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::graphics
