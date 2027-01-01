#pragma once

#include "SourceShowcaseFrame.h"

#include <Core/Result.h>

namespace rocks {

class AssetDatabaseLock;

} // namespace rocks

namespace sandbox {

namespace screen {
class ScreenRenderer;
} // namespace screen

// 에디터 에셋 소스로 도는 쇼케이스 맵이다(Docs/Design/Terrain 14.7.4절). 엔진 호스트는 이
// 함수들만 알고, 맵의 내용과 판정은 구현이 갖는다. 구현은 Programs/Sandbox/EditorSource에 두어
// SandboxSource 모듈만 컴파일한다.
//
// 사용 예(RunEngine):
//   auto made = CreateSourceShowcase(allocator, options.showcase, packages, options.capturePath);
//   game.sourceShowcase = made.Value().Get();     // 기본 맵 대신 Populate가 World를 채운다
//   ... 프레임마다 showcase.Update(frame) ...      // 참이면 실행을 끝낸다
//   showcase.LeaveWorld();
//   engine.Shutdown();
//   exitCode = showcase.Finish(screen->Renderer()) ? 0 : 1;
//
// 수명: World를 채우는 Engine보다 오래 산다. 스레드: 게임 스레드에서만 부른다.
class SourceShowcase {
public:
    virtual ~SourceShowcase() = default;

    // World를 채운다(맵을 여는 동안 한 번). 오류면 맵 열기가 그 오류로 실패한다. `--save-level`은
    // 화면 없는 에디터 World를 채운 뒤 Complete를 부르고 저장한다(SourceLevelSave.h). 그때는
    // Update와 Finish를 부르지 않는다.
    virtual rocks::Result<void> Populate(rocks::World& world) noexcept = 0;

    // `--save-level`이 World를 만들기 전에 한 번 부른다. 레벨이 참조할 에셋 패키지(예: 효과
    // 시스템)를 이 쇼케이스가 만들 때, 그 패키지를 먼저 저장해 AssetId를 확정한다(Docs/Design/
    // Plume/10-Renderers/10.20-Pu6eSandboxScene.ko.md 10.20.3절 PUD451). lock은 프로젝트의 잡은
    // 쓰기 잠금이다. 다시 저장해도 같은 AssetId를 쓴다. 오류면 레벨을 저장하지 않고 실행이 종료
    // 코드 1로 끝난다(까닭은 구현이 Error로 남긴다). 만들 패키지가 없으면 둘 필요가 없다.
    virtual rocks::Result<void> SaveAssets(const rocks::AssetDatabaseLock& lock) noexcept {
        (void)lock;
        return rocks::Result<void>::Success();
    }

    // Update가 단계로 나눠 장면을 바꾸는 쇼케이스가, 레벨로 저장할 모습을 여기서 한 번에 만든다
    // (`--save-level`만 부른다). Populate가 장면을 다 만들면 둘 필요가 없다.
    virtual rocks::Result<void> Complete(rocks::World& world) noexcept {
        (void)world;
        return rocks::Result<void>::Success();
    }

    // 프레임 끝, 화면에 프레임을 넘기기 바로 앞에 부른다. Populate처럼 World의 접근 범위
    // (ObjectAccessScope) 안이라 지형 편집 함수를 그대로 부를 수 있다. 할 일을 다 했거나 이어 갈
    // 수 없으면 참이고, 호스트가 실행을 끝낸다. 까닭은 구현이 로그로 남긴다.
    virtual bool Update(const SourceShowcaseFrame& frame) noexcept = 0;

    // 실행이 끝나고 Engine Shutdown 앞에 한 번 부른다. World를 빌린 것을 여기서 놓는다. Update가 한
    // 번도 불리지 않았어도 부른다.
    virtual void LeaveWorld() noexcept {
    }

    // Engine Shutdown 뒤(렌더 lane이 끝난 뒤)에 남긴 화면을 판정한다. 거짓이면 실행이 실패로
    // 끝난다. 까닭은 구현이 Error로 남긴다.
    virtual bool Finish(const screen::ScreenRenderer& renderer) noexcept = 0;
};

} // namespace sandbox
