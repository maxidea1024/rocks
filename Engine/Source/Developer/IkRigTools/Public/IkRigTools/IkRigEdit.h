#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <IkRig/IkRig.h>

// rig의 목표를 고치는 함수다(Docs/Design/IkRig 6.4절 — UE UIKRigController). rig 객체 하나만
// 고친다. 솔버가 적은 목표와 본은 IkSolverLinkEditor로 이어서 고친다. 편집 기록은 부르는 쪽이 연다.
// rig의 소유 스레드에서 부른다. 바뀌었으면 참을 준다.
//
//   const Name from = rig.goals[index].name;
//   const bool isOwner = OwnsIkGoalName(rig, index);
//   auto name = ChooseIkGoalName(rig, text, names, index);
//   if (name && RenameIkRigGoal(rig, index, name.Value()) && isOwner) {
//       for (const ObjectHandle solver : rig.solvers) { ... editor.RenameGoal(from, name.Value());
//       }
//   }
namespace rocks {

class NamePool;

// 목표 이름의 최대 글자 수다.
inline constexpr usize MaxIkGoalNameBytes = 100;

// 아무 목표도 아니다.
inline constexpr usize NoIkRigItem = IndexNone;

// text를 목표의 이름으로 쓸 수 있게 고치고, 다른 목표가 쓰고 있으면 `hand_Goal_1`처럼 번호를 센다.
// 영문자, 숫자(첫 글자 아님), `_`, `-`, `.`만 남고 나머지는 `_`가 된다. 100자에서 자른다. 이름을
// 바꿀 때는 그 목표의 번호를 ignored에 준다. 자기 이름은 겹친 것으로 세지 않는다. 오류:
// InvalidArgument(빈 글), pool의 오류, OutOfMemory.
ROCKS_IKRIGTOOLS_API Result<Name> ChooseIkGoalName(const IkRig& rig, StringView text,
                                                   NamePool& names,
                                                   usize ignored = NoIkRigItem) noexcept;

// 사슬과 솔버가 이 이름을 적었을 때 goal번째 목표를 가리키는지다. 이름이 비었거나 같은 이름의 앞선
// 목표가 있으면 거짓이다. 거짓인 목표를 바꾸거나 지울 때는 사슬과 솔버를 그대로 둔다.
ROCKS_IKRIGTOOLS_API bool OwnsIkGoalName(const IkRig& rig, usize goal) noexcept;

// 목표를 끝에 더하고 지은 이름을 준다. 이름은 ChooseIkGoalName이 고른다. 오류: 그것과 같다.
ROCKS_IKRIGTOOLS_API Result<Name> AddIkRigGoal(IkRig& rig, StringView name, Name bone,
                                               NamePool& names) noexcept;

// 목표의 이름을 바꾸고, 목표를 가리키던 사슬도 따라간다. to는 ChooseIkGoalName으로 고른 것이다.
// 대소문자만 다른 이름도 바꾼 것이다. goal이 없으면 거짓이다.
ROCKS_IKRIGTOOLS_API bool RenameIkRigGoal(IkRig& rig, usize goal, Name to) noexcept;

// 목표를 다른 본에 놓는다. 미리 보기의 자리는 새 본의 자리로 돌아간다. 같은 본이거나 goal이 없으면
// 거짓이다.
ROCKS_IKRIGTOOLS_API bool SetIkRigGoalBone(IkRig& rig, usize goal, Name bone) noexcept;

// 목표를 지우고, 목표를 가리키던 사슬의 목표를 비운다. goal이 없으면 거짓이다.
ROCKS_IKRIGTOOLS_API bool RemoveIkRigGoal(IkRig& rig, usize goal) noexcept;

// 전신 솔버가 풀지 않을 본에 bone을 더하거나 뺀다. 이미 그러면 거짓이다. 오류: InvalidArgument(빈
// 이름), OutOfMemory.
ROCKS_IKRIGTOOLS_API Result<bool> SetIkRigBoneExcluded(IkRig& rig, Name bone,
                                                       bool isExcluded) noexcept;

} // namespace rocks
