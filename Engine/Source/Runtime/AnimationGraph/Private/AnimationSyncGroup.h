#pragma once

#include <AnimationGraph/AnimationSyncPoint.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/Name.h>

namespace rocks {

struct AnimationClipData;

// 동기 그룹 하나가 갱신 사이에 기억하는 것이다(Docs/Design/AnimationGraph 18.6절).
struct AnimationSyncGroup {
    explicit AnimationSyncGroup(Allocator& allocator) noexcept : passed(allocator) {
    }

    Name name;
    // 마지막으로 재생이 있던 갱신의 번호다. 0은 없음이다.
    uint64 update = 0;
    // 이끈 재생의 대표 클립과 끝난 시간(초), 반복 여부다. 마커가 없으면 nullptr이다. 지점을 좌표로
    // 적지 않으므로 다음 갱신의 공통 이름이 달라져도 다시 구한다. 이끈 재생의 레이어가 사라져도
    // 지점을 이어 가도록 클립을 쥔다.
    SharedPtr<const AnimationClipData> clip;
    double seconds = 0.0;
    bool loop = true;
    // 이끈 재생이 끝난 길이 비율이다.
    double ratio = 0.0;
    // 값 노드와 게임 코드가 읽는 지점이다. 지난 이름은 passed에 있고 point.passed는 비워 둔다.
    AnimationSyncPoint point;
    Array<Name> passed;
    // update에 컴포지션이 이끌었는지다.
    bool followsComposition = false;
    // 순서가 맞지 않는 재생을 이미 알렸다. 되돌려도 남는다.
    bool warned = false;
};

} // namespace rocks
