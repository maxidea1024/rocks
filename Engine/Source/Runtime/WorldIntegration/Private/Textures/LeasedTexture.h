#pragma once

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Object/ObjectRegistry.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <Texture/TextureLightProfile.generated.h>
#include <Texture/TextureLightProfile.h>

namespace rocks {

// lease의 대표 텍스처와 그 패키지를 열어 fn(texture, package, profile)을 부른다. 셋은 fn 안에서만
// 유효하다. profile은 대표 객체가 TextureLightProfile일 때만 null이 아니다. fn은 noexcept이고
// 돌려주는 값이 없다. 오류: AssetManager::With의 오류, 객체 접근 오류.
template <class Fn>
Result<void> WithLeasedTexture(AssetManager& manager, const AssetLease& lease, Fn&& fn) noexcept {
    Result<void> result = Result<void>::Success();
    auto opened = manager.With(lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = manager.Registry();
        const ObjectAccessContext access = registry.OwnerAccess();
        auto texture = registry.Resolve<Texture>(access, object);
        auto profile = registry.Resolve<TextureLightProfile>(access, object);
        auto package = registry.Resolve<Package>(access, lease.Package());
        if (!texture || !package) {
            result = Result<void>::Failure(!texture ? texture.Error() : package.Error());
            return;
        }

        auto textureValue = texture.Value().Get();
        auto packageValue = package.Value().Get();
        if (!textureValue || !packageValue) {
            result =
                Result<void>::Failure(!textureValue ? textureValue.Error() : packageValue.Error());
            return;
        }

        // TextureLightProfile이 아니면 Resolve가 형식 불일치로 실패한다(profile 없음).
        const TextureLightProfile* profileValue = nullptr;
        if (profile) {
            if (auto borrowed = profile.Value().Get(); borrowed) {
                profileValue = borrowed.Value();
            }
        }

        const Package& opened = *packageValue.Value();
        fn(*textureValue.Value(), opened, profileValue);
    });
    return opened ? Move(result) : Move(opened);
}

// ref의 byte가 스트리밍 sidecar에 있는지다. 에디터 패키지처럼 자리를 모르는 bulk는 패키지에서
// 읽으므로 거짓이다.
inline bool IsStreamingSidecar(const Package& package, const BulkDataRef& ref) noexcept {
    auto slot = package.BulkSlot(ref);
    return slot && slot.Value().streamed && slot.Value().file == SidecarKind::Streaming;
}

} // namespace rocks
