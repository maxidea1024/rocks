#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>

namespace rocks {

// 한 갱신이 끝났을 때 동기 그룹이 있는 지점이다(Docs/Design/AnimationGraph 18.8절). 그룹을 이끈
// 재생의 클립으로 잰다. 그룹이 함께 쓰는 이름의 마커만 있다.
//
// 사용 예:
//   if (const auto feet = instance.SyncGroup(feetGroup); feet && feet->HasPassed(leftFoot)) {
//       PlayFootstep();
//   }
struct ROCKS_ANIMATIONGRAPH_API AnimationSyncPoint {
    // 마커로 맞췄는지다. 거짓이면 길이 비율로 맞췄고 아래는 모두 비어 있다.
    bool usesMarkers = false;
    // 클립에서 이 지점의 앞과 뒤에 있는 마커다. 마커에 딱 있으면 그 마커가 previous다. 반복하지
    // 않는 클립의 첫 마커 앞이면 previous가, 마지막 마커 뒤면 next가 빈 이름이다.
    Name previous;
    Name next;
    // 그 마커까지의 클립 시간(초)이다. 재생 배율은 넣지 않는다. previousSeconds는 0 이하이고
    // nextSeconds는 0보다 크다. 이름이 비었으면 0이다.
    float previousSeconds = 0.0f;
    float nextSeconds = 0.0f;
    // 그 갱신에서 지난 마커의 이름이다. 겹치지 않고 순서에는 뜻이 없다. 인스턴스의 다음 갱신이나
    // 되돌리기까지 유효하다.
    Span<const Name> passed;

    // 전이의 requiredSyncGroup이 받아들이는지다. 마커로 맞췄으면 두 마커의 사이에 있어야 한다.
    bool IsUsable() const noexcept {
        return !usesMarkers || (!previous.IsNone() && !next.IsNone());
    }

    // 두 마커의 사이에 있는지다. ordered가 거짓이면 before와 after를 바꾼 것도 받아들인다.
    bool IsBetween(Name before, Name after, bool ordered = true) const noexcept;

    // 그 갱신에서 marker를 지났거나 marker에 닿았는지다.
    bool HasPassed(Name marker) const noexcept;

    // 바로 앞이나 바로 뒤의 marker까지의 클립 시간(초)이다. 지난 마커면 0 이하다. 둘 다 그
    // 이름이면 가까운 쪽이고, 거리가 같으면 앞의 것이다. 둘 다 아니면 비어 있다.
    Optional<float> SecondsTo(Name marker) const noexcept;
};

} // namespace rocks
