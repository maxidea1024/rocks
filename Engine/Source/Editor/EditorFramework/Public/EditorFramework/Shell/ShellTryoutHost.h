#pragma once

#include <Core/Delegate.h>
#include <Core/Result.h>

namespace rocks {

class Engine;

} // namespace rocks

namespace rocks::editor {

struct ShellTryoutSession;

// 도는 Tryout 세션에 기능 모듈이 닿는 곳이다(Docs/Design/AudioSystem 3.60c.3절). 셸이 구현하고
// ShellExtensions::Tryout()으로 준다. 소유 스레드 전용이다.
//
// 사용 예(믹스 창의 단추):
//   if (ShellTryoutHost* tryout = extensions.Tryout(); tryout != nullptr) {
//       (void)tryout->RunInSession(Delegate<void(Engine&)>::CreateLambda(
//           [&](Engine& engine) noexcept { Activate(engine, mix); }));
//   }
class ShellTryoutHost {
public:
    // 도는 세션(플레이어가 여럿이면 주 플레이어의 게임)의 설정 문맥 안에서 run을 바로 한 번 부른다.
    // 오류: 도는 세션 없음(끝내기를 요청한 세션 포함) NotReady, Tryout 프레임, 시작·끝 처리, 다른
    // RunInSession 안 Busy. 오류면 부르지 않는다.
    virtual Result<void> RunInSession(const Delegate<void(Engine&)>& run) noexcept = 0;

    // 플레이어가 여럿이면 도는 게임마다 한 번씩 부른다(Docs/Design/RocksStrata 57.4절). 하나면
    // RunInSession과 같다. 게임마다 그 게임의 설정 문맥이고, 끝내기를 요청한 게임은 건너뛴다.
    // 게임을 구별할 때는 함께 주는 세션의 번호를 쓴다. 오류는 RunInSession과 같다(부를 게임이
    // 하나도 없으면 NotReady).
    virtual Result<void>
    RunInEverySession(const Delegate<void(Engine&, const ShellTryoutSession&)>& run) noexcept = 0;

    // 도는 세션에 extension(확장 번호)이 들어 있으면 그 자리에서 끝내고 Engine을 부순다. 그 밖에는
    // 할 일이 없다. RunInSession이 Busy인 자리에서는 끝낼 수 없어 끝내기만 요청하고 거짓이다.
    // ShellExtensions가 등록을 놓을 때 부른다.
    virtual bool EndSessionOf(uint64 extension) noexcept = 0;

protected:
    ~ShellTryoutHost() = default;
};

} // namespace rocks::editor
