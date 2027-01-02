#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <IkRig/IkRig.h>
#include <IkRigTools/IkRigEdit.h>

// rig의 리타깃 사슬을 고치는 함수다(Docs/Design/IkRig 6.4절). 편집 기록은 부르는 쪽이 연다. rig의
// 소유 스레드에서 부른다. 시작 본, 끝 본, 목표는 chains의 칸에 바로 적으면 된다.
namespace rocks {

class IkHierarchy;
class NamePool;

// text의 앞뒤 빈칸을 지우고, 다른 사슬이 쓰는 이름이면 번호를 센다. 이름을 바꿀 때는 그 사슬의
// 번호를 ignored에 준다. 오류: InvalidArgument(빈 글), pool의 오류, OutOfMemory.
ROCKS_IKRIGTOOLS_API Result<Name> ChooseIkRigChainName(const IkRig& rig, StringView text,
                                                       NamePool& names,
                                                       usize ignored = NoIkRigItem) noexcept;

// 사슬을 끝에 더하고 지은 이름을 준다. chain.name은 쓰지 않는다. 오류: ChooseIkRigChainName과 같다.
//
//   auto name = AddIkRigChain(rig, "LeftArm", {.startBone = upper, .endBone = hand}, names);
ROCKS_IKRIGTOOLS_API Result<Name> AddIkRigChain(IkRig& rig, StringView name, IkRigChain chain,
                                                NamePool& names) noexcept;

// 사슬의 이름을 바꾼다. to는 ChooseIkRigChainName으로 고른 것이다. 이 rig를 쓰는 리타깃 에셋은
// RenameRetargetChain으로 따로 고친다. chain이 없거나 그대로면 거짓이다.
ROCKS_IKRIGTOOLS_API bool RenameIkRigChain(IkRig& rig, usize chain, Name to) noexcept;

// 사슬을 시작 본의 번호, 이름 차례로 늘어놓는다. 메시에 없는 본의 사슬은 앞으로 간다. 이미 그
// 차례면 거짓이다. names는 hierarchy의 이름을 만든 pool이다. 오류: 이름을 읽지 못함, OutOfMemory.
ROCKS_IKRIGTOOLS_API Result<bool> SortIkRigChains(IkRig& rig, const IkHierarchy& hierarchy,
                                                  NamePool& names) noexcept;

} // namespace rocks
