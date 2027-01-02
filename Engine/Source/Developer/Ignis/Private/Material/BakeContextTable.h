#pragma once

#include "BakeHlodContextValues.h"
#include "BakeMaterialContextValues.h"
#include "BakeMaterialUse.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

// 용도 하나의 문맥 값 규칙 전체다(Docs/Design/Ignis 14.9.3절 "값 출처 테이블", 14.13.3절). 훑기·
// 평가기·공급이 같은 테이블을 받는다. 규칙 함수는 이름을 차례로 찾으므로, 값마다 묶음마다 읽는
// 쪽은 번호로 바로 읽는 이 테이블을 빌린다.
//
// 사용 예:
//   BakeContextTable table(allocator);
//   if (auto built = table.Build(BakeMaterialUse::Surface); !built) { ... }
//   const BakeContextRule& rule = table.Rule(index);
//
// 스레드: Build 뒤에는 읽기만 하므로 평가 작업들이 하나를 나눠 쓴다.
namespace rocks::bake_material {

class ROCKS_IGNIS_API BakeContextTable {
public:
    explicit BakeContextTable(Allocator& allocator) noexcept;

    BakeContextTable(const BakeContextTable&) = delete;
    BakeContextTable& operator=(const BakeContextTable&) = delete;

    // use의 규칙을 채운다. isStaticSky는 Sky 용도만 읽는다: Static sky light인가다(시간 0이 정확한
    // 값이다 — SkyContextRule). 오류: 할당 실패.
    // Hlod 용도는 BuildHlod를 쓴다(InvalidArgument).
    Result<void> Build(BakeMaterialUse use, bool isStaticSky = false) noexcept;

    // Hlod 용도의 규칙을 채운다. facts는 번역 대상의 값이다. 오류: 할당 실패.
    Result<void> BuildHlod(const BakeHlodTargetFacts& facts) noexcept;

    // Build에 준 용도다.
    BakeMaterialUse Use() const noexcept {
        return use_;
    }

    // 채운 규칙 수다(문맥 값 수 — Build 전이면 0).
    usize Size() const noexcept {
        return rules_.Size();
    }

    // index의 규칙이다. index는 Size()보다 작아야 한다.
    const BakeContextRule& Rule(usize index) const noexcept {
        return rules_[index];
    }

private:
    template <typename RuleOf>
    Result<void> Fill(BakeMaterialUse use, RuleOf ruleOf) noexcept;

    Array<BakeContextRule> rules_;
    BakeMaterialUse use_ = BakeMaterialUse::Surface;
};

} // namespace rocks::bake_material
