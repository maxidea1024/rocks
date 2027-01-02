#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <PoseRetarget/PoseRetarget.h>

// 리타깃 에셋의 프로필을 더하고, 옮기고, 지우는 함수다(Docs/Design/PoseRetarget 7.13절 — UE
// override set의 편집). 에셋 객체만 고친다. 실행 취소와 저장할 것으로 표시하는 일은 부르는 쪽이
// 한다. 프로필은 PoseRetarget::profiles의 번호로 부르고, 부모는 이름으로 부른다. 이름이 겹친
// 프로필은 앞의 것이 그 이름의 주인이다. 켜는 차례는 목록의 차례다. 에셋의 소유 스레드에서 부른다.
//
//   auto armed = AddRetargetProfile(*retarget, "Armed", Name{}, names);
//   if (armed) { auto near = AddRetargetProfile(*retarget, "Near", armed.Value(), names); }
namespace rocks {

class NamePool;

// 목록의 끝이다.
inline constexpr usize EndOfRetargetProfiles = IndexNone;

// 빈 프로필을 끝에 더하고 지은 이름을 준다. 이름이 겹치면 번호를 센다. parent는 비우거나 있는
// 프로필의 이름이다. 오류: InvalidArgument(빈 이름), NotFound(없는 부모), names의 오류,
// OutOfMemory. 오류면 에셋은 바뀌지 않는다.
ROCKS_POSERETARGETTOOLS_API Result<Name> AddRetargetProfile(PoseRetarget& retarget, StringView name,
                                                            Name parent, NamePool& names) noexcept;

// profile의 사본을 바로 뒤에 넣고 지은 이름을 준다. 부모와 바꾼 값이 모두 같다. 게임이 저절로 켜는
// 것(isActiveByDefault)은 끈다. 켠 채 복제하면 같은 값을 두 번 쓴다. 자식은 따라오지 않는다. 오류:
// NotFound(없는 번호), names의 오류, OutOfMemory. 오류면 에셋은 바뀌지 않는다.
ROCKS_POSERETARGETTOOLS_API Result<Name>
DuplicateRetargetProfile(PoseRetarget& retarget, usize profile, NamePool& names) noexcept;

// 프로필의 이름을 바꾸고, 자식의 부모도 따르게 한다. 대소문자만 바꿔도 된다. 오류: NotFound(없는
// 번호), InvalidArgument(빈 이름), AlreadyExists(다른 프로필이 쓰는 이름).
ROCKS_POSERETARGETTOOLS_API Result<void> RenameRetargetProfile(PoseRetarget& retarget,
                                                               usize profile, Name to) noexcept;

// profile이 parent의 자식이 될 수 있는지다. parent가 자기나 자손이면 거짓이다. 부모가 돌면 나무에서
// 사라지고 어느 것도 켤 수 없다. 빈 이름은 늘 되고, 없는 이름은 안 된다.
ROCKS_POSERETARGETTOOLS_API bool CanParentRetargetProfile(const PoseRetarget& retarget,
                                                          usize profile, Name parent) noexcept;

// profile의 부모를 정하고 before번째 프로필의 앞으로 옮긴다. before는 옮기기 전의 번호이고, 목록의
// 길이 이상이면(EndOfRetargetProfiles) 끝이다. 바뀐 것이 없으면 거짓이다. 오류: NotFound(없는
// 번호), InvalidArgument(CanParentRetargetProfile이 거짓). 메모리를 더 쓰지 않는다.
ROCKS_POSERETARGETTOOLS_API Result<bool> MoveRetargetProfile(PoseRetarget& retarget, usize profile,
                                                             Name parent, usize before) noexcept;

// profile을 지우고, 자식은 그 위의 부모에 붙인다. 없는 번호면 거짓이다.
ROCKS_POSERETARGETTOOLS_API bool RemoveRetargetProfile(PoseRetarget& retarget,
                                                       usize profile) noexcept;

} // namespace rocks
