#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/Name.h>

namespace rocks {

// 리타깃 에셋의 실행 사본을 만드는 방법이다(BuildRetargetTemplate).
//
//   const Name armed[] = {names.TryIntern("Armed").Value()};
//   auto made = BuildRetargetTemplate(assets, access, asset, allocator,
//                                     {.usesDefaultProfiles = false, .profiles = armed});
struct RetargetBuildOptions {
    // 참이면 isActiveByDefault인 프로필을 목록의 차례대로 켜고 profiles는 보지 않는다.
    bool usesDefaultProfiles = true;
    // 켤 프로필이다. 뒤의 것이 앞의 것을 덮는다. 비우면 아무것도 켜지 않는다.
    Span<const Name> profiles{};
    // 거짓이면 ValidatePoseRetarget을 부르지 않는다. 같은 에셋을 프로필만 바꿔 다시 만들 때 쓴다.
    // 만들면서 드러나는 것(없는 프로필의 이름, 만들지 못한 step, rig의 잘못)은 언제나 알린다.
    bool warnsIssues = true;
};

} // namespace rocks
