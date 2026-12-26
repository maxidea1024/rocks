#pragma once

#include <Core/Result.h>

namespace rocks {

class CuePlayContext;

// 연출 항목의 실행 객체다(Docs/Design/Abilities 8.4절). 에셋의 실행 사본이 갖고, 그 에셋을 내는
// 모든 대상이 함께 쓴다. 그래서 만든 뒤에는 바뀌지 않는다. 켜 둔 것은 context에 끄는 함수로 맡긴다.
//
// 스레드: 대상 World의 게임 스레드에서 부른다.
class ROCKS_ABILITYCUES_API CueRuntimeElement {
public:
    CueRuntimeElement(const CueRuntimeElement&) = delete;
    CueRuntimeElement& operator=(const CueRuntimeElement&) = delete;
    virtual ~CueRuntimeElement();

    // 한 번 낸다. 조건과 자리는 이미 정해졌다. 오류를 돌려주면 Warning을 남기고 다음 항목으로
    // 간다.
    virtual Result<void> Play(CuePlayContext& context) const noexcept = 0;

    // 낼 자리가 있어야 하는지다. 화면이나 패드에 내는 항목은 거짓이다. 그러면 신호에 위치가 없고
    // 대상에 뿌리가 없어도 낸다.
    virtual bool NeedsPlace() const noexcept {
        return true;
    }

protected:
    CueRuntimeElement() noexcept = default;
};

} // namespace rocks
