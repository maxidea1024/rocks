#include <MaterialCook/ReadMaterialTextureFacts.h>

#include <MaterialCook/MaterialTextureKind.h>
#include <Texture/RenderTargetTexture.generated.h>
#include <Texture/RenderTargetTexture.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

namespace rocks {

namespace {

// render target의 사실이다. sRGB인지는 형식이 정한다(srgb 필드는 저장할 때 형식에 맞춰지므로 편집
// 중에는 옛 값일 수 있다).
void ReadRenderTargetFacts(const RenderTargetTexture& target, TextureDimension dimension,
                           material::MaterialTextureFacts& facts) noexcept {
    facts.srgb = target.targetFormat == RenderTargetTextureFormat::RGBA8Srgb;
    facts.integerFormat = IsIntegerRenderTargetFormat(target.targetFormat);
    facts.virtualTexture = false;
    TextureSamplerSettings sampler;
    ReadRenderTargetAddress(target, dimension, sampler);
    facts.address[0] = sampler.addressU;
    facts.address[1] = sampler.addressV;
    facts.address[2] = sampler.addressW;
}

} // namespace

Result<bool> ReadMaterialTextureFacts(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      Guid asset, ObjectHandle texture,
                                      material::MaterialTextureFacts& out) noexcept {
    auto type = registry.AcquireType(access, texture);
    if (!type) {
        return Result<bool>::Failure(type.Error());
    }

    material::MaterialTextureFacts facts;
    facts.asset = asset;
    if (!MaterialTextureKindOf(type.Value(), facts.kind)) {
        return Result<bool>::Success(false);
    }

    auto borrow = registry.Resolve<Texture>(access, texture);
    auto pointer = borrow ? borrow.Value().Get() : Result<Texture*>::Failure(borrow.Error());
    if (!pointer) {
        return Result<bool>::Failure(pointer.Error());
    }

    const Texture& source = *pointer.Value();
    facts.compression = source.compressionSettings;
    facts.lodGroup = source.lodGroup;
    facts.srgb = source.srgb != 0;
    facts.virtualTexture = source.virtualTextureStreaming != 0;
    if (TextureDimension dimension = TextureDimension::Texture2D;
        RenderTargetDimensionOf(type.Value(), dimension)) {
        ReadRenderTargetFacts(static_cast<const RenderTargetTexture&>(source), dimension, facts);
        out = facts;
        return Result<bool>::Success(true);
    }

    // 주소 모드는 클래스마다 다르다(2D X·Y, 배열 X·Y·Z, 볼륨 한 값, 큐브는 기본 Wrap).
    if (facts.kind == material::IrTextureKind::Texture2D) {
        const Texture2D& flat = static_cast<const Texture2D&>(source);
        facts.address[0] = flat.addressX;
        facts.address[1] = flat.addressY;
    } else if (facts.kind == material::IrTextureKind::Texture2DArray) {
        const Texture2DArray& layered = static_cast<const Texture2DArray&>(source);
        facts.address[0] = layered.addressX;
        facts.address[1] = layered.addressY;
        facts.address[2] = layered.addressZ;
    } else if (facts.kind == material::IrTextureKind::Texture3D) {
        const VolumeTexture& volume = static_cast<const VolumeTexture&>(source);
        facts.address[0] = volume.addressMode;
        facts.address[1] = volume.addressMode;
        facts.address[2] = volume.addressMode;
    }

    out = facts;
    return Result<bool>::Success(true);
}

} // namespace rocks
