#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Math/Rect.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Input/InputEvent.h>
#include <PlatformWindow/Window.h>
#include <PlatformWindow/WindowIconImage.h>
#include <UiCore/ChildWindowService.h>
#include <UiCore/FrameTime.h>
#include <UiCore/ModalWindowService.h>
#include <UiCore/Rendering/UiDrawBuffer.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/SystemModalService.h>
#include <UiFramework/Text/TextKeyViewer.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Text/FontText.h>
#include <UiWindowHost/Window/FrameSamples.h>
#include <UiWindowHost/Window/FrameStats.h>
#include <UiWindowHost/Window/PickedText.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSetListener.h>

namespace rocks::ui {

// 여러 UiWindow의 프레임 루프다(Docs/Design/UiToolkit 33.5절 — UE FSlateApplication::Tick·
// PrivateDrawWindows). 렌더러·벡터 이미지 atlas는 호출자 소유이고 집합보다 오래 산다. 스타일
// 등록부는 첫 창을 만들 때 한 번 만들어 모든 창 Application이 함께 쓴다(앱 스타일은 기본
// EditorStyle — 20.11절). 명령 목록은 창 Application마다 같은 목록을 건다.
//
// 한 바퀴(Step): (1) 펌프 수준 메시지 처리 후 창마다 TakeEvents, (2) 입력 라우팅, (3) 크기 반영·
// 배치·표면 기록, 다시 그릴 창을 한 버퍼에 쌓음, (4) atlas 업로드 → 한 번에 제출 → 프레임 진행,
// (5) 닫힌 창 정리. Step은 기다리지 않는다(시험·self-test가 직접 돌린다). Run은 그린 것이 없으면
// 모든 Application의 다음 타이머 마감까지(상한 있음) 기다린다.
//
// 사용 예:
//   UiWindowSet windows(allocator, renderer, commands, icons, makeTitle);
//   windows.SetMainMenu(makeMenu);
//   auto primary = windows.Add(Move(window), content, Invariant("Rocks Strata"));
//   if (!primary) { return primary.Error(); }
//   DockWindowController docks(allocator, windows);     // 확장 지점(ToolElements)
//   (void)docks.Attach(*primary.Value(), area);
//   auto ran = windows.Run();                           // 주 창이 닫힐 때까지
class ROCKS_UIWINDOWHOST_API UiWindowSet {
public:
    // 글자 레이블을 font 양식으로 묶어 만든다(직접 그린 창 테두리의 제목과 창 버튼 툴팁 — 묶어야
    // 언어 전환을 따른다, 보통 MakeStyledLabel — Docs/Design/Localization 9.2b절 LZ2b5).
    using TitleFactory = Delegate<Result<SharedPtr<TextLabel>>(const Text&, const FontStyle&)>;
    // 주 창 제목 막대 왼쪽(OS 테두리면 내용 위 줄)에 둘 주 메뉴를 만든다(그 창의 Application과 창
    // — UiToolkit 9.1절 UW7c).
    using MainMenuFactory = Delegate<Result<SharedPtr<Element>>(Application&, platform::Window&)>;

    UiWindowSet(Allocator& allocator, UiRenderer& renderer, const SharedPtr<CommandList>& commands,
                VectorImageAtlas& icons, TitleFactory&& makeTitle) noexcept;
    ~UiWindowSet() noexcept;

    UiWindowSet(const UiWindowSet&) = delete;
    UiWindowSet& operator=(const UiWindowSet&) = delete;

    // 창마다 단계별 프레임 시간을 로그로 남긴다(--frame-stats, 19.5절). 창을 더하기 전에 부른다.
    void SetFrameStats(bool enabled) noexcept;
    // Step마다 프레임 표본 한 행(창 단계 합 + 제출·slot 대기)을 samples에
    // 더한다(Docs/Design/UiToolkit 50.2절 — 예산 측정). samples가 차면 더하지 않는다. nullptr이면
    // 뗀다. samples는 단 동안 살아 있어야 한다. 제출이 없는 Step(그릴 창이 없음)도 행
    // 하나다(drawnWindows 0 — 측정하는 쪽이 거른다).
    void SetFrameSamples(FrameSamples* samples) noexcept;

    // 머티리얼 시간의 시계다(초, 줄지 않는 값 — Docs/Design/UiToolkit 41.15절 개정 22 1항). 비우면
    // 단조 시계다. 그리는 프레임마다 한 번 원점(이 집합을 만들거나 시계를 바꾼 때) 기준 초를
    // 버퍼에 넣는다(UE FPlatformTime::Seconds() - GStartTime — float 정밀도). 시험이 고정 시계를
    // 넣는다.
    void SetMaterialClock(ClockFunction&& clock) noexcept;

    // 새 창의 OS 아이콘(19.6절)과 스포이드 커서 그림·hotspot(25.2절)이다. 그림은 이 객체보다 오래
    // 살아야 한다. Add가 창마다 커서 그림을 건다(걸지 못하면 원인을 Info로 남기고 Crosshair).
    void SetWindowImages(Span<const platform::WindowIconImage> icons,
                         Span<const platform::WindowIconImage> eyeDropperCursor,
                         Vec2 eyeDropperHotspot) noexcept;

    // 주 창(첫 창)의 주 메뉴다. 주 창을 더하기 전에 부른다(비우면 메뉴 없이).
    void SetMainMenu(MainMenuFactory&& makeMenu) noexcept;
    // 직접 그린 주 창의 앱 아이콘을 크게 그려 제목 막대와 내용의 첫 줄에 걸친다(UE "AppIcon" — 메뉴
    // 막대와 메이저 탭 줄이 있는 창). 주 창을 더하기 전에 부른다. 내용의 첫 줄은 왼쪽
    // WindowLargeIconTabInset을 비워야 한다(DockManager::SetTabWellInset).
    void SetLargeAppIcon(bool large) noexcept {
        largeAppIcon_ = large;
    }

    // 백그라운드 갱신이다(33.13절): Step 맨 앞과 modal 루프 안 바로 그리기(크기 조절·OS 파일
    // 끌기) 앞에서 부르고, 참(비동기 작업이 남음)이면 Run의 유휴 대기 상한을
    // BackgroundUpdateMilliseconds로 줄인다. 원격 이미지 완료 반영 같은 일에 쓴다. 잡은 대상은
    // 집합보다 오래 살아야 한다. 갱신 안에서 창을 더하거나 빼지 않는다(그 일은 SetFrameUpdate).
    //
    // 사용 예:
    //   windows.SetBackgroundUpdate(Delegate<bool()>::CreateLambda(
    //       [&presenter]() noexcept { return presenter.Pump(); }));
    void SetBackgroundUpdate(Delegate<bool()>&& update) noexcept;

    // 프레임 갱신이다(Docs/Design/UiToolkit 33.16절): Step 맨 앞, 백그라운드 갱신 바로 뒤에 한 번
    // 부른다(OS 메시지 처리·창 갱신 전). live resize·OS 파일 끌기의 바로 그리기에서는 부르지
    // 않으므로 안에서 창을 더하거나(Add·AddModalWindow) 모달을 닫아도(CloseModalWindow) 된다 — 더한
    // 창은 같은 Step에서 갱신되고 닫은 모달은 같은 Step에서 빠진다. 잡은 대상은 집합보다 오래
    // 산다. 비우면 부르지 않는다.
    //
    // 사용 예(백그라운드 갱신이 당긴 상태로 창을 여닫기):
    //   windows.SetFrameUpdate(Delegate<void()>::CreateLambda(
    //       [&progress]() noexcept { progress.SyncWindow(); }));
    void SetFrameUpdate(Delegate<void()>&& update) noexcept;

