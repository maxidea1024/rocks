#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <PoseRetarget/PoseRetarget.h>
#include <PoseRetarget/RetargetGameValueKind.h>

// 리타깃 에셋이 게임에서 받는 값의 목록을 고치는 함수다(Docs/Design/PoseRetarget 7.13절 — UE
// UIKRetargeterController의 변수 함수). 에셋 객체만 고친다. 실행 취소와 저장할 것으로 표시하는 일은
// 부르는 쪽이 한다. 값은 PoseRetarget::gameValues의 번호로 부른다. 에셋의 소유 스레드에서 부른다.
//
//   auto aim = AddRetargetGameValue(*retarget, "Aim", RetargetGameValueKind::Number, names);
namespace rocks {

class NamePool;

// 게임 값을 끝에 더하고 지은 이름을 준다. 이름이 겹치면 번호를 센다. 오류: InvalidArgument(빈
// 이름), names의 오류, OutOfMemory. 오류면 에셋은 바뀌지 않는다.
ROCKS_POSERETARGETTOOLS_API Result<Name> AddRetargetGameValue(PoseRetarget& retarget,
                                                              StringView name,
                                                              RetargetGameValueKind kind,
                                                              NamePool& names) noexcept;

// 게임 값의 이름을 바꾸고, 거기에 이은 프로필의 칸도 따르게 한다. 대소문자만 바꿔도 된다. 이름이
// 겹친 것 가운데 뒤의 것이면 이은 칸은 그대로다. 오류: NotFound(없는 번호), InvalidArgument(빈
// 이름), AlreadyExists(다른 게임 값이 쓰는 이름).
ROCKS_POSERETARGETTOOLS_API Result<void> RenameRetargetGameValue(PoseRetarget& retarget,
                                                                 usize gameValue, Name to) noexcept;

// 게임 값을 지우고 프로필에서 그 값에 이은 것을 끊는다. 남겨 두면 그 줄의 value까지 듣지
// 않는다(5.2절). value도 curve도 없어 할 일이 없어진 줄은 지운다. 지운 줄의 수를 준다. 이름이 겹친
// 것이 남으면 이은 것을 그대로 둔다. 오류: NotFound(없는 번호).
ROCKS_POSERETARGETTOOLS_API Result<usize> RemoveRetargetGameValue(PoseRetarget& retarget,
                                                                  usize gameValue) noexcept;

} // namespace rocks
