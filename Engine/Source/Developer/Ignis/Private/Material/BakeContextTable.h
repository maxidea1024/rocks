#pragma once

#include "BakeMaterialContextValues.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

// 문맥 값 규칙 전체의 사본이다(Docs/Design/Ignis 14.9.3절 "값 출처 테이블"). ContextRule은 이름을
// 차례로 찾으므로, 값마다 묶음마다 부르는 공급은 번호로 바로 읽는 이 테이블을 빌린다.
//
// 사용 예:
//   BakeContextTable table(allocator);
//   if (auto built = table.Build(); !built) { ... }
//   const BakeContextRule& rule = table.Rule(index);
//
// 스레드: Build 뒤에는 읽기만 하므로 평가 작업들이 하나를 나눠 쓴다.
namespace rocks::bake_material {

class BakeContextTable {
public:
    explicit BakeContextTable(Allocator& allocator) noexcept;

    BakeContextTable(const BakeContextTable&) = delete;
    BakeContextTable& operator=(const BakeContextTable&) = delete;

    // 규칙을 채운다. 오류: 할당 실패.
    Result<void> Build() noexcept;

    // 채운 규칙 수다(문맥 값 수 — Build 전이면 0).
    usize Size() const noexcept {
        return rules_.Size();
    }

    // index의 규칙이다. index는 Size()보다 작아야 한다.
    const BakeContextRule& Rule(usize index) const noexcept {
        return rules_[index];
    }

private:
    Array<BakeContextRule> rules_;
};

} // namespace rocks::bake_material
