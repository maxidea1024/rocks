#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>

namespace rocks {

class ModuleLoader;

} // namespace rocks

namespace rocks::ui {

class Element;

// UG6b 픽셀 장면 `SandboxHud`의 크기와 이름이다(Docs/Design/UiToolkit/51-Ut5Completion/
// 51.10-Ug6Design.ko.md UG6b 1항 — Sandbox 엔진 창 1280×720과 같다).
inline constexpr StringView SandboxHudPixelSceneName = "SandboxHud";
inline constexpr uint32 SandboxHudPixelWidth = 1280;
inline constexpr uint32 SandboxHudPixelHeight = 720;
// TestContent 쿠킹 폴더다(저장소 루트 기준, 뒤에 `/<실행 프로파일>`).
inline constexpr StringView SandboxHudCookDirectory = "Programs/Sandbox/TestContent/Saved/Cooked";
// HUD 위젯 에셋 경로다(UiSampleContent SandboxHudPath와 같다 — UiDemo는 그 Developer 모듈을
// 링크하지 않는다).
inline constexpr StringView SandboxHudPixelAssetPath = "/Game/Ui/W_SandboxHud";

// TestContent 쿠킹의 Sandbox HUD를 읽어 장면 루트 Element로 만든다(UG6b 1항). 엔진 없이 단독
// AssetManager(asset-load-cooked와 같은 구성)로 HUD 패키지를 동기 로드해 Compile하고, 장면용
// Registry에 Instantiate한 UserWidget의 Element를 든다. 플레이어가 없어 동작 표시줄은 빈다.
//
// 사용 예(UiDemo --pixel-check):
//   SandboxHudPixelSource hud(allocator);
//   auto loaded = hud.Load(context.Modules());
//   if (loaded && loaded.Value()) { /* hud.Root()를 그린다 */ }
//   else if (loaded) { /* Warning: hud.CookRoot()에 쿠킹이 없다 */ }
//
// 수명: Root()를 쥔 Application이 루트를 놓은 뒤 이 객체를 부순다. 게임 lane(만든 스레드)에서만
// 쓴다.
class SandboxHudPixelSource {
public:
    explicit SandboxHudPixelSource(Allocator& allocator) noexcept;
    ~SandboxHudPixelSource() noexcept;
    SandboxHudPixelSource(const SandboxHudPixelSource&) = delete;
    SandboxHudPixelSource& operator=(const SandboxHudPixelSource&) = delete;

    // HUD를 읽는다. 참이면 읽었고 Root()가 있다. 거짓이면 쿠킹 매니페스트가 없다(CookRoot()가 찾은
    // 경로). 오류(원인 Error 로그와 함께): 저장소 경로를 못 찾음, 매니페스트 읽기·해석, 타입 모듈
    // 시작, 로더 시작, HUD 경로가 매니페스트에 없음 NotFound, 로드·Compile·Instantiate·Element
    // 만들기의 오류. 실패하면 만든 것을 모두 놓는다. 한 번만 부른다(두 번째는 Busy).
    Result<bool> Load(ModuleLoader& modules) noexcept;

    // 읽은 HUD의 루트 Element다(읽지 않았으면 null).
    SharedPtr<Element> Root() const noexcept;

    // 찾은 쿠킹 루트다(Load 뒤 — 못 찾았으면 빈 문자열).
    StringView CookRoot() const noexcept {
        return root_.View();
    }

private:
    struct State;

    // 만든 것을 거꾸로 놓는다(Element → 인스턴스 → Registry → AssetManager → worker → IO → 타입).
    void Release() noexcept;

    Allocator& allocator_;
    String root_;
    UniquePtr<State> state_;
    bool loadCalled_ = false;
};

} // namespace rocks::ui
