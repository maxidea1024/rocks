#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Color.h>
#include <Core/Result.h>
#include <Object/SoftObjectRef.h>
#include <PlantGraphTools/Surface/PlantImageSize.h>
#include <Texture/Texture.h>
#include <TextureTools/TextureSourceConvert.h>

// 띠에 넣을 원본 그림을 편집 패키지에서 읽는다(Docs/Design/Foliage 20.6절).
namespace rocks::plant {

// 원본을 푸는 법과 그 정체다. 그림은 읽지 않는다.
struct PlantBarkSource {
    PlantImageSize size;
    TextureSourceFormat format = TextureSourceFormat::Invalid;
    TextureSourceGamma gamma = TextureSourceGamma::Linear;
    bool flipsGreen = false;
    TextureCompressionSettings compression = TextureCompressionSettings::Default;
    ContentHash pixels{};

    // 8비트를 넘는지다.
    bool IsDeep() const noexcept {
        return format != TextureSourceFormat::G8 && format != TextureSourceFormat::GA8 &&
               format != TextureSourceFormat::RGBA8;
    }
};

// 아래의 오류: 에셋을 여는 오류, 원본이 없으면 NotFound, 푸는 오류, 할당 실패.
Result<PlantBarkSource> ReadPlantBarkSource(EditorPackageSet& packages,
                                            const SoftObjectRef<Texture2D>& texture) noexcept;

// 선형 색이다. flipGreenChannel이 켜졌으면 초록을 뒤집는다.
Result<void> ReadPlantBarkColors(EditorPackageSet& packages,
                                 const SoftObjectRef<Texture2D>& texture,
                                 Array<LinearColor>& out) noexcept;

// 첫 채널이다. isRaw면 감마를 풀지 않고 적힌 값을 그대로 준다.
Result<void> ReadPlantBarkValues(EditorPackageSet& packages,
                                 const SoftObjectRef<Texture2D>& texture, bool isRaw,
                                 Array<float>& out) noexcept;

} // namespace rocks::plant
