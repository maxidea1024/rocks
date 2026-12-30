#pragma once

#include <Core/Hash/ContentHash.h>
#include <IgnisCore/Scene/BakeMaterialSpace.h>
#include <Object/AssetId.h>

namespace rocks {

// 굽기에서 한 번만 평가하는 머티리얼 조합이다(Docs/Design/Ignis 6장·14.9.1절 "조합 키" — chunk 5
// schema 2). 슬롯 이름은 넣지 않는다(같은 머티리얼은 슬롯이 달라도 한 번만 평가한다).
// - material: 슬롯의 머티리얼 에셋(Material 또는 MaterialInstance)이다. 정렬·중복 제거 키다.
// - variantHash: lightBake 대상 번역 너겟 키다(MaterialTranslationPrepared::TranslationKey — 루트
//   그래프·유효 traits·거른 static 값·레이어 스택·대상·의존 내용). 같으면 같은 IR 모듈이다(번역을
//   한 번만 한다). 파라미터 값은 들어가지 않는다(표면 평가 입력이다).
//   decal·UI처럼 메시에 그리지 않는 도메인이면 대신 굽는 엔진 기본 머티리얼의 키이고, Volume
//   도메인이면 번역이 없어 0이다.
// - space: 표면 데이터 공간(번역 모듈 훑기 결과)이다.
struct BakeMaterialCombo {
    AssetId material;
    ContentHash variantHash = {};
    BakeMaterialSpace space = BakeMaterialSpace::Material;

    friend constexpr bool operator==(const BakeMaterialCombo&,
                                     const BakeMaterialCombo&) noexcept = default;
};

} // namespace rocks
