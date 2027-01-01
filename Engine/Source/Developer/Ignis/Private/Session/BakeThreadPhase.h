#pragma once

#include <Base/Types.h>

namespace rocks::bake_session {

// 세션 스레드가 하는 일이다.
enum class BakeThreadPhase : uint8 {
    // worker가 끝나기를 기다린다.
    Baking,
    // 계산이 끝났다. 만들라고 할 때까지 기다린다(BakeSessionThread::AllowBuild).
    Computed,
    // atlas를 만든다. 이때부터 BakeSessionThread::Atlases 등을 읽을 수 있다.
    Building,
    // 끝났다. BakeSessionThread::Outcome을 본다.
    Done,
};

} // namespace rocks::bake_session