    // 그리기 앞 갱신이다(Docs/Design/UiToolkit 33.22절): 창마다 갱신(입력·배치·그리기 목록)이 끝난
    // 뒤, 그 프레임 제출 바로 앞에서 한 번 부른다. Step과 바로 그리기(live resize·OS 파일 끌기)에서
    // 둘 다 부르고, 모달 프레임(PumpModalFrame)과 창 캡처(CaptureWindow)에서는 부르지 않는다.
    // 그린 창이 없어도 부른다. 이번 프레임 배치 크기로 장면을 렌더 lane에 먼저 내는 일(Strata 레벨
    // viewport)에 쓴다. 안에서 창을 더하거나 빼지 않는다(그 일은 SetFrameUpdate). 안에서 바꾼 요소
    // 상태는 다음 프레임에 그려진다. 잡은 대상은 집합보다 오래 산다. 비우면 부르지 않는다.
    //
    // 사용 예:
    //   windows.SetPreDrawUpdate(Delegate<void()>::CreateLambda(
    //       [&scenes]() noexcept { scenes.Frame(); }));
    void SetPreDrawUpdate(Delegate<void()>&& update) noexcept;

    // 모달 프레임 갱신이다(33.17절): PumpModalFrame 맨 앞에서만 부른다 — 막는 작업 중 진행 창 같은
    // 창을 여닫는 일만 둔다. 프레임 갱신(SetFrameUpdate)은 모달 프레임에서 부르지 않는다(막는 작업
    // 안에서 Tick·자동 저장 같은 프레임 일이 재진입하지 않게). 비우면 부르지 않는다.
    //
    // 사용 예:
    //   windows.SetModalFrameUpdate(Delegate<void()>::CreateLambda(
    //       [&progress]() noexcept { progress.SyncWindow(); }));
    void SetModalFrameUpdate(Delegate<void()>&& update) noexcept;

    // OS 파일 끌기를 켠다(33.13·36.10절 DT3 — 기본 끔). 창을 더하기 전에 부른다 — Add가 창마다 OS
    // drop·drag 처리기를 건다. 단계는 그 창 Application의 외부 끌기(BeginExternalDrag·Update·Leave·
    // Drop)로 가서 요소의 OnDragEnter·OnDragOver·OnDrop이 받고, 연산은 OsFileDragOperation(Win64는
    // Enter부터, 다른 플랫폼은 드롭 때 경로 — 36.10절 개정 4)이다. OS 효과는 받아들임(복사만
    // — 36.9절)이다. 끄는 중(Step이 돌지 않는 OS 모달 루프)에는 루트의 하위 그리기 revision이
    // 바뀌었거나 세션이 시작·끝날 때만 그 창만 바로 그린다. 끄는 동안 요소 콜백이 그 창을
    // Remove하면 다음 Step에서 뺀다.
    //
    // 사용 예:
    //   windows.SetOsFileDragEnabled(true);   // 요소는 OsFileDragOperation을 OnDragOver·OnDrop에서
    //   받는다
    void SetOsFileDragEnabled(bool enabled) noexcept;

    // 창 Application의 앱 스타일 이름이다(기본 EditorStyleName). 첫 창을 더하기 전에 부른다.
    // name은 이 객체보다 오래 살아야 한다(상수).
    void SetAppStyle(StringView name) noexcept;

    // 창 Application이 쓰는 스타일 등록부다(비우면 첫 창이 CreateStandardStyleRegistry로 만든다).
    // 앱 전용 자식 집합(Strata의 StrataStyle 등)을 등록한 등록부를 넘긴다. 첫 창을 더하기 전에
    // 부른다(이미 창이 있으면 InvalidArgument — 창마다 다른 등록부를 쓰지 않는다).
    Result<void> SetStyleRegistry(const SharedPtr<StyleRegistry>& styles) noexcept;

    // 모든 창(이미 있는 창과 이후의 창)의 Application이 쓰는 해석 문맥 공급자다(Docs/Design/
    // Localization 9.2a절 — Application::SetTextContextProvider). 소유하지 않는다(공급자는 이 집합
    // 보다 오래 산다). nullptr이면 기본 공급자(TextContextProviderScope)를 쓴다.
    void SetTextContextProvider(TextContextProvider* provider) noexcept;

    // 모든 창(이미 있는 창과 이후의 창 — 모달·떼어 낸 창 포함)의 Application에 키 보기
    // 전처리기(TextKeyViewer — Docs/Design/Localization 7.8절, Ctrl+Alt+K)를 건다. 개발 빌드
    // 호스트(UiDemo·Strata)가 부른다. shaper는 툴팁 줄을 셰이핑하고 공유로 붙잡는다. 빈 shaper는
    // 모든 창에서 뗀다. 이미 걸려 있으면 새 shaper로 다시 건다.
    //
    // 오류: 할당 실패. 걸지 못한 창은 Error 로그를 남기고 앞 viewer(없었으면 없음)를 그대로
    // 쓰며, 나머지 창에는 끝까지 걸고 첫 오류를 돌려준다. 이후 창에 걸지 못하면 그 창 더하기
    // (Add)가 그 오류로 실패한다.
    //
    // 사용 예:
    //   if constexpr (!IsReleaseBuild) {
    //       if (auto attached = windows.SetTextKeyViewer(shaper); !attached) { return attached; }
    //   }
    Result<void> SetTextKeyViewer(const SharedPtr<TextShaper>& shaper) noexcept;

    // 고른 문구를 받을 쪽이다.
    using TextPickHandler = Delegate<void(const PickedText&)>;

    // 모든 창(이미 있는 창과 이후의 창)의 키 보기에서 Ctrl+Alt+Shift+K로 고른 문구를 받을 쪽이다
    // (Docs/Design/Localization 7.10절 "LZ18c 구현 규칙"). SetTextKeyViewer와 부르는 순서는
    // 상관없다. 키 보기를 걸지 않은 창 집합에서는 아무 일도 없다. 빈 delegate면 떼고, 그 단축키는
    // 지나간다.
    //
    // 단축키를 누른 다음 Step의 맨 앞에서 부른다. 그래서 handler 안에서 CaptureWindow로 문구가
    // 보이던 화면을 찍고 창을 더하거나 닫아도 된다. 그 전에 다시 고르면 마지막 것만 부른다.
    // handler를 바꾸지는 않는다.
    //
    // 사용 예:
    //   windows.SetOnTextPicked(UiWindowSet::TextPickHandler::CreateLambda(
    //       [this](const PickedText& picked) noexcept { OpenTranslation(picked.text); }));
    void SetOnTextPicked(TextPickHandler&& handler) noexcept;

    // 모든 창(이미 있는 창과 이후의 창 — 모달·떼어 낸 창 포함)의 Application에 UI 에셋 해석기를
    // 단다(Docs/Design/UiToolkit 41.16절 4항 — Application::SetAssetResolver). 소유하지 않는다.
    // 해석기를 부수기 전에 nullptr로 뗀다. 오류: 어느 창의 호스트 묶음 할당 실패(첫 오류 — 나머지
    // 창에는 단다).
    Result<void> SetAssetResolver(UiAssetResolver* resolver) noexcept;

    // listener를 등록·해제한다(같은 listener를 두 번 등록하지 않는다). 할당 실패는 OutOfMemory다.
    // listener는 집합보다 먼저 뗀다(남아 있으면 소멸자가 Error로 알린다). hook 안에서 등록·해제해도
    // 되지만 해제된 다음 listener는 그 차례의 hook을 건너뛸 수 있다.
    Result<void> AddListener(UiWindowSetListener& listener) noexcept;
    void RemoveListener(UiWindowSetListener& listener) noexcept;

