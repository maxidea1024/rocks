#pragma once

#include <Base/Types.h>
#include <Object/ObjectHandle.h>
#include <ScriptWorldTestFixtures/ScriptSystemCall.h>

namespace rocks::script_world_fixture {

// 시험 World 객체의 부름을 순서대로 적는다. 살아 있는 동안 하나만 있다. World보다 먼저 만든다.
class ROCKS_SCRIPTWORLDTESTFIXTURES_API ScriptSystemRecorder {
public:
    static constexpr uint32 MaxCalls = 32;

    ScriptSystemRecorder() noexcept;
    ~ScriptSystemRecorder() noexcept;
    ScriptSystemRecorder(const ScriptSystemRecorder&) = delete;
    ScriptSystemRecorder& operator=(const ScriptSystemRecorder&) = delete;

    // 지금 있는 기록에 더한다. 없거나 가득 찼으면 무시한다.
    static void Record(ScriptSystemCall call) noexcept;

    // 지금 있는 기록이다. 없으면 nullptr이다.
    static ScriptSystemRecorder* Current() noexcept;

    uint32 CountOf(ScriptSystemCall call) const noexcept;

    void Clear() noexcept {
        count = 0;
    }

    ScriptSystemCall calls[MaxCalls]{};
    uint32 count = 0;
    // 다음 ScriptSystemSecond의 프레임에서 ScriptSystemFirst를 만든다.
    bool createFirstInFrame = false;
    // 다음 ScriptSystemFirst의 OnBound가 실패한다.
    bool failFirstBinding = false;
    // 마지막으로 놓은 ScriptSystemFirst다.
    ObjectHandle releasedFirst;
};

} // namespace rocks::script_world_fixture
