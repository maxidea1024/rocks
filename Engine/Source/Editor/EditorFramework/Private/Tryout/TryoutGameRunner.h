#pragma once

#include <Core/Delegate.h>
#include <Core/Result.h>

namespace rocks {

class Engine;

} // namespace rocks

namespace rocks::editor {

// 게임 프레임 밖에서 게임 하나의 코드를 부르는 길이다(게임 화면의 입력이 쓴다). 플레이어가
// 구현한다.
class TryoutGameRunner {
public:
    // 도는 게임의 설정 문맥과 언어 안에서 run을 바로 한 번 부른다. 오류면 부르지 않는다. 오류:
    // 도는 게임 없음(끝내기를 요청한 게임 포함) NotReady, 게임 프레임, 시작·끝 처리, 다른
    // RunInSession이나 게임 World를 고치는 명령(TryoutPlayer::Enter) 안 Busy.
    virtual Result<void> RunInSession(const Delegate<void(Engine&)>& run) noexcept = 0;

protected:
    ~TryoutGameRunner() = default;
};

} // namespace rocks::editor
