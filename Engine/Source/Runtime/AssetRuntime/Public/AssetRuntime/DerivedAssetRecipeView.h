#pragma once

#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks {

// 빌린 파생 에셋 레시피다(Docs/Design/AssetSystem 24.1절). 호출 동안만 쓴다. 쓰는 법은
// DerivedAsset.h에 있다.
struct DerivedAssetRecipeView {
    // 생성기 이름이다(ASCII 영문·숫자, 1–MaxDerivedAssetGeneratorBytes byte).
    StringView generator;
    // 원본 에셋이다(null이 아니다).
    AssetId source{};
    // 생성기가 정한 정규형 글이다(유효한 UTF-8, 비어도 된다). 뜻이 같으면 byte도 같아야 한다.
    StringView value;
};

} // namespace rocks