    // window를 창으로 더한다. 첫 창이 주 창이다. window·content가 비면 InvalidArgument다. title은
    // 창이 복제해 쥐는 제목이다 — 직접 그린 테두리(WindowFrame::Custom)의 제목 막대에 묶고, Step이
    // 호스트 문맥 revision이 바뀔 때마다(첫 Step 포함, 최소화한 창도) 그 창의 언어로 풀어
    // platform::Window::SetTitle에 넘긴다(마지막으로 넘긴 글자와 같으면 넘기지 않는다, 무효 Text면
    // OS 제목을 건드리지 않는다 — Docs/Design/Localization 9.2b절 LZ2b5). 유효한 제목을 풀려면 해석
    // 문맥 공급자(SetTextContextProvider 또는 TextContextProviderScope)가 있어야 한다(없으면 첫
    // Step이 Fatal — 공급자 없는 호스트는 없다). 창 표면 생성은 lane 작업이 끝날 때까지
    // 기다리므로 실패를 바로 안다. 실패하면 만든 것을 거꾸로 풀고 원인을 돌려준다(OutOfMemory,
    // 렌더러 오류 등).
    Result<UiWindow*> Add(UniquePtr<platform::Window> window, const SharedPtr<Element>& content,
                          const Text& title) noexcept;

    // 위 Add에 그 창의 주 메뉴 공장을 더한 것이다(Docs/Design/UiToolkit 33.21절 — UE 에셋 편집기
    // 창마다 자기 메뉴 막대). 메뉴는 직접 그린 테두리면 제목 막대 왼쪽, OS 테두리면 내용 위 줄이다.
    // 공장은 창을 더할 때 그 창의 Application과 창으로 한 번 부른다 — 메뉴 막대는 가속키(Alt+글자·
    // F10)를 그 창 Application에 붙이므로 창 사이에 충돌이 없고, 창을 빼면 Application과 함께
    // 떨어진다. makeMenu가 비면 세 인자 Add와 같다(주 창이면 SetMainMenu의 공장, 아니면 메뉴
    // 없음). 주 창도 makeMenu가 있으면 그것을 쓴다. 오류: 세 인자 Add의 오류와 공장의 오류(창은
    // 더해지지 않는다). 공장이 성공한 뒤 뒤 단계가 실패해도 그 창의 Application은 함께 사라진다 —
    // 공장이 창 밖에 만든 것(메뉴 막대 소유자 등)은 부르는 쪽이 Add 실패나 창을 뺄 때 버린다.
    //
    // 사용 예(에셋 편집기 창 — bar는 창과 같이 사는 메뉴 막대 소유자):
    //   auto added = windows.Add(Move(window), content, title,
    //                            UiWindowSet::MainMenuFactory::CreateLambda(
    //                                [&bar, menuName](Application& app, platform::Window&) noexcept
    //                                {
    //                                    return bar.Build(app, menuName);
    //                                }));
    //   if (!added) { /* bar를 버린다 */ }
    Result<UiWindow*> Add(UniquePtr<platform::Window> window, const SharedPtr<Element>& content,
                          const Text& title, MainMenuFactory&& makeMenu) noexcept;

    // 주 창이 아닌 window를 바로 뺀다(listener OnWindowRemoved 뒤 — 주 창이면 Error 로그만). 그
    // 창의 프레임이 제출 버퍼에 쌓인 동안(Step의 창 갱신과 제출 사이)에는 부르지 않는다 — 입력 콜백
    // 안에서 방금 더한 창을 되돌릴 때처럼 아직 그리지 않은 창에 쓴다. 그 창의 OS 파일 끌기 처리기
    // 안에서 부르면 다음 Step에서 뺀다(OS 콜백 도중 창을 부수지 않는다 — 33.13절).
    void Remove(UiWindow& window) noexcept;

    // 한 바퀴를 돈다(기다리지 않는다). 다시 그린 창이 있거나 listener가 창 닫기를 막았으면 참이다
    // (물음 창을 열었을 수 있어 Run이 바로 다시 돈다). 오류: 주 창이 없으면 NotReady, 창 갱신·제출
    // 오류는 그 오류(입력 라우팅 오류는 로그만 남긴다 — UI 버그를 찾게).
    Result<bool> Step() noexcept;

    // 주 창이 닫힐 때까지 Step을 돈다. 끝나면 남은 창마다 OnWindowClosing(창, false)을 부른다.
    Result<void> Run() noexcept;

    // window의 마지막 batch를 같은 크기 오프스크린 타깃에 창 바탕(테마 Background)과 함께 그려
    // RGBA(위에서 아래, 4 byte/픽셀)로 rgba에 읽고 크기를 width·height에 쓴다(self-test 픽셀 표본·
    // 스냅샷 — Docs/Design/RocksStrata 16.14절). 숨긴 창도 된다. Step 밖이나 멈춘 프레임
    // (HoldFrames — DrawHeldFrame이 그린 것)에서 부른다. 오류: 한 번도
    // 그리지 않은 창·크기 0, 마지막 batch가 지금 창 크기나 아이콘 atlas와 맞지 않음(크기 조절 반영
    // 전·atlas 비움 뒤 — Step을 한 번 더 돌고 다시 부른다) NotReady, 타깃 생성·그리기·읽기 오류는
    // 그 오류.
    //
    // 사용 예(self-test):
    //   Array<uint8> rgba(allocator);
    //   uint32 width = 0, height = 0;
    //   if (auto captured = windows.CaptureWindow(*primary, rgba, width, height); captured) { ... }
    Result<void> CaptureWindow(UiWindow& window, Array<uint8>& rgba, uint32& width,
                               uint32& height) noexcept;

    // 주 창이다(창이 없으면 nullptr).
    UiWindow* Primary() noexcept;

    // out을 비우고 집합의 창을 넣는다(Docs/Design/UiToolkit 33.18절, UE
    // FSlateApplication::GetTopLevelWindows): 주 창 먼저, 나머지는 집합 순서(떠 있는 독 창·모달
    // 창, 닫기를 기다리는 창도 빠지기 전까지 든다). 포인터는 다음 창 빼기(Step의 미룬 Remove·
    // Remove)까지만 유효하다 — 더 오래 쥐려면 다음에 다시 모은 목록과 주소로만 비교한다. 오류: 할당
    // 실패(out은 그때까지 넣은 창).
    //
    // 사용 예:
    //   Array<UiWindow*> list(allocator);
    //   if (windows.CollectWindows(list)) { for (UiWindow* window : list) { ... } }
    Result<void> CollectWindows(Array<UiWindow*>& out) noexcept;

    // 집합의 어느 창이든 메뉴(메뉴·콤보·하위 메뉴·오류 표지)가 열려 있는지다(UE
    // FSlateApplication::AnyMenusVisible — 앱 전역 MenuStack, Docs/Design/UiToolkit 44.6절). 창마다
    // Application::HasOpenPopups를 묻는다. 자동 저장을 미룰지 같은 판정 때 부른다.
    bool AnyMenusOpen() noexcept;

    // window가 쥔 제목을 title로 바꾼다(복제 — Docs/Design/UiToolkit 33.15절 1, UE
    // SWindow::SetTitle). 직접 그린 테두리면 제목 막대 레이블을 TitleFactory로 새로 만들어 넣고, OS
    // 제목은 다음 Step이 그 창의 언어로 풀어 넘긴다. 무효 Text면 막대 제목을 비우고 OS 제목은
    // 건드리지 않는다. 오류: 이 집합의 창이 아님 NotFound, 레이블 만들기 오류(제목은 바뀐 채 —
    // 막대만 옛 글자).
    //
    // 사용 예:
    //   (void)windows.SetTitle(*primary, Text::Format(TitleFormat, {{"Level", name}}));
    Result<void> SetTitle(UiWindow& window, const Text& title) noexcept;

