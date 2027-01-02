#pragma once

#include "../../Material/BakeMaterialTranslation.h"
#include "MaterialNote.h"

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>

namespace rocks::bake_extract {

// 머티리얼 번역 하나다(용도와 variantHash가 같은 조합이 나눈다 — 14.9.1절). IG4a2 해석기가 모듈을
// 평가한다. 번역의 입력은 모두 키에 들어 있으므로 에셋이 바뀌어도 그대로 쓴다.
struct MaterialTranslationRecord : bake_material::BakeMaterialTranslation {
    explicit MaterialTranslationRecord(Allocator& allocator) noexcept
        : BakeMaterialTranslation(allocator), notes(allocator) {
    }

    // (용도, 하늘의 Mobility, variantHash)의 키다(TranslationKey).
    ContentHash key{};
    // problems를 진단으로 옮긴 것이다. 이번 추출에서 이 번역을 처음 쓰는 조합이 한 번
    // 낸다(isReported).
    Array<MaterialNote> notes;
    bool isReported = false;
};

} // namespace rocks::bake_extract
