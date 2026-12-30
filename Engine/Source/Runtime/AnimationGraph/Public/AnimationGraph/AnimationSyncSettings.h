#pragma once

#include <AnimationGraph/AnimationSyncMethod.h>
#include <AnimationGraph/AnimationSyncRole.h>
#include <Core/Text/Name.h>

namespace rocks {

// 재생이나 표본 하나의 동기 설정이다(Docs/Design/AnimationGraph 18.2절). 갱신마다 바꿀 수 있다.
//
// 사용 예(게임이 만든 재생 노드의 Update):
//   AnimationClipPlayStep step;
//   step.clip = settings.clip;
//   step.sync.method = AnimationSyncMethod::Group;
//   step.sync.group = settings.locomotion;                // "Locomotion"
//   return context.Play(playback_, step);
struct AnimationSyncSettings {
    AnimationSyncMethod method = AnimationSyncMethod::None;
    // method가 Group일 때의 이름이다. 비어 있으면 맞추지 않는다.
    Name group;
    // method가 Graph면 Sync 노드의 것을 쓴다.
    AnimationSyncRole role = AnimationSyncRole::CanLead;
    // 새로 들어오며 이끌 때 그룹의 지점으로 옮기지 않고 자기 위치에서 시작한다. 표본에는 뜻이 없다.
    bool startAtOwnPosition = false;
};

} // namespace rocks
