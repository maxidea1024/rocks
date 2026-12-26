#pragma once

#include <ModularGameplay/InitStateWatchHandle.h>
#include <ModularGameplay/Script/InitStateWait.h>
#include <Object/ObjectRefs.h>

namespace rocks::detail {

// 기다리기 하나의 상태다. ActorExtensionSystem이 쥐고, 감시 처리기와 스크립트 객체는 약하게 본다.
struct InitStateWaitRecord {
    // 끝을 알린 다음 프레임까지 객체를 붙잡는다.
    RootRef<InitStateWait> wait;
    InitStateWatchHandle watch;
    bool reached = false;
};

} // namespace rocks::detail
