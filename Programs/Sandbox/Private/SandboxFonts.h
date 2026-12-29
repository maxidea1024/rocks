#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>

namespace rocks::ui {

class Application;
class TextShaper;
class UiRenderer;

} // namespace rocks::ui

namespace rocks {

class AssetManager;

} // namespace rocks

namespace sandbox {

using namespace rocks;

// Sandbox 게임 UI의 글꼴 서비스다(Docs/Design/UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md
// 53.7.5절 6항 d — UH3e4). 데스크톱의 Debug·Development 빌드(SANDBOX_TOOL_FONTS)는 저장소 도구
// 글꼴(ToolFontSet)과 글꼴 backend(TextLayoutBackend)로 셰이퍼를 만든다. 다른 빌드에는 글꼴이 없다
// — 엔진 기본 글꼴 에셋(글꼴 설계 FT7)이 생기면 그것으로 바꾼다. 위젯이 고른 글꼴 에셋은 엔진
// AssetManager에서 읽는다(53.21.6절).
//
// 사용 예(창 렌더 시작 뒤, 엔진 Run 전):
//   SandboxFonts fonts(allocator);
//   auto loaded = fonts.Load(screenHost->UiRenderer(), &assets->Manager());
//   if (loaded && loaded.Value()) {
//       screenHost->AttachFonts(&fonts);        // 프레임마다 BeginFrame·Upload
//       hud.SetTextShaper(fonts.Shaper());
//   }
//
// 수명: renderer와 allocator(작업 스레드도 쓴다 — FontText)는 이 객체보다 오래 산다. 셰이퍼를 쓴
// Element가 모두 사라진 뒤, 렌더 lane과 AssetManager를 멈추기(엔진 Shutdown) 전에 부순다. 텍스트
// 라이브러리(ICU)가 읽는 자료를 쥐므로 부순 뒤에는 이 프로세스에서 글꼴을 다시 만들지 않는다.
// 스레드: 게임 lane이다.
class SandboxFonts {
public:
    // BeginFrame이 바꾼 것이다.
    struct Changes {
        // 글자 설정이나 글꼴 언어가 바뀌었거나 글리프 cache를 비웠다. 부르는 쪽이 화면마다 다시
        // 셰이핑하게 한다 (Application·WorldWidgetSubsystem의 InvalidateTextShaping).
        bool shaping = false;
        // 거리장 글리프가 자리표시에서 바뀌었다(그리기 목록은 그대로다). 부르는 쪽이 보관 표면을
        // 다시 그리게 한다(GameViewportUi·WorldWidgetSubsystem의 InvalidateSurfaces).
        bool glyphs = false;
        // 이 프레임에 하지 못한 일의 첫 오류다(다음 프레임이 다시 시도한다). 위 두 값은 오류가
        // 있어도 맞으므로 늘 전한다 — 글리프 cache를 비운 프레임을 놓치면 화면이 옛 글자를 든다.
        ErrorCode error = ErrorCode::None;
    };

    explicit SandboxFonts(Allocator& allocator) noexcept;
    ~SandboxFonts() noexcept;
    SandboxFonts(const SandboxFonts&) = delete;
    SandboxFonts& operator=(const SandboxFonts&) = delete;

    // 이 빌드가 글꼴을 가지는지다(SANDBOX_TOOL_FONTS — 거짓이면 Load가 거짓이다).
    static constexpr bool IsSupported() noexcept {
        return SANDBOX_TOOL_FONTS != 0;
    }

    // 글꼴을 읽고 셰이퍼를 만든다. 참이면 준비됐다. 거짓이면 이 빌드에 글꼴이 없다(로그 없음 —
    // 부르는 쪽이 무엇을 빼는지 알린다). 오류(원인 Error 로그와 함께): 글꼴 파일·ICU 데이터·backend
    // 준비 실패, 할당 실패, 두 번째 호출 Busy.
    // assets는 글꼴 에셋을 읽을 곳이다. null이면 위젯이 고른 글꼴 대신 기본 글꼴로 그린다.
    Result<bool> Load(ui::UiRenderer& renderer, AssetManager* assets) noexcept;

    // 셰이퍼다(준비 전·글꼴 없는 빌드면 null).
    SharedPtr<ui::TextShaper> Shaper() const noexcept;

    // 아직 읽는 글꼴 에셋이나 글꼴 파일(ui.font.async_lazy_load)이 있는지다(캡처가 기다린다).
    bool IsLoading() const noexcept;

    // 글꼴 언어를 지금 텍스트 문맥(--culture)에, 글자 설정을 ui.font.*·ui.text.* 값에 맞추고 밀린
    // 글리프 생성과 요청된 글리프 cache 비움을 하고, 다 읽은 글꼴 에셋을 반영한다. 에셋을 Pump한
    // 뒤 이 글꼴을 쓰는 화면을 기록하기 앞에서, 설정 문맥이 묶인 스레드에서 프레임마다 한 번
    // 부른다. 준비 전이면 아무것도 하지 않는다.
    Changes BeginFrame() noexcept;

    // 기록하며 새로 래스터한 글리프를 GPU에 올린다. 기록 뒤, 프레임을 제출하기 앞에서 부른다.
    // 준비 전이면 아무것도 하지 않는다. 오류: 텍스처 만들기·업로드의 오류.
    Result<void> Upload() noexcept;

private:
    struct State;

    // 글꼴 없는 빌드는 쓰지 않는다.
    [[maybe_unused]] Allocator& allocator_;
    UniquePtr<State> state_;
};

} // namespace sandbox
