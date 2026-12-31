#pragma once

#include "../Material/BakeMaterialUse.h"

#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <MaterialCook/MaterialCookCatalog.h>

namespace rocks {

namespace shader {

struct ShaderFormatFacts;

} // namespace shader

} // namespace rocks

namespace rocks::bake_extract {

struct ExtractState;
struct MaterialRecord;

// 한 추출의 번역들이 나눠 쓰는 값이다.
struct MaterialTranslationSetup {
    // 번역 대상 형식의 사실이다.
    const shader::ShaderFormatFacts& facts;
    // 쿠킹 목록이다. 추출하는 동안 바뀌지 않는다. 번역할 것이 처음 나올 때 만든다.
    UniquePtr<MaterialCookCatalog> catalog;
};

// 조합들을 용도 하나로 번역하고 값을 만든다(Docs/Design/Ignis 14.9.1절 IG4a1). record의
// MaterialBuild 칸과 translation을 채우고, 새 번역을 state.translations에 더한다. 번역은 창구의
// 일이고(번역 입력 조립이 Registry를 읽는다) 일 하나가 조합 하나다. 간직한 것이 있으면 읽지 않는다.
//
// 문제는 record.notes와 번역의 notes에 남긴다. 진단은 부른 쪽이 낸다. 오류: 할당 실패, 취소,
// Registry에 이름 표가 없음.
Result<void> TranslateMaterials(ExtractState& state, MaterialTranslationSetup& setup,
                                bake_material::BakeMaterialUse use,
                                Span<MaterialRecord> records) noexcept;

} // namespace rocks::bake_extract
