#pragma once

#include <AbilitiesTestFixtures/TestCueActorCall.h>
#include <Base/Types.h>
#include <Core/Function.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class CuePlayContext;
struct AbilityCueParameters;

} // namespace rocks

namespace rocks::abilities_fixture {

class TestCueActor;

// 사는 동안 모든 TestCueElement와 TestCueActor가 불린 때를 듣고 그때 할 일을 정한다. 한 번에
// 하나만 만든다.
class ROCKS_ABILITIESTESTFIXTURES_API TestCueProbe {
public:
    TestCueProbe() noexcept;
    ~TestCueProbe();

    TestCueProbe(const TestCueProbe&) = delete;
    TestCueProbe& operator=(const TestCueProbe&) = delete;

    // 살아 있는 것이다. 없으면 null이다.
    static TestCueProbe* Current() noexcept;

    // mark는 항목의 TestCueElement::mark다. 답이 그 항목의 답이다.
    Function<Result<void>(int32 mark, CuePlayContext&)> onPlay;

    // TestCueActor가 불릴 때마다다. target과 parameters는 신호일 때만 있다.
    Function<void(TestCueActor&, TestCueActorCall, ObjectHandle target,
                  const AbilityCueParameters&)>
        onActor;
    // TestCueActor::OnRecycle의 답이다.
    bool actorsRecycle = true;
    // 참이면 TestCueActor를 만들지 못한다.
    bool actorsFail = false;
};

} // namespace rocks::abilities_fixture