    // 주 창 닫기 guard다(33.15절 2 — UE SWindow::SetRequestDestroyWindowOverride). Run이 주 창 닫기
    // 요청을 보면 부른다: 참이면 루프를 끝내고, 거짓이면 닫기 요청을 지우고 계속 돈다(guard가
    // 물음을 열고 답에 따라 RequestClose를 다시 부른다). 비우면 묻지 않는다. Step 밖에서 불리므로
    // guard 안에서 창을 더해도 된다. 잡은 대상은 집합보다 오래 산다(Run 뒤에는 부르지 않는다).
    //
    // 사용 예:
    //   windows.SetCloseGuard(Delegate<bool()>::CreateLambda(
    //       [&levels]() noexcept { return levels.RequestExit(); }));
    void SetCloseGuard(Delegate<bool()>&& guard) noexcept;

    // 사람 없는 실행(self-test·캡처)에서 창을 화면에 띄우지 않는다(33.23절). 켜면 모달 창을 숨긴 채
    // 만들고, 모달을 보이거나 owner를 앞으로 가져오는 일을 하지 않는다(숨긴 주 창이 모달을 닫을 때
    // 드러나지 않게). 답할 사람이 없는 시스템 모달(PostSystemModal)은 거절한다. 배치·그리기·캡처·
    // 입력 막기는 그대로다. 창을 직접 만드는 쪽도 숨긴 채 만든다(독 창은 AreWindowsHidden을 보고,
    // 셸 에셋 창·Projects 창은 같은 값을 인자로 받는다). 이미 보이는 창은 숨기지 않는다 — 창을
    // 더하기 전에 부른다.
    //
    // 사용 예:
    //   windows.SetWindowsHidden(args.selfTest || args.snapshot);
    void SetWindowsHidden(bool hidden) noexcept;
    bool AreWindowsHidden() const noexcept {
        return windowsHidden_;
    }

    // 모달 창 등이 쓰는 OS 창 공장이다(Docs/Design/UiToolkit 41.3절 — 비우면
    // platform::Window::Create, 시험은 가짜 창). 잡은 대상은 집합보다 오래 산다.
    using WindowFactory =
        Delegate<Result<UniquePtr<platform::Window>>(const platform::WindowDesc&)>;
    void SetWindowFactory(WindowFactory&& factory) noexcept;
    // owner 위에 모달 창을 연다(UE FSlateApplication::AddModalWindow — 41.3절). 창 공장으로 owner·
    // 가운데 놓기 창을 만들고 owner와 같은 테두리를 단다. 크기가 0이면 숨긴 채 만들어 첫 배치에서
    // 내용 원하는 크기(최소·최대로 자름)로 맞추고 owner 가운데로 옮긴 뒤 보인다. 열린 동안 맨 위
    // 모달만 입력을 받는다. content가 비었거나 이미 트리에 있으면(부모 있음·다른 창의 루트)
    // InvalidArgument, owner가 이 집합의 창이 아니면 NotFound, 창 공장·Add 오류는 그 오류다.
    //
    // 사용 예(보통은 창 요소의 OpenModalWindow — 서비스 경로):
    //   auto id = windows.AddModalWindow({.title = ConfirmTitle}, content, *primary);
    Result<ModalWindowId> AddModalWindow(ModalWindowRequest&& request,
                                         const SharedPtr<Element>& content,
                                         UiWindow& owner) noexcept;
    // 모달 창을 닫는다(바로 스택에서 빠져 입력이 풀리고, 창은 다음 Step에서 빠지며 아래 모달이나
    // owner가 앞으로 온다). 없거나 이미 닫는 중이면 NotFound다.
    Result<void> CloseModalWindow(ModalWindowId id) noexcept;
    // 맨 위 모달 창이다(없으면 nullptr — 닫는 중인 모달은 건너뛴다). 포인터는 그 창이 빠지기
    // 전(CloseModalWindow 뒤 다음 Step·Remove)까지 쓴다.
    UiWindow* ActiveModalWindow() noexcept;
    // id의 모달 창이다(없거나 이미 빠졌으면 nullptr — 수명은 ActiveModalWindow와 같다).
    UiWindow* FindModalWindow(ModalWindowId id) noexcept;
    // owner 위에 모달이 아닌 창을 연다(Docs/Design/UiToolkit 33.27절 — 규칙과 오류는
    // ChildWindowService). owner가 이 집합의 창이 아니면 NotFound다.
    //
    // 사용 예(보통은 요소의 ChildWindow — 서비스 경로):
    //   auto id = windows.AddChildWindow({.title = title, .size = {800, 500}}, content, *primary);
    Result<ChildWindowId> AddChildWindow(ChildWindowRequest&& request,
                                         const SharedPtr<Element>& content,
                                         UiWindow& owner) noexcept;
    // 자식 창을 닫는다(다음 Step 앞에서 빠지고 닫힘 알림은 부르지 않는다). 없거나 닫는 중이면
    // NotFound다.
    Result<void> CloseChildWindow(ChildWindowId id) noexcept;
    // 자식 창을 앞으로 가져온다. 모달이 막고 있으면 모달을 가져온다. 오류는 위와 같다.
    Result<void> RevealChildWindow(ChildWindowId id) noexcept;
    // id의 자식 창이다(없거나 닫는 중이면 nullptr). 그 창이 빠지기 전까지 쓴다.
    UiWindow* FindChildWindow(ChildWindowId id) noexcept;
    // 모달 창이 열려 있고 window가 맨 위 모달이 아니면 참이다(입력을 버린다 — UE
    // ShouldProcessUserInputMessages).
    bool IsInputBlocked(const UiWindow& window) const noexcept;

    // 막는 작업 중 모달 한 프레임을 돈다(Docs/Design/UiToolkit 33.17절 — UE 슬로 작업의
    // FSlateApplication::Tick). 모달 프레임 갱신 hook(SetModalFrameUpdate — 창 여닫기, 프레임 갱신
    // hook은 부르지 않는다) 뒤 맨 위 모달이 있으면 OS 메시지를
    // 처리하고 그 모달만 입력·배치·그리기를 한다. 막힌 창은 사용자 입력을 버리고(창 상태 이벤트는
    // 다음 Step으로 미룸) 그리지 않는다 — 그 창의 입력 처리 안에서 불릴 수 있다. 창 정리·닫기
    // guard·시스템 모달 task는 다음 Step이다. 맨 위 모달이 지금 갱신 중이면(그 창 입력 콜백 안)
    // 그 창은 이번에 갱신하지 않는다. 그린 창이 있으면 참이다. 주 창이 없거나, 모달 프레임·
    // 바로 그리기·시스템 모달 task 안이거나, 맨 위 모달이 없으면 아무 일도 없이 거짓이다. 오류: 큐
    // 할당·모달 창 갱신·제출 오류는 그 오류.
    //
    // 사용 예(진행 hub UI 펌프 — 막는 작업의 진행 보고가 UI 스레드에서 부른다):
    //   (void)progress.Pull();
    //   if (auto pumped = windows.PumpModalFrame(); !pumped) { /* Warning */ }
    Result<bool> PumpModalFrame() noexcept;

    // owner를 owner로 시스템 모달 task를 맡긴다(Docs/Design/RocksStrata 23장 STD59 — 보통은 요소가
    // UiHostServices의 SystemModalService로 부른다). task는 Step 끝(제출·닫힌 창 정리 뒤)에 맡긴
    // 차례로 돈다: 모든 창의 팝업을 닫고 바로 그린 뒤, owner 밖 창의 OS 입력을 끄고(owner는 OS 모달
    // 대화상자가 스스로 끈다), task를 부르고, 끈 창 중 남은 창을 켜 범위를 닫은 뒤 then을 부른다
    // (비었으면 건너뛴다 — 범위 안에서는 PumpModalFrame이 돌지 않으므로 진행 창을 여는 일은
    // then에서 한다). 그동안 live resize 바로 그리기와 OS 파일 끌기는 무시·거부한다. task·then
    // 안에서 맡긴 task는 다음 Step에 돈다. owner가 그 사이 빠지면 주 창을 owner로 쓴다(Info). 주
    // 창이 닫혔거나 닫기 요청을 받은 Step이면 남은 task와 then을 버린다(Info). task·then 안에서
    // Step·Run을 부르지 않는다. 오류: 빈 task InvalidArgument, owner가 이 집합의 창이 아님
    // NotFound, 창을 숨기는 집합(SetWindowsHidden) Unsupported, 할당 실패 OutOfMemory.
    //
    // 사용 예:
    //   (void)windows.PostSystemModal(*primary, SystemModalTask::CreateLambda(
    //       [](const SystemModalOwner& owner) noexcept { /* ShowOpenFileDialog */ }));
    Result<void> PostSystemModal(UiWindow& owner, SystemModalTask&& task) noexcept {
        return PostSystemModal(owner, Move(task), SystemModalDone());
    }

