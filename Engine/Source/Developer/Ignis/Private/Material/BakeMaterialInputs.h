#pragma once

#include "BakeMaterialBatch.h"
#include "BakeMaterialSlot.h"

#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks::material {

struct IrValue;

} // namespace rocks::material

// 해석기의 입력 공급이다(Docs/Design/Ignis 14.9.2절 "입력 공급"). 평가기는 registry도 문맥 값
// 테이블의 굽기 값도 모르고, 값의 출처는 이 interface 하나다. 실제 구현은 IG4a3(문맥 값)·IG4a4
// (텍스처)가 만들고, IG4a2 시험은 시험 공급(표본점마다 정한 값)으로 평가기를 돈다. 파라미터·
// 컬렉션·profile 행 호출은 IG4a2b, 텍스처 Fetch·Size는 IG4a4가 더한다.
//
// 스레드: 평가 작업의 스레드에서 부른다(공급은 그 작업 동안 바뀌지 않는 값만 읽는다).
namespace rocks::bake_material {

class BakeMaterialInputs {
public:
    virtual ~BakeMaterialInputs() = default;

    // 문맥 값 하나(value.op == Extern — 즉시값 [0] 문맥 값 번호, [1] IrExternVariant)를 out에
    // 채운다. out이 wide면 batch.laneCount칸, 아니면 한 칸이다(칸 배치는 BakeMaterialSlot).
    // arguments는 함수형 문맥 값의 인자 칸(value.operandCount개 — 평가기가 먼저 계산했다)이다. 형은
    // 평가기가 문맥 값 테이블과 이미 대조했다(14.9.2절 "형 계약"). 오류: 공급이 값을 낼 수
    // 없음(평가가 그 오류와 그 값 번호로 끝난다).
    virtual Result<void> Extern(const material::IrValue& value,
                                Span<const BakeMaterialSlot> arguments,
                                const BakeMaterialBatch& batch, BakeMaterialSlot out) noexcept = 0;
};

} // namespace rocks::bake_material
