#pragma once

#include "PixelScenes.h"

#include <Core/Containers/Span.h>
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
class FontText;

// TestContent 쿠킹 폴더다(저장소 루트 기준, 뒤에 `/<실행 프로파일>`).
inline constexpr StringView SandboxPixelCookDirectory = "Programs/Sandbox/TestContent/Saved/Cooked";

// 쿠킹된 Sandbox 화면 장면 하나다. root가 null이고 failed가 거짓이면 쿠킹이 없다는 뜻이다(대조는
// 건너뛰고 기준 쓰기는 실패). failed는 쿠킹은 있으나 읽지 못했다는 뜻이다(낡은 쿠킹 — 원인은 로드가
// Error로 남겼다). scene은 이름·크기·배치 프레임 수만 쓴다(build·mask 없음).
struct CookedPixelScene {
    PixelScene scene;
    SharedPtr<Element> root;
    bool failed = false;
};

// TestContent 쿠킹의 Sandbox 화면을 읽어 픽셀 장면 루트 Element로 만든다. 엔진 없이 단독
// AssetManager(asset-load-cooked와 같은 구성)로 Widget 에셋을 동기 로드해 Compile하고 장면용
// Registry에 Instantiate한다. 장면은 둘이다(크기는 Sandbox 엔진 창 1280×720):
//   SandboxHud — W_SandboxHud(Docs/Design/UiToolkit/51-Ut5Completion/51.10-Ug6Design.ko.md UG6b
//     1항). 플레이어가 없어 동작 표시줄은 빈다.
//   Inventory — 화면 스택 위 W_Inventory와 항목 1만 InventoryViewModel(53-Ut6Completion/
//     53.07-Uh3Design.ko.md 53.7.5절 UH3e4). 목록이 엔트리를 배치 뒤에 만들므로 몇 프레임을
//     배치한다.
//
// 사용 예(UiDemo --pixel-check):
//   SandboxPixelSource sandbox(allocator);
//   auto loaded = sandbox.Load(context.Modules(), font);
//   options.cookedScenes = sandbox.Scenes();   // 못 읽은 장면은 failed
//   options.cookRoot = sandbox.CookRoot();
//
// 수명: 장면 root를 쥔 Application이 루트를 놓은 뒤 이 객체를 부순다. Load에 준 font가 이
// 객체보다 오래 산다. 게임 lane(만든 스레드)에서만 쓴다.
class SandboxPixelSource {
public:
    explicit SandboxPixelSource(Allocator& allocator) noexcept;
    ~SandboxPixelSource() noexcept;
    SandboxPixelSource(const SandboxPixelSource&) = delete;
    SandboxPixelSource& operator=(const SandboxPixelSource&) = delete;

    // 두 장면을 읽는다. 글자는 font로 셰이핑한다. 참이면 쿠킹이 있고 장면마다 root나 failed가
    // 정해졌다(한 장면을 못 읽어도 다른 장면은 그대로다). 거짓이면 쿠킹 매니페스트가 없다.
    // 오류(원인 Error 로그와 함께): 저장소 경로를 못 찾음, 매니페스트 읽기·해석, 타입 모듈·로더
    // 시작 — 모든 장면이 failed다. 한 번만 부른다(두 번째는 Busy).
    Result<bool> Load(ModuleLoader& modules, FontText& font) noexcept;

    // 장면이다(이 객체 수명 — Load 뒤에 읽는다).
    Span<const CookedPixelScene> Scenes() const noexcept {
        return Span<const CookedPixelScene>(scenes_);
    }

    // 찾은 쿠킹 루트다(Load 뒤 — 못 찾았으면 빈 문자열).
    StringView CookRoot() const noexcept {
        return root_.View();
    }

private:
    struct State;

    static constexpr usize HudIndex = 0;
    static constexpr usize InventoryIndex = 1;
    static constexpr usize SceneCount = 2;

    // Load의 본체다(실패면 부르는 쪽이 모두 놓고 failed를 켠다).
    Result<bool> Open(ModuleLoader& modules, FontText& font) noexcept;
    // 만든 것을 거꾸로 놓는다(Element → 인스턴스 → Registry → AssetManager → worker → IO → 타입).
    void Release() noexcept;

    Allocator& allocator_;
    String root_;
    UniquePtr<State> state_;
    CookedPixelScene scenes_[SceneCount];
    bool loadCalled_ = false;
};

} // namespace rocks::ui
