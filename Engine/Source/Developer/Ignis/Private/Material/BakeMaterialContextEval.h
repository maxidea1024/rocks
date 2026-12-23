#pragma once

#include "BakeCloudPlace.h"
#include "BakeMaterialBatch.h"
#include "BakeMaterialContextValues.h"
#include "BakeMaterialSlot.h"
#include "BakeSupplyState.h"

#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks::material {

struct IrValue;
struct MaterialContextValue;

} // namespace rocks::material

namespace rocks::bake_material {

struct BakeMaterialValues;

} // namespace rocks::bake_material

// 문맥 값 하나의 칸을 채우는 함수다(Docs/Design/Ignis 14.9.3절). 출처마다 하나이고
// BakeMaterialSupply::Extern·BakeCloudSupply::Extern이 자리·공간·칸 폭을 검사한 뒤 부른다. 값의
// 식은 런타임 pass 공급 식(MaterialPassSupply.rsh·StaticMeshVertexInput.rsh)을 CPU로 옮긴 것이다.
namespace rocks::bake_material {

// 형별 기본값이다: defaultArgument가 있으면 그 인자, 행렬은 단위 행렬, Float·Double은 테이블
// 기본값, Bool은 거짓, 정수는 0. 오류: 인자가 없거나 폭이 다름(TypeMismatch).
Result<void> FillTypeDefault(const material::MaterialContextValue& context,
                             const material::IrValue& value, Span<const BakeMaterialSlot> arguments,
                             const BakeMaterialBatch& batch, BakeMaterialSlot out) noexcept;

// 규칙의 상수다.
void FillConstant(const BakeContextRule& rule, const material::IrValue& value,
                  const BakeMaterialBatch& batch, BakeMaterialSlot out) noexcept;

// arguments[index]를 결과 형으로 돌려준다(Float·Double 사이만 바꾼다). 오류: 인자가 없거나 폭이
// 결과 성분 수와 맞지 않음(TypeMismatch).
Result<void> FillArgument(const material::IrValue& value, Span<const BakeMaterialSlot> arguments,
                          usize index, const BakeMaterialBatch& batch,
                          BakeMaterialSlot out) noexcept;

// 표본점 기하 값이다. 오류: 격자 묶음의 픽셀 단계 TexCoord, 재질 공간의 채널 0 아닌 TexCoord,
// barycentrics 없음, 인자 폭이 다름(InvalidArgument·TypeMismatch).
Result<void> FillGeometry(const BakeSupplyState& state, BakeContextField field,
                          const material::IrValue& value, Span<const BakeMaterialSlot> arguments,
                          const BakeMaterialBatch& batch, BakeMaterialSlot out) noexcept;

// 인스턴스 상수와 인스턴스 행렬 변환이다. 오류: 인자 폭이 다름(TypeMismatch).
Result<void> FillPrimitive(const BakeSupplyState& state, BakeContextField field,
                           const material::IrValue& value, Span<const BakeMaterialSlot> arguments,
                           const BakeMaterialBatch& batch, BakeMaterialSlot out) noexcept;

// 격자 값과 번역 대상 값이다. 오류: view 값이 아닌 field(InvalidArgument).
Result<void> FillView(const BakeSupplyState& state, BakeContextField field,
                      const material::IrValue& value, const BakeMaterialBatch& batch,
                      BakeMaterialSlot out) noexcept;

// 구름 표본점·관측 위치 값이다(14.13.4절). 오류: 구름 값이 아닌 field(InvalidArgument), 인자 폭이
// 다름(TypeMismatch).
Result<void> FillCloud(const BakeCloudPlace& place, BakeContextField field,
                       const material::IrValue& value, Span<const BakeMaterialSlot> arguments,
                       const BakeMaterialBatch& batch, BakeMaterialSlot out) noexcept;

// 컬렉션 벡터 하나(IrOp::CollectionValue)의 기본값이다. 오류: 조합 값에 없는 컬렉션·범위 밖 벡터
// InvalidArgument, 칸 폭 TypeMismatch.
Result<void> FillCollection(const BakeMaterialValues& values, const material::IrValue& value,
                            BakeMaterialSlot out) noexcept;

} // namespace rocks::bake_material
