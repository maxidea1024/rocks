#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

struct FlattenedParameterCollection;

// 펼친 머티리얼 파라미터 컬렉션의 이름 하나다(12.13.4절). scalar·vector는 그 이름의 펼친 목록
// 번호다(같은 이름·종류가 둘이면 levels가 큰 쪽 — 자기 것 먼저, 없으면 −1).
struct PlumeMaterialCandidate {
    Name name;
    int32 scalar = -1;
    int32 vector = -1;
};

// 이름마다 후보 하나를 처음 나온 차례(깊은 base부터)로 모은다. 오류: OutOfMemory.
Result<void> PlumeGatherMaterialCandidates(const FlattenedParameterCollection& material,
                                           Array<PlumeMaterialCandidate>& out) noexcept;

} // namespace rocks
