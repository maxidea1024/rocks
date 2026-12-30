#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorAssetOpen.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Object/AssetId.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

namespace rocks {

// texture(Texture2D 패키지)를 열고 원본의 bulk를 읽지 않은 채 패키지와 함께 use에 넘긴다. use는
// use(const Texture2D&, const Package&)이고 Made(Result)를 돌려준다. 넘긴 것은 부르는 동안만
// 유효하다.
//
// 오류: TerrainEditorOpenAsset의 오류, Texture2D가 아니면 InvalidArgument, 원본 없이 쿠킹한
// 데이터만 있으면 NotFound(UE도 쓰지 않는다), use의 오류.
template <class Made, class Use>
Made VisitTerrainEditorTexture(editor::EditorWorldServices& services, const AssetId& texture,
                               const Use& use) noexcept {
    auto opened = TerrainEditorOpenAsset(services, texture);
    if (!opened) {
        return Made::Failure(opened.Error());
    }

    EditorPackageSet& set = *opened.Value().set;
    // 패치는 지형 World의 객체를 읽는 중에 텍스처를 묻는다(TerrainPatchSet).
    ObjectAccessScope scope(set.Access());
    auto asset = set.Registry().Resolve<Texture2D>(set.Access(), opened.Value().representative);
    if (!asset) {
        return Made::Failure(TerrainEditorAssetClassError(asset.Error()));
    }

    auto package = set.Registry().Resolve<Package>(set.Access(), opened.Value().package);
    if (!package) {
        return Made::Failure(package.Error());
    }

    auto value = asset.Value().Get();
    auto owner = package.Value().Get();
    if (!value || !owner) {
        return Made::Failure(!value ? value.Error() : owner.Error());
    }

    const Texture2D& source = *value.Value();
    if (source.source.format == TextureSourceFormat::Invalid) {
        return Made::Failure(ErrorCode::NotFound);
    }

    return use(source, *owner.Value());
}

// texture(Texture2D 패키지)를 열고 원본의 bulk byte와 함께 use에 넘긴다. use는
// use(const Texture2D&, Span<const uint8>)이고 Made(Result)를 돌려준다. 넘긴 것은 부르는 동안만
// 유효하다. 붓 그림, spline 변조, 패치 텍스처가 함께 쓴다.
//
// 사용 예:
//   const auto decode = [&](const Texture2D& value, Span<const uint8> bulk) noexcept {
//       return DecodeTerrainBrushImage(value.source, TextureSourceGammaOf(value), bulk, channel);
//   };
//   auto image = ReadTerrainEditorTexture<Result<SharedPtr<const TerrainBrushImage>>>(
//       services, texture, decode);
//
// 오류: VisitTerrainEditorTexture의 오류, bulk를 읽지 못한 오류.
template <class Made, class Use>
Made ReadTerrainEditorTexture(editor::EditorWorldServices& services, const AssetId& texture,
                              const Use& use) noexcept {
    return VisitTerrainEditorTexture<Made>(
        services, texture, [&use](const Texture2D& value, const Package& package) noexcept -> Made {
            auto bulk = package.BulkBytes(value.source.bulk);
            return bulk ? use(value, bulk.Value()) : Made::Failure(bulk.Error());
        });
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
