#pragma once

#include "BakeMaterialBatch.h"
#include "BakeMaterialSlot.h"

#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks::material {

struct IrValue;

} // namespace rocks::material

// 해석기의 입력 공급이다(Docs/Design/Ignis 14.9.2절 "입력 공급"). 평가기는 registry도 문맥 값
// 테이블의 굽기 값도 모르고, 값의 출처는 이 interface 하나다. 실제 구현은 IG4a3(문맥 값·파라미터·
// 컬렉션·profile)·IG4a4(텍스처)가 만들고, IG4a2 시험은 시험 공급(표본점마다 정한 값)으로 평가기를
// 돈다. 텍스처 Fetch·Size는 IG4a4가 더한다. 픽셀 TexCoord·PixelNormal은 평가기가 채우므로
// Extern으로 오지 않는다(14.9.2절 IG4a2b "평가기가 채우는 문맥 값").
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

    // 수 파라미터 하나(value.op == Parameter — 즉시값 [0]·[1] ParameterId, [2] IrParameterKind,
    // [3] 파라미터 표 번호)를 out 한 칸(형 value.type)에 채운다. 오류: 값을 낼 수 없음.
    virtual Result<void> Parameter(const material::IrValue& value,
                                   BakeMaterialSlot out) noexcept = 0;

    // 파라미터 컬렉션 벡터 하나(value.op == CollectionValue — 즉시값 [0]·[1] 컬렉션 asset id, [2]
    // 벡터 번호)를 out 한 칸(Float4)에 채운다. 오류: 값을 낼 수 없음.
    virtual Result<void> Collection(const material::IrValue& value,
                                    BakeMaterialSlot out) noexcept = 0;

    // subsurface profile 행 번호(value.op == SubsurfaceProfile — 즉시값 [0]·[1] profile asset id,
    // null이면 머티리얼 기본 profile)를 row에 둔다. 행 규칙은 런타임 상수 프로그램과 같다(첫
    // profile 또는 기본 행 — 0–255). 값은 평가기가 float(row) / 255로 만든다. 오류: 값을 낼 수
    // 없음. 255 넘는 행은 평가기가 InvalidArgument로 돌려준다.
    virtual Result<void> SubsurfaceProfile(const material::IrValue& value,
                                           uint32& row) noexcept = 0;
};

} // namespace rocks::bake_material
