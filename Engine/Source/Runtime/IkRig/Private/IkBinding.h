#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <IkRig/IkBindContext.h>
#include <IkRig/IkBindReport.h>

// 솔버들이 연결할 때 함께 쓰는 찾기다. 찾지 못하면 report에 까닭을 적는다.
namespace rocks::ik_detail {

// 솔버가 움직일 본의 번호다. 없거나, 가상 본이거나, 이번 LOD에서 계산하지 않으면 −1이다.
int32 FindMovableBone(const IkBindContext& context, Name name, IkBindReport& report) noexcept;

// context.goals의 번호다. 없으면 −1이다.
int32 FindGoal(const IkBindContext& context, Name name, IkBindReport& report) noexcept;

// start에서 end까지 이어지는 본을 조상부터 out에 담는다. 본이 minimumBones보다 적으면 거짓이다.
// 오류: OutOfMemory.
Result<bool> GatherChain(const IkBindContext& context, Name start, Name end, usize minimumBones,
                         Array<uint32>& out, IkBindReport& report) noexcept;

} // namespace rocks::ik_detail
