#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorAssetOpen.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Object/AssetId.h>
#include <TerrainTools/Textures/TerrainTextureReading.h>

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

    const TerrainOpenedAsset& asset = opened.Value();
    return VisitTerrainTexture<Made>(asset.set->Registry(), asset.set->Access(), asset.package,
                                     asset.representative, use);
}

// texture(Texture2D 패키지)를 열고 원본의 bulk byte와 함께 use에 넘긴다. use는
// use(const Texture2D&, Span<const uint8>)이고 Made(Result)를 돌려준다. 넘긴 것은 부르는 동안만
// 유효하다. 붓 그림과 패치 텍스처가 함께 쓴다(spline 변조는 ReadTerrainTexture를 바로 쓴다).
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
    auto opened = TerrainEditorOpenAsset(services, texture);
    if (!opened) {
        return Made::Failure(opened.Error());
    }

    const TerrainOpenedAsset& asset = opened.Value();
    return ReadTerrainTexture<Made>(asset.set->Registry(), asset.set->Access(), asset.package,
                                    asset.representative, use);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
