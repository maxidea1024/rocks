#pragma once

#include "../../Material/BakeMaterialUse.h"

#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

// BakeExtractCache의 키다. 오류는 모두 할당 실패다.
namespace rocks::bake_extract {

// 휜 메시다. shapeKey는 BentMeshShapeKey 값이다. 다른 에셋이 같은 소스를 쓸 수 있어 에셋도 넣는다.
Result<ContentHash> BentMeshKey(AssetId mesh, const ContentHash& shapeKey) noexcept;

// 머티리얼을 한 용도로 읽고 번역한 결과다. isStaticSky는 Static sky light의 하늘인지다. 그때는
// 시간이 0이라 시간을 읽는 재질도 정확하다.
Result<ContentHash> MaterialBuildKey(AssetId material, bake_material::BakeMaterialUse use,
                                     bool isStaticSky) noexcept;

// 여러 머티리얼이 나눠 쓰는 번역이다.
Result<ContentHash> TranslationKey(const ContentHash& variantHash,
                                   bake_material::BakeMaterialUse use, bool isStaticSky) noexcept;

} // namespace rocks::bake_extract
