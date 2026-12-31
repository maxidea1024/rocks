#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <GameFonts/GameFontAssets.h>

namespace rocks {

class AssetManager;

} // namespace rocks

namespace rocks::ui {

class TextShaper;
class UiRenderer;

// 게임 UI의 글꼴 서비스다(Docs/Design/Font 15.6절). 쿠킹한 엔진 에셋에서 ICU 자료와 엔진 글꼴을
// 읽고, 게임의 모든 글자가 쓰는 셰이퍼를 만든다. UI 렌더러를 쥔 호스트가 이 서비스도 쥔다.
//
// - 글꼴을 고르지 않은 글자는 GameFontAssets::defaultFont로 그린다. 위젯이 고른 글꼴 에셋과 같은
//   길로 푼다: 언어별 판과 다시 저장한 판을 따라가고, 읽지 못하면 Warning을 남기고 엔진 글꼴로
//   그린다.
// - 글꼴 파일은 엔진 글꼴의 Regular만 시작할 때 연다. 나머지는 글자가 처음 필요로 할 때 연다.
//
// 사용 예(창 렌더 시작 뒤, 엔진 Run 전):
//   ui::GameFontService fonts(allocator);
//   const auto* settings = FindEngineFontSettings(engine.Settings());
//   const ui::GameFontAssets use{.defaultFont = DefaultGameFont(settings, assets)};
//   if (auto loaded = fonts.Load(renderer, assets, use); loaded) {
//       hud.SetTextShaper(fonts.Shaper());
//   }
//   ... 프레임마다, 에셋을 Pump한 뒤 ...
//   const auto changes = fonts.BeginFrame();
//   if (changes.shaping) { app.InvalidateTextShaping(); }
//   ... 화면 기록 ...
//   (void)fonts.Upload();
//
// 수명: renderer와 allocator(작업 스레드도 쓴다 — FontText)는 이 객체보다 오래 산다. 셰이퍼를 쓴
// Element가 모두 사라진 뒤, 렌더 lane과 AssetManager를 멈추기(엔진 Shutdown) 전에 부순다. 부순 뒤
// 새로 만들 수 있다. 스레드: 게임 lane이다.
class ROCKS_GAMEFONTS_API GameFontService {
public:
    // BeginFrame이 바꾼 것이다.
    struct Changes {
        // 글자 설정이나 글꼴 언어가 바뀌었거나, 글꼴이 준비되었거나, 글리프 cache를 비웠다. 부르는
        // 쪽이 화면마다 다시 셰이핑하게 한다(Application·WorldWidgetSubsystem의
        // InvalidateTextShaping).
        bool shaping = false;
        // 거리장 글리프가 자리표시에서 바뀌었다(그리기 목록은 그대로다). 부르는 쪽이 보관 표면을
        // 다시 그리게 한다(GameViewportUi·WorldWidgetSubsystem의 InvalidateSurfaces).
        bool glyphs = false;
        // 이 프레임에 하지 못한 일의 첫 오류다(다음 프레임이 다시 시도한다). 위 두 값은 오류가
        // 있어도 맞으므로 늘 전한다 — 글리프 cache를 비운 프레임을 놓치면 화면이 옛 글자를 든다.
        ErrorCode error = ErrorCode::None;
    };

    explicit GameFontService(Allocator& allocator) noexcept;
    ~GameFontService() noexcept;
    GameFontService(const GameFontService&) = delete;
    GameFontService& operator=(const GameFontService&) = delete;

    // 글꼴을 읽고 셰이퍼를 만든다. 에셋을 동기로 읽으므로 AssetManager::LoadBlocking을 부를 수 있는
    // 자리(엔진 초기화 뒤, 프레임 밖)에서 부른다.
    //
    // 오류(원인 Error 로그와 함께, 이때 이 객체는 부르기 전 그대로라 다시 부를 수 있다): 두 번째
    // 호출은 Busy. ICU 자료나 엔진 글꼴 에셋이 없거나 읽지 못하면 그 오류다 — 대개 콘텐츠를
    // 쿠킹하지 않았거나 옛 판으로 쿠킹한 것이다. 엔진 글꼴의 구성을 쓸 수 없거나(까닭은 앞의
    // Warning) 자료의 판이 링크한 ICU와 다르면 InvalidArgument, 할당 실패는 OutOfMemory다.
    // defaultFont를 읽지 못하는 것은 오류가 아니다(위 설명).
    Result<void> Load(UiRenderer& renderer, AssetManager& assets,
                      const GameFontAssets& use = {}) noexcept;

    // 셰이퍼다(준비 전이면 null).
    SharedPtr<TextShaper> Shaper() const noexcept;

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

    Allocator& allocator_;
    UniquePtr<State> state_;
};

} // namespace rocks::ui
