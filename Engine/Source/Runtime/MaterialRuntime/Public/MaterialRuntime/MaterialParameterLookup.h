#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <MaterialSchema/ParameterKey.h>

// 평탄화된 파라미터 테이블에서 번호를 찾는다(Docs/Design/MaterialSystem 9.6절). 머티리얼 값을
// 복사해 쥐지 않고 부모 테이블만 볼 때 쓴다. DynamicMaterialInstance::FindSlot도 이 함수다.
//
// 사용 예:
//   auto slot = material::FindMaterialParameter(desc.parameters, wetness);
//   if (slot && desc.parameters[slot.Value()].type == material::MaterialParameterType::Scalar)
//   {...}
//
// 스레드: 테이블이 바뀌지 않는 동안 어느 스레드에서나 부른다.
namespace rocks::material {

// 키로 찾는다(parameters는 CompareParameterKeys 순이다 — 이진 탐색). 오류: 없으면 NotFound.
ROCKS_MATERIALRUNTIME_API Result<uint32>
FindMaterialParameter(Span<const MaterialParameterInfo> parameters,
                      const ParameterKey& key) noexcept;

// 전역 scope 파라미터 가운데 이름이 같은 것을 찾는다(UE SetScalarParameterValue(FName)). 함수
// 호출·레이어 scope는 키로만 찾는다. 오류: 없으면 NotFound, 둘 이상이면 InvalidArgument, 테이블의
// 이름과 다른 pool의 이름이면 WrongContext.
ROCKS_MATERIALRUNTIME_API Result<uint32>
FindMaterialParameter(Span<const MaterialParameterInfo> parameters, Name name) noexcept;

} // namespace rocks::material
