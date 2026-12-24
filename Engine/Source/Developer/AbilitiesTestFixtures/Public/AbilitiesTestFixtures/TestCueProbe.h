#pragma once

#include <Base/Types.h>
#include <Core/Function.h>
#include <Core/Result.h>

namespace rocks {

class CuePlayContext;

} // namespace rocks

namespace rocks::abilities_fixture {

// 사는 동안 모든 TestCueElement가 낼 때를 듣고 그때 할 일을 정한다. 한 번에 하나만 만든다.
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
};

} // namespace rocks::abilities_fixture
