#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>
#include <TerrainTools/World/TerrainOpenedAsset.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

namespace rocks {

// 연 패키지의 Texture2D representative를 원본의 bulk를 읽지 않은 채 패키지와 함께 use에 넘긴다.
// use는 use(const Texture2D&, const Package&)이고 Made(Result)를 돌려준다. 넘긴 것은 부르는 동안만
// 유효하다. registry와 다른 문맥(지형 World의 객체를 읽는 중)에서 불러도 된다.
//
// 오류: Texture2D가 아니면 InvalidArgument, 원본 없이 쿠킹한 데이터만 있으면 NotFound(UE도 쓰지
// 않는다), 객체를 풀지 못한 오류, use의 오류.
template <class Made, class Use>
Made VisitTerrainTexture(ObjectRegistry& registry, const ObjectAccessContext& access,
                         ObjectHandle package, ObjectHandle representative,
                         const Use& use) noexcept {
    ObjectAccessScope scope(access);
    auto asset = registry.Resolve<Texture2D>(access, representative);
    if (!asset) {
        return Made::Failure(TerrainAssetClassError(asset.Error()));
    }

    auto container = registry.Resolve<Package>(access, package);
    if (!container) {
        return Made::Failure(container.Error());
    }

    auto value = asset.Value().Get();
    auto owner = container.Value().Get();
    if (!value || !owner) {
        return Made::Failure(!value ? value.Error() : owner.Error());
    }

    const Texture2D& source = *value.Value();
    if (source.source.format == TextureSourceFormat::Invalid) {
        return Made::Failure(ErrorCode::NotFound);
    }

    return use(source, *owner.Value());
}

// VisitTerrainTexture에 더해 원본의 bulk byte를 읽어 use(const Texture2D&, Span<const uint8>)에
// 넘긴다. 붓 그림, spline 변조, 패치 텍스처가 함께 쓴다.
//
// 사용 예:
//   const auto decode = [&](const Texture2D& value, Span<const uint8> bulk) noexcept {
//       return DecodeTerrainTextureStrips(value.source, TextureSourceGammaOf(value), bulk, keep);
//   };
//   auto read = ReadTerrainTexture<Result<void>>(set.Registry(), set.Access(), opened.package,
//                                                opened.representative, decode);
//
// 오류: VisitTerrainTexture의 오류, bulk를 읽지 못한 오류.
template <class Made, class Use>
Made ReadTerrainTexture(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle package, ObjectHandle representative,
                        const Use& use) noexcept {
    return VisitTerrainTexture<Made>(
        registry, access, package, representative,
        [&use](const Texture2D& value, const Package& owner) noexcept -> Made {
            auto bulk = owner.BulkBytes(value.source.bulk);
            return bulk ? use(value, bulk.Value()) : Made::Failure(bulk.Error());
        });
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