    Result<void> PostSystemModal(UiWindow& owner, SystemModalTask&& task,
                                 SystemModalDone&& then) noexcept;
    // 시스템 모달 task가 도는 중인지다.
    bool IsSystemModal() const noexcept {
        return systemModal_;
    }

    // 게임 스레드가 프레임 가운데에서 멈춰 있는 동안 누를 수 있는 것이다(HoldFrames).
    struct HeldFrameActions {
        // 누른 자리의 가장 위 요소가 어느 동작의 것인지다. 0이면 누를 수 없는 요소다.
        Delegate<uint32(UiWindow& window, const Element& element)> find;
        // 같은 동작 위에서 왼쪽 버튼이나 손가락을 누르고 뗐다.
        Delegate<void(uint32 action)> run;
    };

    // 게임 스레드가 프레임 가운데에서 멈춰 있는 동안(스크립트 디버거의 정지) 창을 살려 둔다(Docs/
    // Design/SparksDebugger 7절 DB-D18). ReleaseFrames까지 UI는 hover만 받는다: 누름, 키, 글자,
    // 휠을 넘기지 않고, 초점·팝업·끌기는 그대로 두며, 그 상태를 끝내는 이벤트(정지 앞에 누른 것의
    // 뗌, 창의 초점 잃음)는 정지 뒤로 미룬다. 그래서 정지 중에 편집이 확정되거나 명령이 실행되지
    // 않는다. 누를 수 있는 것은 actions뿐이고 요소를 거치지 않고 바로 부른다. OS 파일 끌기는 받지
    // 않고, 창 테두리를 끄는 동안의 바로 그리기도 하지 않는다(그 길은 World 갱신까지 부른다).
    //
    // 프레임 갱신 hook(SetFrameUpdate) 안에서 멈췄을 때만 그릴 수 있다. 다른 자리(Step 밖, 창
    // 갱신·모달 프레임·바로 그리기·시스템 모달 안)에서 멈추면 DrawHeldFrame은 아무것도 하지 않고
    // 입력은 큐에 남는다. 모달이 막은 창에서도 actions는 눌린다. 겹쳐 부르지 않는다.
    //
    // 사용 예(프레임 갱신 안에서 부른 게임이 멈춘 자리):
    //   windows.HoldFrames({.find = ..., .run = ...}); // find는 Resume 단추 위에서 1을 돌려준다
    //   while (stopped) {
    //       platform::PumpMessages();
    //       (void)windows.DrawHeldFrame();
    //   }
    //   windows.ReleaseFrames();
    void HoldFrames(HeldFrameActions&& actions) noexcept;
    // 멈춘 프레임 하나를 그린다: 창마다 hover와 actions·배치·그리기만 하고 한 번 제출한다. 어떤
    // 갱신 hook도 부르지 않고, 창을 여닫지 않으며, 닫기 요청은 남겨 둔다. OS 메시지는 부르는 쪽이
    // 먼저 처리한다(platform::PumpMessages). 그린 창이 있으면 참이다. 멈춰 있지 않거나 그릴 수 없는
    // 자리면 거짓이다. 오류(창 갱신·제출)가 나면 그 정지 동안은 더 그리지 않는다.
    Result<bool> DrawHeldFrame() noexcept;
    // 정지를 끝낸다. 미룬 이벤트는 다음 창 갱신이 먼저 받는다. 멈춰 있지 않으면 아무 일도 하지
    // 않는다.
    void ReleaseFrames() noexcept;
    // DrawHeldFrame이 그릴 수 있는 자리에서 멈춰 있는지다.
    bool CanDrawHeldFrame() const noexcept {
        return heldDrawing_;
    }

    // HoldFrames와 ReleaseFrames 사이인지다.
    bool IsHoldingFrames() const noexcept {
        return holding_;
    }

    // Run이 다음 Step 전에 기다릴 시간(ms)이다: 모든 창의 다음 타이머 마감까지(상한 있음), 남은
    // 시스템 모달 task가 있거나 반영한 거리장 글리프를 아직 그리지 않은 창이 있으면
    // 0이다(시험·진단).
    uint32 IdleWaitMilliseconds() const noexcept;

    // 창 제목 글자 레이블을 만든다(TitleFactory — 없으면 빈 레이블 없이 nullptr 성공).
    Result<SharedPtr<TextLabel>> MakeTitle(const Text& text, const FontStyle& font) noexcept;

    Span<const platform::WindowIconImage> WindowIcons() const noexcept {
        return windowIcons_;
    }

    Allocator& GetAllocator() noexcept {
        return allocator_;
    }

    UiRenderer& Renderer() noexcept {
        return renderer_;
    }

    VectorImageAtlas& Icons() noexcept {
        return icons_;
    }

    // 레이블 글리프를 래스터하는 글꼴이다(nullptr이면 없음). 창 배율로 다시 래스터한 글리프를
    // 그리기 전에 올린다(FontText::Upload — 19.2절 DPI). font는 이 객체보다 오래 살아야 한다.
    // 글꼴 언어는 이 묶음의 공급자(없으면 기본 공급자) 문맥 언어를 따른다(Docs/Design/Localization
    // 9.3절 LZ3f1 — 걸 때와 창마다 그리기 앞에서 FontText::SetCulture). 거리장 글리프 생성은
    // Step 맨 앞에서 FontText::PumpDistanceFields로 진행하고, 반영한 글리프가 있으면 그 Step에서
    // 모든 창을 다시 그린다(Docs/Design/UiToolkit 49.2절 UO1b4). 글리프가 atlas를 넘쳐 요청된
    // 비움도 Step이 창을 배치하기 전에 한다(FontText::BeginFrame — Docs/Design/Font 13.3절). 모달
    // 루프와 크기 조절 루프 안의 그리기는 비우지 않는다(바깥 Step이 쌓은 그리기 목록이 남아 있다).
    void SetFontText(FontText* font) noexcept;
    // 거리장으로 바뀐 글리프를 반영할 때마다 는다. 같은 글꼴로 다른 화면을 텍스처에 그리는 호스트가
    // 이 값이 달라지면 그 화면의 보관 표면을 다시 그린다(GameViewportUi::InvalidateSurfaces).
    uint64 FontContentRevision() const noexcept {
        return fontCommitSerial_;
    }

    // 글꼴 래스터 정책(거리장 켜기·모드·해상도 — 49.2절 UO1b1)을 읽는 공급자다. 창마다 그리기
    // 앞에서 불러 FontText::SetRasterPolicy에 넘기고, 값이 바뀌었으면 모든 창의 셰이핑을 무효로 해
    // 다음 배치가 새 방식의 글리프를 쓰게 한다(UE는 PostLoad·PostEditChange 때만 반영한다
    // — 20.12절). 비면(기본) 정책을 바꾸지 않는다(FontText 기본 정책 — 모두 비트맵). 공급자는
    // 그리기 스레드에서 불리므로 설정 문맥이 묶인 게임 스레드 호스트는 ReadUiFontRasterPolicy를
    // 건다. 잡은 대상은 집합보다 오래 살아야 한다.
    //
    // 사용 예:
    //   windows.SetFontRasterPolicySource(
    //       Delegate<text::FontRasterPolicy()>::CreateStatic(&ReadUiFontRasterPolicy));
    void SetFontRasterPolicySource(Delegate<text::FontRasterPolicy()>&& source) noexcept;

