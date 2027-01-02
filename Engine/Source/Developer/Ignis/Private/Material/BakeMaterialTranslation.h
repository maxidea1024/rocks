#pragma once

#include "BakeMaterialScan.h"
#include "BakeTranslationProblem.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <MaterialCompiler/MaterialTranslation.h>

namespace rocks {

class MaterialCookCatalog;
class MaterialTranslationPrepared;
class NamePool;

} // namespace rocks

namespace rocks::material {

struct MaterialTranslationTarget;

} // namespace rocks::material

// 머티리얼을 굽기용으로 번역하고 평가할 수 있는지 검사한다(Docs/Design/Ignis 14.9.1·14.9.12절).
namespace rocks::bake_material {

class BakeContextTable;

// 번역 하나와 그 검사 결과다. 평가기는 translation.module을 읽는다.
struct BakeMaterialTranslation {
    explicit BakeMaterialTranslation(Allocator& allocator) noexcept
        : translation(allocator), scan(allocator), problems(allocator) {
    }

    material::MaterialTranslation translation;
    // 훑기 결과다. 번역하지 못했거나 선언하지 않은 의존이 있으면 비어 있다.
    BakeMaterialScan scan;
    // 차례: 번역 실패면 그것 하나, 아니면 가상 텍스처 노드 모두, 선언하지 않은 의존(여기서 멈춤),
    // 미지원 값들, 계약 위반이다.
    Array<BakeTranslationProblem> problems;
    // 평가할 수 있다. VirtualTextureUnavailable은 보지 않는다: 그래도 구울지는 부르는 쪽이 정한다.
    bool usable = false;
};

// 모두 빌린다. prepared는 번역할 머티리얼로 Prepare한 상태이고, target과 table은 같은 용도의
// 것이다.
struct BakeTranslationInputs {
    const MaterialTranslationPrepared* prepared = nullptr;
    const MaterialCookCatalog* catalog = nullptr;
    NamePool* names = nullptr;
    const material::MaterialTranslationTarget* target = nullptr;
    const BakeContextTable* table = nullptr;
};

// prepared가 쥔 머티리얼을 번역하고 훑는다. out은 새로 만든 빈 값이어야 한다.
//
// 사용 예:
//   BakeMaterialTranslation translation(allocator);
//   if (auto done = TranslateBakeMaterial(allocator, inputs, translation); !done) { return done; }
//   for (const BakeTranslationProblem& problem : translation.problems) { /* 진단 */ }
//   if (translation.usable) { /* 값을 만들고 평가한다 */ }
//
// 에셋의 문제는 problems에 남기고 성공을 돌려준다. 오류: 할당 실패, 입력이 null(InvalidArgument).
// 스레드: prepared를 만든 스레드(에디터 Registry 소유 스레드).
ROCKS_IGNIS_API Result<void> TranslateBakeMaterial(Allocator& allocator,
                                                   const BakeTranslationInputs& inputs,
                                                   BakeMaterialTranslation& out) noexcept;

} // namespace rocks::bake_material
