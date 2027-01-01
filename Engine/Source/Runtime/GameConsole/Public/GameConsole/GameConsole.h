#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <GameConsole/GameConsoleDesc.h>
#include <Input/InputEvent.h>

namespace rocks {

class GameViewportUi;

namespace detail {

class GameConsoleWindow;

} // namespace detail

// 게임 창 하나의 콘솔이다(Docs/Design/GameConsole.ko.md 4장, UE UConsole). 키를 누르면 게임 화면
// 위쪽에 로그와 입력 줄이 열린다. 열린 동안 게임은 멈추지 않고 입력만 받지 않는다.
//
// 창은 처음 열 때 만든다. 닫혀 있는 동안에는 숨기고 로그도 다시 읽지 않는다.
//
// 사용 예(호스트, 게임 lane):
//   GameConsole console(allocator);
//   if (auto attached = console.Attach(viewport, {.settings = &config, .log = ring,
//                                                 .shaper = shaper}); !attached) { /* Warning */ }
//   ... 프레임마다, 입력을 거르기 전에 ...
//   for (const input::InputEvent& event : events) {
//       if (!console.HandleKey(event)) { (void)rest.TryPushBack(event); }
//   }
//   (void)filter.Filter(client, viewport, rest.View(), toGame);
//   ... viewport를 그리기 전에 ...
//   console.Update();
//
// 수명: Attach에 준 viewport와 settings는 이 객체보다 오래 산다. 스레드: 게임 lane.
class ROCKS_GAMECONSOLE_API GameConsole {
public:
    explicit GameConsole(Allocator& allocator) noexcept;
    // 열려 있으면 닫고 창을 viewport에서 뗀다.
    ~GameConsole() noexcept;
    GameConsole(const GameConsole&) = delete;
    GameConsole& operator=(const GameConsole&) = delete;

    // viewport에 붙인다. 창은 아직 만들지 않는다. 오류: 이미 붙었으면 AlreadyExists, settings나
    // log가 없으면 InvalidArgument, 콘솔 입력을 받지 않는 문맥이면 Unsupported(출시 빌드의 기본 —
    // ConfigContext::AcceptsConsoleInput), viewport를 만들기 전이거나 셰이퍼가 없으면 NotReady,
    // 할당 실패.
    Result<void> Attach(GameViewportUi& viewport, const GameConsoleDesc& desc) noexcept;

    // 여는 키면 창을 여닫고 참이다. 그 키의 반복과 놓음, 그 키가 낸 글자도 참이다. 참인 사건은
    // 게임과 UI에 주지 않는다. 입력을 거르기(GameInputFilter) 전에 사건마다 차례대로 부른다.
    // 여는 데 실패하면 Error 로그를 남긴다.
    bool HandleKey(const input::InputEvent& event) noexcept;
    // 글자 크기와 높이를 지금 화면과 설정에 맞추고, 바꾼 높이를 저장한다. 프레임마다 viewport를
    // 그리기 전에 부른다.
    void Update() noexcept;

    // 창을 연다. 이미 열려 있으면 성공이다. 오류: 붙지 않았으면 NotReady, 다른 층이 입력을 받고
    // 있거나 UI의 포커스 알림 안이면 Busy, 창을 만들지 못하면 그 오류. 오류면 닫힌 채다.
    Result<void> Open() noexcept;
    // 창을 닫는다. 조합하던 글자는 확정되어 입력 줄에 남고 실행되지 않는다. 닫혀 있으면 아무것도
    // 하지 않는다.
    void Close() noexcept;
    bool IsOpen() const noexcept;

private:
    Allocator& allocator_;
    // Attach에서 만든다.
    UniquePtr<detail::GameConsoleWindow> window_;
    // 눌려 있는 여는 키다. 반복과 놓음을 삼킨다.
    input::Key heldKey_ = input::Key::None;
    // 여는 키가 낸 글자를 버리는 중이다.
    bool dropsText_ = false;
};

} // namespace rocks