    // 글리프 cache를 비울 때 쓰지 않는 face를 닫을지(ui.font.unload_face_data_on_flush)를 읽는
    // 공급자다. 비우기 앞에서 부른다. 비면(기본) FontText 값을 바꾸지 않는다. 부르는 스레드·수명
    // 조건은 위와 같다.
    //
    // 사용 예:
    //   windows.SetFontUnloadFacesSource(
    //       Delegate<bool()>::CreateStatic(&ReadUiFontUnloadFacesOnFlush));
    void SetFontUnloadFacesSource(Delegate<bool()>&& source) noexcept;

    // 한글 줄바꿈 방식(ui.text.hangul_wrapping — 20장)을 읽는 공급자다. 창마다 그리기 앞에서 불러
    // FontText::SetHangulWrapping에 넘기고, 바뀌었으면 모든 창의 글자가 다시 줄을 나눈다. 비면
    // (기본) 방식을 바꾸지 않는다(FontText 기본 — 단어 단위). 부르는 스레드·수명 조건은
    // SetFontRasterPolicySource와 같다.
    //
    // 사용 예:
    //   windows.SetHangulWrappingSource(
    //       Delegate<text::HangulWrapping()>::CreateStatic(&ReadUiHangulWrapping));
    void SetHangulWrappingSource(Delegate<text::HangulWrapping()>&& source) noexcept;

    // 화면 판독기와 UI 자동화 도구에 답할지(ui.accessibility.enabled — 53.14.5절)를 읽는 공급자다.
    // 창마다 프레임 시작에 부른다. 비면(기본) 늘 답한다. 부르는 스레드·수명 조건은
    // SetFontRasterPolicySource와 같다.
    //
    // 사용 예:
    //   windows.SetAccessibilityEnabledSource(
    //       Delegate<bool()>::CreateStatic(&ReadUiAccessibilityEnabled));
    void SetAccessibilityEnabledSource(Delegate<bool()>&& source) noexcept;

    // 그리기 목록 기록이 넣은 SVG 자리와 글리프를 GPU에 올린다(DrawWindows 전 — 17.2절). 창 밖에서
    // 따로 그리는 쪽(떠 있는 탭 미리보기)도 부른다.
    Result<void> UploadPaintResources() noexcept;

private:
    // 창·제출 FrameStats의 켜짐·로그를 --frame-stats와 표본 연결에 맞춘다.
    void ApplyFrameStats() noexcept;
    // Custom 창이면 제목 막대와 테두리를 만들어 루트로 둔다(창 버튼은 그 창의 동작에 건다). 메뉴가
    // 있는 OS 테두리 창은 내용 위 줄에 주 메뉴를 둔다. makeMenu는 그 창의 메뉴 공장이다(비었고 주
    // 창이면 SetMainMenu의 공장 — 33.21절 1).
    // modal이면 제목 막대의 최소화·최대화 단추를 끈다(41.3절 — UE SWindowTitleBar IsEnabled).
    Result<void> AttachChrome(UiWindow& window, bool modal,
                              const MainMenuFactory& makeMenu) noexcept;
    Result<UiWindow*> AddWindow(UniquePtr<platform::Window> window,
                                const SharedPtr<Element>& content, const Text& title, bool modal,
                                const MainMenuFactory& makeMenu) noexcept;
    // 호스트 revision이 마지막으로 제목을 푼 때와 다르면 제목을 풀어, 마지막으로 넘긴 글자와 다를
    // 때만 OS 창에 넘긴다(호스트 문맥은 부르는 쪽이 맞춘다). 해석 실패는 ResolveDisplayText가
    // 로그를 남기고 원문 패턴으로, SetTitle 실패는 Error 로그(Unsupported는 Info 한 번 뒤 다시
    // 넘기지 않음) — 메모리 부족만 오류다.
    Result<void> SyncTitle(UiWindow& window) noexcept;
    // OS 테두리 창의 루트(팝업 호스트)를 만들어 내용을 넣는다. makeMenu가 있으면 메뉴 줄이 내용
    // 위에 온다.
    Result<void> AttachPlainRoot(UiWindow& window, const MainMenuFactory* makeMenu) noexcept;
    Result<bool> Update(UiWindow& window, UiDrawBuffer& buffer) noexcept;
    // 펌프 없이 크기 반영·배치·표면 기록을 하고, 다시 그려야 하면 창 대상을 buffer에 쌓는다(true).
    // 크기 조절 콜백(UiToolkit 9.1절 UW7a)도 쓴다.
    Result<bool> Render(UiWindow& window, bool refreshCursor, UiDrawBuffer& buffer) noexcept;
    // DrawFrame이 그리기 자원(글리프·SVG atlas)을 올리기 전 전체 내용 revision이 beforeUpload였다.
    // 그 값 이상을 본 창의 본 값을 올린 뒤 값으로 넘긴다(41.18절 2 개정 36 — UI 안 올리기는 UI 밖
    // 변경이 아니다).
    void AdvanceTextureContentSeen(uint64 beforeUpload) noexcept;
    // 창이 본 뒤 UI 밖에서 내용이 바뀐 텍스처를 이 창의 그리기 묶음이 그리는지다(Docs/Design/
    // UiToolkit 41.18절). 그리지 않으면 본 값을 지금 값으로 올린다(그리면 제출 뒤 Render가 올린다).
    bool DrawsChangedTexture(UiWindow& window) noexcept;
    // 글꼴 언어를 공급자 문맥 언어로 맞춘다(Docs/Design/Localization 9.3절 LZ3f1). 글꼴이나
    // 공급자가 없으면 아무것도 하지 않는다. 실패는 Error 로그(문맥 revision마다 한 번)이고 이전
    // 언어를 쓴다.
    void SyncFontCulture() noexcept;
    // 글꼴 래스터 정책을 정책 공급자 값으로 맞추고, 바뀌었으면 모든 창의 셰이핑을 무효로 한다
    // (49.2절 UO1b1). 글꼴이나 공급자가 없으면 아무것도 하지 않는다.
    void SyncFontRasterPolicy() noexcept;
    // 한글 줄바꿈 방식을 공급자 값으로 맞추고, 바뀌었으면 모든 창의 셰이핑을 무효로 한다. 글꼴이나
    // 공급자가 없으면 아무것도 하지 않는다.
    void SyncHangulWrapping() noexcept;
    // 거리장 글리프 생성을 진행하고 반영한 글리프가 있으면 이번 Step의 모든 창을 다시 그리게 한다
    // (49.2절 UO1b4). 실패는 오류 종류가 바뀔 때 Error로 남긴다(글리프는 자리표시로 남는다).
    void PumpFontDistanceFields() noexcept;
    // 요청된 글리프 cache 비움을 하고, 비웠으면 모든 창이 다시 셰이핑하고 그리게 한다. 쌓은 그리기
    // 목록이 없는 자리(Step의 창 배치 전)에서만 부른다.
    void BeginFontFrame() noexcept;
    // 모든 창의 텍스트 셰이핑을 무효로 한다(다음 측정에서 다시 셰이핑 — UE InvalidateAllWidgets).
    void InvalidateAllTextShaping() noexcept;
    // buffer에 쌓인 대상을 한 번에 제출하고 비운다(atlas 업로드는 그 앞, 프레임 진행은 그 뒤).
    Result<void> DrawFrame(UiDrawBuffer& buffer) noexcept;
    // 머티리얼 시계의 지금 값(초)이다.
    double ReadMaterialClock() const noexcept;
    // Step 밖에서 그 창만 바로 그린다(크기 조절 modal 루프·OS 파일 드래그 — 지역 버퍼, present까지
    // 기다림). 실패는 창의 liveResizeError_에 두고 다음 Step이 돌려준다.
    void RenderNow(UiWindow& window) noexcept;
    // 창에 OS 파일 drop·drag 처리기를 건다(처리기가 있을 때만). 지원하지 않는 플랫폼은 그대로 둔다.
    Result<void> AttachOsFileDrag(UiWindow& window) noexcept;
    bool HandleOsFileDrag(UiWindow& window, platform::OsFileDragPhase phase, IntVec2 position,
                          Span<const String> paths) noexcept;
    void RemoveAt(SlotHandle slot) noexcept;

