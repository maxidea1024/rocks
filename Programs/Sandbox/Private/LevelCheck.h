#pragma once

#include "SourceShowcaseFrame.h"

namespace sandbox {

namespace screen {
class ScreenRenderer;
} // namespace screen

// 열린 레벨을 단계로 구동하고 화면을 남겨 판정하는 검사다(Docs/Design/Plume/10-Renderers/
// 10.20-Pu6eSandboxScene.ko.md 10.20.4절 PUD458). 같은 구현을 두 호스트가 구동한다.
//
// - SandboxSource: 소스 쇼케이스(SourceShowcase)의 Update·LeaveWorld·Finish가 그대로 부른다.
// - Sandbox: `--level=<경로> --level-check=<이름>`이면 엔진 호스트가 프레임 끝마다 부른다.
//
// 사용 예(RunEngine):
//   auto made = CreateLevelCheck(allocator, options.levelCheck, options.capturePath);
//   ... 프레임마다 check.Update(frame) ...       // 참이면 실행을 끝낸다
//   check.LeaveWorld();
//   engine.Shutdown();
//   exitCode = check.Finish(screen->Renderer()) ? 0 : 1;
//
// 호스트는 검사가 도는 동안 스스로 캡처를 요청하지 않는다(검사가 RequestCapture·SetCaptureSlot을
// 한다). slot 0의 화면은 호스트가 `--capture` 경로에 쓴다. 수명: World를 채우는 Engine보다 오래
// 산다. 스레드: 게임 스레드에서만 부른다.
class LevelCheck {
public:
    virtual ~LevelCheck() = default;

    // 프레임 끝, 화면에 프레임을 넘기기 바로 앞에 부른다(World 접근 범위 안). 검사를 다 했거나 이어
    // 갈 수 없으면 참이고, 호스트가 실행을 끝낸다. 까닭은 구현이 로그로 남긴다.
    virtual bool Update(const SourceShowcaseFrame& frame) noexcept = 0;

    // 실행이 끝나고 Engine Shutdown 앞에 한 번 부른다. World를 빌린 것을 여기서 놓는다.
    virtual void LeaveWorld() noexcept {
    }

    // Engine Shutdown 뒤(렌더 lane이 끝난 뒤)에 남긴 화면을 판정한다. 단계를 다 돌지
    // 못했으면(프레임 상한·창 닫기) 멈춘 단계와 까닭을 Error로 남기고 거짓이다.
    virtual bool Finish(const screen::ScreenRenderer& renderer) noexcept = 0;
};

} // namespace sandbox
