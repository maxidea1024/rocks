#include <MaterialCook/ReadMaterialTextureFacts.h>

#include <MaterialCook/MaterialTextureKind.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

namespace rocks {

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