    struct ModalEntry {
        ModalWindowId id = 0;
        SlotHandle window{};
        SlotHandle owner{};
        Delegate<void()> onCloseRequested{};
        // CloseModal 없이 빠지면 부른다(ModalWindowRequest::onRemoved).
        Delegate<void()> onRemoved{};
        Vec2 minSize{};
        Vec2 maxSize{};
        bool autoSize = false;
        // 크기를 맞췄다(크기를 준 모달은 처음부터).
        bool sized = false;
        // 크기를 맞춘 뒤 새 크기로 한 번 그리고 보인다(늘어난 첫 프레임을 보이지 않는다).
        bool showPending = false;
        // 닫는 중이다(창은 다음 Step에서 빠진다 — 스택에서는 이미 없는 것으로 본다).
        bool closing = false;
    };

    struct ChildEntry {
        ChildWindowId id = 0;
        // 창을 부수는 중이면 비어 있다. 닫힘 알림을 부르기 직전에 항목을 뺀다.
        SlotHandle window{};
        // 연 창과 함께 빠지는 중이면 비어 있다.
        SlotHandle owner{};
        Delegate<void()> onClosed{};
        // CloseChildWindow로 닫았다. 창은 다음 Step에서 빠진다.
        bool closing = false;
    };

    // 모달과 자식 창의 내용이 될 수 있는지다(어느 트리에도 없고 다른 창의 루트도 아니다).
    static bool IsFreeContent(const SharedPtr<Element>& content) noexcept;
    // owner 창의 언어로 푼 제목이다. 오류는 메모리 부족뿐이다.
    Result<void> ResolveOwnedTitle(UiWindow& owner, const Text& title, String& out) noexcept;
    // 창 공장이나 플랫폼으로 owner가 있는 OS 창을 만든다. 플랫폼 실패는 Error 로그를 남긴다.
    Result<UniquePtr<platform::Window>> MakeOwnedWindow(const platform::WindowDesc& desc) noexcept;
    // 창에 자식 창 서비스를 단다(Add).
    Result<void> AttachChildService(UiWindow& window) noexcept;
    // owner 좌표 beside의 옆에 논리 크기 size를 둘 바탕화면 자리다. 플랫폼이 모르면 비어 있다.
    Optional<IntVec2> ChildPosition(const UiWindow& owner, Vec2 beside, Vec2 size) const noexcept;
    // 닫는 중이 아닌 항목이다(없으면 nullptr).
    ChildEntry* FindOpenChild(ChildWindowId id) noexcept;
    // owner의 자식 창을 먼저 뺀다(OS가 owner와 함께 부수기 전에).
    void RemoveOwnedChildren(SlotHandle owner) noexcept;
    bool IsChildWindow(SlotHandle slot) const noexcept;
    // slot이 자식 창이면 열린 팝업과 치던 값의 편집을 확정한다. 그 위의 자식 창이 먼저다.
    void ConfirmChildEdits(SlotHandle slot) noexcept;
    // 사용자가 slot을 닫으려 한다. 편집을 확정한다. 닫지 않을 창이면 요청을 지우고 거짓이다.
    bool PrepareChildClose(SlotHandle slot) noexcept;
    // slot이 자식 창이면 창을 부수기 전에 항목에서 떼고 연 창과 번호를 준다. 아니면 0이다. 창을
    // 부순 뒤 FinishChildRemoval이 항목을 빼고 닫힘 알림을 준다.
    ChildWindowId StartChildRemoval(SlotHandle slot, SlotHandle& owner) noexcept;
    Delegate<void()> FinishChildRemoval(ChildWindowId id) noexcept;

    // 창에 모달 서비스를 단다(Add).
    Result<void> AttachModalService(UiWindow& window) noexcept;
    usize FindModalIndex(SlotHandle window) const noexcept;
    // 막힌 창의 입력을 거른다(사용자 입력은 버리고, 누름이면 맨 위 모달을 앞으로 가져와 반짝인다).
    Span<const input::InputEvent> FilterBlockedInput(Span<const input::InputEvent> events) noexcept;
    void BringModalToFront() noexcept;
    // 창을 보이고 앞으로 가져온다. 창을 숨기는 집합(SetWindowsHidden)이면 아무것도 하지 않는다.
    void RevealWindow(UiWindow& window) noexcept;
    // 맨 위의 닫히지 않는 모달 항목이다(없으면 nullptr).
    const ModalEntry* TopModal() const noexcept;
    // 모달 동안 막히는 창의 입력을 정리하고(capture·키보드 초점·팝업 — 초점은 기억한다), 풀린 창의
    // 초점을 되돌린다(UE AddModalWindow ReleaseAllPointerCapture).
    void UpdateBlockedWindows() noexcept;
    // owner인 모달을 맨 위부터 먼저 뺀다(owner를 부수기 전에 — Windows는 owned 창을 함께 부순다).
    void RemoveOwnedModals(SlotHandle owner) noexcept;
    // 내용에 맞춘 모달 창의 크기·자리를 정하고 보인다(첫 배치 뒤).
    void FitModal(ModalEntry& entry, UiWindow& window) noexcept;
    // 모달 창의 한 프레임 뒤 일이다: 첫 배치 뒤 크기 맞춤, 그다음 보이기, 닫기 요청(Step과 모달
    // 프레임이 같이 쓴다). 닫는 중이면 아무 일도 하지 않는다.
    void SettleModal(usize index, UiWindow& window) noexcept;
    // 모달 프레임 동안 막힌 창의 대기 입력을 비운다(33.17절 — 사용자 입력은 버리고 창 상태 이벤트는
    // 그 창에 쥐어 둔다).
    void HoldBlockedEvents(UiWindow& window) noexcept;
    // 정지 동안(HoldFrames) 창의 입력이다: hover만 넘기고, 누름은 동작을 부르거나 버리며, 상태를
    // 끝내는 이벤트는 held_에 미룬다.
    void RouteHeldInput(UiWindow& window) noexcept;
    Span<const input::InputEvent> FilterHeldInput(UiWindow& window,
                                                  Span<const input::InputEvent> events) noexcept;
    void TakeHeldPress(UiWindow& window, const input::InputEvent& event) noexcept;
    uint32 HeldActionAt(UiWindow& window, const input::InputEvent& event) const noexcept;
    void DeferHeldInput(UiWindow& window, const input::InputEvent& event) noexcept;
    // 정지 중에 버린 누름의 뗌을 정지 뒤에도 버린다.
    Span<const input::InputEvent> FilterHeldReleases(UiWindow& window,
                                                     Span<const input::InputEvent> events) noexcept;
    // 모달 창의 닫기 요청(X·Alt+F4)을 요청 콜백이나 닫기로 바꾼다.
    void HandleModalCloseRequest(usize index) noexcept;
    // 빠진 창이 모달이면 스택에서 빼고 다음 창을 앞으로 가져온다.
    void OnWindowRemovedForModal(SlotHandle slot) noexcept;
    void NotifyFrame(UiWindow& window, bool visible) noexcept;
    void NotifyArranged(UiWindow& window, UiDrawBuffer& buffer) noexcept;

