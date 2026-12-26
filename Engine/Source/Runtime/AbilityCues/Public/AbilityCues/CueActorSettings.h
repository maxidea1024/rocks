#pragma once

#include <AbilityCues/AbilityCueActor.h>
#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>

namespace rocks {

// 연출 에셋이 AbilityCueActor를 쓰는 법이다(Docs/Design/Abilities 8.7절). 자리와 조건은 에셋의
// placement와 condition이다.
//
// 예(대상을 도는 방패가 0.5초에 걸쳐 사라진다): type = ShieldCue, finishDelayMs = 500
ROCKS_STRUCT()
struct CueActorSettings {
    ROCKS_GENERATED_BODY()

    static constexpr float MaxTimeMs = 60000.0f;
    static constexpr float DefaultExecutedLifeMs = 5000.0f;
    static constexpr uint32 MaxPreallocated = 64;

    // 비면 Actor를 쓰지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Actor") ClassRef<AbilityCueActor> type;
    // 켜면 일으킨 Actor나 원본 객체가 다를 때 Actor도 따로 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Actor") bool perInstigator = false;
    ROCKS_PROPERTY(Edit, Category = "Actor") bool perSourceObject = false;
    // 이미 받은 Actor에도 Started나 Active가 올 때마다 다시 부른다.
    ROCKS_PROPERTY(Edit, Category = "Actor") bool repeatsStarted = true;
    ROCKS_PROPERTY(Edit, Category = "Actor") bool repeatsActive = true;

    // Executed만으로도 Actor를 만든다. 끄면 Executed는 이미 켜진 Actor만 받는다.
    ROCKS_PROPERTY(Edit, Category = "Actor") bool createsOnExecuted = true;

    // 켜면 아래의 시간으로 끝내지 않는다. Actor가 FinishCue를 부를 때 끝난다.
    ROCKS_PROPERTY(Edit, Category = "Lifetime") bool finishesItself = false;
    // Removed 뒤 끝날 때까지의 시간(ms)이다.
    ROCKS_PROPERTY(Edit, Category = "Lifetime", Min = 0, Max = 60000, Units = "Milliseconds")
    float finishDelayMs = 0.0f;
    // Executed만 받은 Actor가 끝날 때까지의 시간(ms)이다. 0이면 그 프레임에 끝나 보이지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Lifetime", Min = 0, Max = 60000, Units = "Milliseconds")
    float executedLifeMs = DefaultExecutedLifeMs;
    // 미리 만들어 둘 수다. 처음 쓸 때 만드느라 끊기지 않게 한다.
    ROCKS_PROPERTY(Edit, Category = "Lifetime", Min = 0, Max = 64) uint32 preallocated = 0;
};

} // namespace rocks
