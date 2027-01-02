#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <IkRigTools/RigChainBones.h>

// 사용자가 고른 본에서 사슬을 찾고, 사슬을 뒤집는 일이다(Docs/Design/IkRig 6.4절). 아무것도 고치지
// 않는다.
namespace rocks {

class IkHierarchy;
class NamePool;

// 고른 본에서 사슬을 찾아 out 끝에 더한다. 고른 본 가운데 아래에 이어진 것이 없는 본이 끝 본이고,
// 부모가 골라져 있는 동안 올라간 본이 시작 본이다. 끝 본의 번호 차례다. 오류:
// InvalidArgument(뼈대에 없는 번호), OutOfMemory.
//
//   // upperarm, lowerarm, hand, thumb를 고르면 thumb까지 이어진 사슬 하나다.
ROCKS_IKRIGTOOLS_API Result<void> FindRigChains(const IkHierarchy& hierarchy,
                                                Span<const uint32> bones,
                                                Array<RigChainBones>& out) noexcept;

// 본의 이름에서 사슬의 이름을 짐작한다. 예: upperarm_l에서 hand_l까지는 "LeftArm"이다. 모르는
// 본이면 "NewRetargetChain"이다. 본의 이름에 left나 right가 없으면 기준 자세의 X로 왼쪽(+)과
// 오른쪽을 가린다. names는 hierarchy의 이름을 만든 pool이다. 오류: InvalidArgument(뼈대에 없거나
// 이어지지 않는 본), pool의 오류.
ROCKS_IKRIGTOOLS_API Result<Name> GuessRigChainName(const IkHierarchy& hierarchy,
                                                    const RigChainBones& chain,
                                                    NamePool& names) noexcept;

// 기준 자세에서 반대쪽에 있는 사슬이다. X를 뒤집은 자리 가까이에서 이름이 가장 비슷한 본을 찾는다.
// 짝이 없는 본이 있거나, 가운데에 있거나, 찾은 본이 사슬이 되지 않으면 거짓이고 out은 그대로다.
// 오류: GuessRigChainName과 같다. OutOfMemory.
//
//   RigChainBones mirrored;
//   auto found = MirrorRigChain(hierarchy, leftArm, names, allocator, mirrored);
//   if (found && found.Value()) { ... }
ROCKS_IKRIGTOOLS_API Result<bool> MirrorRigChain(const IkHierarchy& hierarchy,
                                                 const RigChainBones& chain, NamePool& names,
                                                 Allocator& allocator, RigChainBones& out) noexcept;

// 이름의 왼쪽과 오른쪽을 바꾼다: Left와 Right(대소문자 그대로), 끝의 `_l`과 `_r`, 앞의 `l_`과 `r_`.
// 어느 것도 없으면 빈 이름이다. 오류: pool의 오류, OutOfMemory.
ROCKS_IKRIGTOOLS_API Result<Name> MirrorRigName(Name name, NamePool& names,
                                                Allocator& allocator) noexcept;

} // namespace rocks