    struct SystemModalEntry {
        SlotHandle owner{};
        SystemModalTask task{};
        SystemModalDone then{};
    };

    // 창에 시스템 모달 서비스를 단다(Add).
    Result<void> AttachSystemModalService(UiWindow& window) noexcept;
    // 쌓인 시스템 모달 task를 돈다(Step 끝).
    void RunSystemModalTasks() noexcept;
    void EnterSystemModal(SlotHandle owner) noexcept;
    void LeaveSystemModal() noexcept;
    // 고른 문구를 다음 Step까지 보관하는 것이다.
    struct PendingTextPick {
        Text text;
        TextContextSnapshot context;
        // 문구가 있던 창이다. 그사이 닫혔을 수 있으므로 windows_에서 찾은 뒤에만 쓴다.
        const UiWindow* window = nullptr;
        Box2<float> area{};
    };
    // window의 키 보기가 고른 문구를 pendingTextPick_에 두게 한다.
    void ConnectTextPicker(UiWindow& window, TextKeyViewer& viewer) noexcept;
    // 보관한 문구를 onTextPicked_에 넘긴다.
    void DeliverTextPick() noexcept;

    Allocator& allocator_;
    UiRenderer& renderer_;
    SharedPtr<CommandList> commands_;
    VectorImageAtlas& icons_;
    FontText* font_ = nullptr;
    // 창마다 거는 키 보기의 shaper다(SetTextKeyViewer — null이면 걸지 않는다).
    SharedPtr<TextShaper> textKeyShaper_;
    // 키 보기에서 고른 문구를 받을 쪽이다(SetOnTextPicked).
    TextPickHandler onTextPicked_;
    Optional<PendingTextPick> pendingTextPick_;
    // 글꼴 언어 맞추기가 마지막으로 실패한 문맥 revision이다(같은 문맥의 실패를 한 번만 남긴다).
    uint64 fontCultureFailedRevision_ = 0;
    TitleFactory makeTitle_;
    MainMenuFactory makeMenu_;
    bool largeAppIcon_ = false;
    Delegate<bool()> backgroundUpdate_;
    // 글꼴 래스터 정책 공급자다(SetFontRasterPolicySource — 비면 FontText 정책을 바꾸지 않는다).
    Delegate<text::FontRasterPolicy()> fontRasterPolicy_;
    // 한글 줄바꿈 방식 공급자다(SetHangulWrappingSource — 비면 FontText 값을 바꾸지 않는다).
    Delegate<text::HangulWrapping()> hangulWrapping_;
    // 비울 때 쓰지 않는 face를 닫을지의 공급자다(SetFontUnloadFacesSource).
    Delegate<bool()> fontUnloadFaces_;
    // 접근성을 켤지의 공급자다(SetAccessibilityEnabledSource — 비면 늘 켠다).
    Delegate<bool()> accessibilityEnabled_;
    // Step 맨 앞 프레임 갱신이다(SetFrameUpdate — 바로 그리기에서는 부르지 않는다).
    Delegate<void()> frameUpdate_;
    // 제출 바로 앞 갱신이다(SetPreDrawUpdate — 모달 프레임·창 캡처에서는 부르지 않는다).
    Delegate<void()> preDrawUpdate_;
    // 모달 프레임 맨 앞 창 여닫기다(SetModalFrameUpdate).
    Delegate<void()> modalFrameUpdate_;
    // 주 창 닫기 guard다(SetCloseGuard — 비면 묻지 않는다).
    Delegate<bool()> closeGuard_;
    // 창을 화면에 띄우지 않는다(SetWindowsHidden).
    bool windowsHidden_ = false;
    bool osFileDragEnabled_ = false;
    // 앞 Step의 백그라운드 갱신에 남은 작업이 있었다(Run의 대기 상한).
    bool backgroundPending_ = false;
    // 거리장 글리프를 칸에 반영한 횟수다(PumpFontDistanceFields). 창마다 마지막으로 그린 값과
    // 다르면 그 창을 다시 그린다(모달 프레임이 맨 위 창만 그려도 나머지 창이 다음 Step에 그린다).
    uint64 fontCommitSerial_ = 0;
    // 마지막 거리장 생성 진행 오류다(같은 오류를 Step마다 남기지 않는다).
    ErrorCode fontPumpError_ = ErrorCode::None;
    StringView appStyle_ = EditorStyleName;
    SlotArray<UniquePtr<UiWindow>> windows_;
    Array<UiWindowSetListener*> listeners_;
    // 루프 한 번에 다시 그릴 창을 모두 담아 한 번 제출하는 버퍼와 이번 차례에 닫을 창이다.
    UiDrawBuffer frame_;
    // 머티리얼 시간 시계·원점·앞 프레임 값이다(앞 프레임이 없으면 음수).
    ClockFunction materialClock_;
    double materialOrigin_ = 0;
    double lastMaterialTime_ = -1;
    Array<SlotHandle> closed_;
    bool frameStats_ = false;
    // 예산 측정 표본과 이번 Step에 모으는 행이다(50.2절).
    FrameSamples* frameSamples_ = nullptr;
    FrameSampleRow pendingSample_;
    Span<const platform::WindowIconImage> windowIcons_{};
    Span<const platform::WindowIconImage> eyeDropperCursor_{};
    Vec2 eyeDropperHotspot_{};
    // 모달 스택이다(맨 끝이 맨 위 — 41.3절).
    Array<ModalEntry> modals_;
    ModalWindowId nextModalId_ = 1;
    Array<ChildEntry> children_;
    ChildWindowId nextChildId_ = 1;
    WindowFactory windowFactory_;
    // 시스템 모달 task 줄, 도는 동안 끈 창, 도는 중인지, Unsupported Info를 남겼는지다(STD59).
    Array<SystemModalEntry> systemModalTasks_;
    Array<SlotHandle> systemModalDisabled_;
    bool systemModal_ = false;
    bool systemModalUnsupportedLogged_ = false;
    // 모달 프레임 안(재진입 막음)·바로 그리기 안(RenderNow — 모달 프레임을 돌지 않는다)이다.
    bool modalFramePumping_ = false;
    bool immediateRendering_ = false;
    // 프레임 갱신 hook 안이다(이 안에서 시작한 정지만 창을 그린다).
    bool frameUpdating_ = false;
    // 정지 중이다(HoldFrames). heldDrawing_이면 그릴 수 있는 자리다.
    bool holding_ = false;
    bool heldDrawing_ = false;
    HeldFrameActions heldActions_;
    // 정지 중에 누르고 있는 것이다(pointer는 마우스가 0, 손가락은 1 + touchIndex).
    struct HeldPress {
        SlotHandle window{};
        uint32 pointer = 0;
        uint32 action = 0;
    };
    HeldPress heldPress_;
    // 모달 프레임이 막힌 창의 대기 입력을 받는 큐다(처음 쓸 때 초기화).
    input::InputQueue pumpQueue_;
    bool pumpQueueReady_ = false;
    // 막힌 창의 걸러 낸 입력이다(Update마다 다시 쓴다).
    Array<input::InputEvent> filtered_;
    FrameStats submitStats_;
    // 다음 창의 frame-stats 번호다.
    uint32 nextStatsIndex_ = 0;
    // 모든 창이 함께 쓰는 스타일 등록부다(첫 창을 만들 때).
    SharedPtr<StyleRegistry> styles_;
    TextContextProvider* textProvider_ = nullptr;
    // 모든 창이 함께 쓰는 UI 에셋 해석기다(소유하지 않는다).
    UiAssetResolver* assetResolver_ = nullptr;
    SlotHandle primary_{};
};

} // namespace rocks::ui
