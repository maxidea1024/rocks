#pragma once

#include "../../Material/BakeMaterialScan.h"
#include "MaterialNote.h"

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <MaterialCompiler/MaterialTranslation.h>

namespace rocks::bake_extract {

// 머티리얼 번역 하나다(용도와 variantHash가 같은 조합이 나눈다 — 14.9.1절). IG4a2 해석기가 모듈을
// 평가한다. 번역의 입력은 모두 키에 들어 있으므로 에셋이 바뀌어도 그대로 쓴다.
struct MaterialTranslationRecord {
    explicit MaterialTranslationRecord(Allocator& allocator) noexcept
        : translation(allocator), scan(allocator), notes(allocator) {
    }

    // (용도, 하늘의 Mobility, variantHash)의 키다(TranslationKey).
    ContentHash key{};
    material::MaterialTranslation translation;
    // 번역·상태 검사가 Error 없이 끝났다(거짓이면 평가하지 않는다).
    bool usable = false;
    // 훑기 결과다: 공간, 처음 닿은 근사 값(IGN021)·profile 연산·미분 값(정점 평가면 근사).
    bake_material::BakeMaterialScan scan;
    // 번역과 상태 검사의 문제다. 이번 추출에서 이 번역을 처음 쓰는 조합이 한 번 낸다(isReported).
    Array<MaterialNote> notes;
    bool isReported = false;
};

} // namespace rocks::bake_extract
