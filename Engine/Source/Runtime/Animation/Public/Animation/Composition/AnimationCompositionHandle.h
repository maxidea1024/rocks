#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 컴포지션 재생 하나를 가리킨다(Docs/Design/AnimationComposition 6.1절). 0이 null이다. 재생이
// 끝나면 낡은 핸들이 되어 조작 함수가 StaleHandle을 돌려준다. 재생은 저장되지 않으므로 핸들도
// 저장해서 쓸 수 없다.
//
// 사용 예(Sparks - 이벤트가 내 재생의 것인지):
//   if (let playing = Current) {
//       if (clipEvent.Composition.Id == playing.Id) { ... }
//   }
ROCKS_STRUCT(ScriptType)
struct AnimationCompositionHandle {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(ScriptReadOnly) uint64 id = 0;

    // 프로세스 전체에서 겹치지 않는 새 핸들이다. 나중에 만든 것의 번호가 더 크다. 여러 스레드가
    // 동시에 불러도 된다.
    ROCKS_ANIMATION_API static AnimationCompositionHandle Create() noexcept;

    bool IsNull() const noexcept {
        return id == 0;
    }

    friend bool operator==(AnimationCompositionHandle left,
                           AnimationCompositionHandle right) noexcept {
        return left.id == right.id;
    }
};

} // namespace rocks
