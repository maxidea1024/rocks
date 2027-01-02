#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/HashMap.h>
#include <Input/WindowRegionMap.h>

#include <UiCore/CacheRoot.h>
#include <UiCore/CursorService.h>
#include <UiCore/DragEvent.h>
#include <UiCore/HitGrid.h>
#include <UiCore/AnnouncementService.h>
#include <UiCore/LinkService.h>
#include <UiCore/ChildWindowService.h>
#include <UiCore/ModalWindowService.h>
#include <UiCore/SystemModalService.h>
#include <UiCore/ScreenColorService.h>
#include <UiCore/WindowAttentionService.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Application/AccessibleNode.h>
#include <UiFramework/Application/ApplicationAttachment.h>
#include <UiFramework/Application/InputPreprocessorKey.h>
#include <UiFramework/Application/InputPreview.h>
#include <UiCore/FlowDirection.h>
#include <UiCore/FocusCause.h>
#include <UiCore/NavigationConfig.h>
#include <UiCore/StyleRegistry.h>
#include <UiFramework/Application/UiTimer.h>

namespace rocks::ui {

// 외부(OS) 끌기의 포인터 번호다(Docs/Design/UiToolkit 36.10절 — 실제 포인터 번호와 겹치지 않게
// uint32 최댓값 바로 아래).
inline constexpr uint32 ExternalDragPointerId = NumericLimits<uint32>::Max() - 1;

class NotificationList;
class UiAssetResolver;

// BuildWindowRegionMap의 작업량이다(Docs/Design/UiToolkit 19.5절 — 선형 상한 시험·진단용).
struct WindowRegionMapStats {
    // 본 hit 후보 수와 사각형 겹침 비교 수다.
    usize candidates = 0;
    usize comparisons = 0;
};

// 포인터 이벤트를 전달한다. 콜백 전에 경로의 참조를 보관하므로 처리 중 Element를 제거해도
// 현재 이벤트의 전달 대상이 소멸하지 않는다.
class ROCKS_UIFRAMEWORK_API Application {
public:
    explicit Application(Allocator& allocator) noexcept;

    ~Application() noexcept;

    // 화면 트리에 붙은 동안 interval초마다 프레임 시작에서 실행한다. 반환된 타이머의 마지막
    // 참조를 놓으면 예약이 취소된다. 지연된 프레임에서 밀린 콜백을 연속 실행하지 않는다. owner가
    // 다른 창으로 옮겨 가면 그 창의 Application이 이어서 돌린다(UiTimer 설명).
    Result<SharedPtr<UiTimer>> StartTimer(const SharedPtr<Element>& owner, double interval,
                                          Delegate<void()>&& callback) noexcept;

    // 반복 타이머의 다음 실행을 지금 프레임 시각 + interval초로 옮기고 그 뒤 주기도 interval로
    // 바꾼다(콜백 안에서 불러도 된다 — 편집기 caret 깜박임 경계처럼 마감이 바뀌는 예약, 22.5절).
    // 이 Application이 돌리는 간격 타이머가 아니거나(프레임 타이머 포함) interval이 양의 유한수가
    // 아니면 InvalidArgument다.
    Result<void> RescheduleTimer(UiTimer& timer, double interval) noexcept;

    // 화면 트리에 붙은 요소에만 프레임 간 경과 시간을 전달한다. 토큰을 놓으면 예약이 끝난다.
    Result<SharedPtr<UiTimer>> StartFrameTimer(const SharedPtr<Element>& owner,
                                               Delegate<void(double)>&& frame) noexcept;
    // 창이 먼저 소멸할 수 있는 나중 작업은 이 토큰을 잠근 뒤 Application을 사용한다.
    Result<WeakPtr<Application*>> WeakContext() noexcept;
    // element가 붙은 트리의 Application이다(Docs/Design/UiToolkit 22.7a절·16.5절 — UE
    // FSlateApplication::Get 대응, 전역 없이 루트의 호스트 묶음으로 찾는다). 트리에 붙지 않았거나
    // Application이 없으면 nullptr이다. 돌려준 포인터는 그 Application이 사는 동안만 쓴다(나중
    // 작업은 WeakContext).
    //
    // 사용 예(Element 안에서 메뉴를 열 때):
    //   if (Application* app = Application::Find(*this)) { app->SetFocus(0, *this); }
    static Application* Find(const Element& element) noexcept;
    // 창 클라이언트 점에서 입력을 받는 가장 위 요소다(마지막 그리기(paint)의 hit grid — 그리기
    // 전이면 배치 Geometry, 비활성 요소는 그 위 조상, 없으면 null). 반환값은 UI 트리가 바뀔
    // 때까지만 유효하다(소유하지 않는다). OS 파일 끌기처럼 라우팅 밖에서 대상을 고를 때 쓴다(일반
    // 경로는 DT3 — 36.9절).
    //
    // 사용 예:
    //   if (Element* hit = app.HitTest(point)) { target = FindDropTarget(*hit); }
    Element* HitTest(Vec2 position) const noexcept;
    void SetRoot(const SharedPtr<Element>& root) noexcept;
    // 지금 루트다(툴팁 임시 호스트로 감쌌으면 그 호스트). 없으면 빈 포인터다.
    const SharedPtr<Element>& GetRoot() const noexcept;
    // SetRoot로 준 내용 루트다(툴팁·끌기 장식 때문에 임시 호스트로 감쌌어도 감싸기 전 루트 — 팝업
    // 층은 들어 있지 않다). 루트가 없으면 nullptr이다. 반환값은 루트가 바뀔 때까지만 유효하다
    // (소유하지 않는다). 창 내용만 걸어야 하는 도구(키 보기 — Docs/Design/Localization 7.8절)가
    // "빈 자리" 판정과 레이블 찾기의 시작점으로 쓴다.
    //
    // 사용 예:
    //   if (Element* content = app.GetContentRoot()) { Walk(*content); }
    Element* GetContentRoot() const noexcept;
    // 팝업 허용 영역 공급자를 등록한다(Docs/Design/UiToolkit 9.1절 UW7d — 메뉴·하위 메뉴·콤보·툴팁
    // 등 모든 팝업이 모니터 작업 영역을 넘지 않는 시스템 규칙). 창 호스트가 한 번 부른다(보통
    // platform::Window::WorkAreaAt을 잇는다). Application은 지금과 이후의 루트(툴팁 임시 호스트
    // 포함)에 단다. 빈 delegate면 뗀다(팝업은 창 경계만 지킨다).
    Result<void> SetPopupWorkArea(Element::PopupWorkArea&& provider) noexcept;

    // 이 Application의 문구를 풀 해석 문맥 공급자다(Docs/Design/Localization 9.2a절). 소유하지
    // 않는다 — 공급자는 이 Application보다 오래 산다. PrepareLayout이 프레임마다 Acquire해
    // revision이 바뀌면 루트 호스트의 문맥을 바꾸고, 그 아래 요소가 ApplyTextContext로 다시 푼다.
    // nullptr이면 TextContextProviderScope로 설치한 기본 공급자를 쓰고, 그것도 없으면 문맥이
    // 없다(묶인 레이블을 재거나 표시 문구를 푸는 질의 — 접근성 글자 등 — 가 있으면 Fatal — 공급자
    // 없는 호스트는 없다, Localization 8.3절). 걸 때와
    // SetRoot 때도 바로 Acquire해 호스트 문맥을 맞춘다(첫 측정 전 질의도 호스트 언어로 푼다
    // — 9.2b절).
    //
    // 사용 예:
    //   app.SetTextContextProvider(&textService);
    void SetTextContextProvider(TextContextProvider* provider) noexcept;
    // 공급자(없으면 기본 공급자)의 문맥을 호스트에 옮긴다(revision이 바뀐 때만 — 요소는 다음
    // 측정에서 다시 푼다). PrepareLayout이 부르고, 배치를 건너뛰는 창(최소화)의 제목을 맞추는 창
    // 호스트도 부른다(Docs/Design/Localization 9.2b절 LZ2b5). 호스트 서비스가 아직 없으면(루트·창
    // 서비스를 단 적 없음) 아무것도 하지 않고, 공급자가 없으면 호스트 문맥을 비운다. 공급자가 무효
    // 문맥을 돌려주면 Fatal이다(공급자 계약 위반).
    void SyncTextContext() noexcept;
    // 문맥은 그대로 두고 이 Application의 요소가 다음 측정에서 문구를 다시 적용하게 한다(Docs/
    // Design/Localization 9.3절 LZ3f1 — 글꼴 언어가 바뀌어 같은 글자도 다시 셰이핑해야 할 때, UE
    // InvalidateAllWidgets). 그리기 기록도 모두 다시 하므로 글꼴 cache를 비워 글리프 텍스처가
    // 사라졌을 때도 부른다. 글꼴을 쥔 창 호스트(UiWindowSet)가 부른다.
    void InvalidateTextShaping() noexcept;

    // 창의 텍스트 입력 서비스다(Docs/Design/UiToolkit 19.2절). 창 호스트가 한 번 부르고,
    // Application은 지금과 이후의 루트에 단다. 편집 요소가 찾아 Activate하고, 입력 adapter가 IME
    // 마커 이벤트에서 Process를 부른다. 빈 포인터면 뗀다(IME 문자는 Text 이벤트로만 온다).
    Result<void> SetTextInputService(SharedPtr<TextInputService> service) noexcept;
    // 텍스트 입력을 user가 독점하게 한다. 빈 값이면 독점을 끝낸다(처음 상태 — 마지막에 초점을 받은
    // 편집 요소가 켠다). 사용자마다 초점이 있지만 IME는 창에 하나라, 한 사용자가 화면을 덮고 입력을
    // 모두 받는 동안 다른 사용자의 초점이 IME를 가져가지 못하게 한다(Docs/Design/UiToolkit 19.2절).
    // 초점을 쥔 요소에 Element::OnTextInputOwnerChanged로 알린다. 잃는 쪽이 먼저 조합을 확정하고,
    // 그다음 얻는 쪽이 켠다. 초점은 바꾸지 않는다. 오류: 초점 알림 안에서 부르면 Busy, 할당 실패.
    //
    // 사용 예(게임 화면을 덮는 콘솔):
    //   REQUIRE(app.SetTextInputOwner(consoleUser));
    //   ... 콘솔이 열린 동안 ...
    //   (void)app.SetTextInputOwner({});
    Result<void> SetTextInputOwner(Optional<uint32> user) noexcept;
    // IME 기록 마커(TextInputMethod)를 서비스에 넘긴다. 초점 요소가 맡으면
    // (Element::OnTextInputRecord) 서비스를 부르지 않는다. 서비스가 없으면 false다.
    bool ProcessTextInput(uint32 record) noexcept;
    // 초점 요소를 모두 쥔 채 run을 바로 한 번 부른다. 입력 경로 밖에서 편집 칸의 조합을 확정시키는
    // 호스트가 쓴다. 확정 알림(TextChanged)의 처리기가 편집 칸을 트리에서 떼고 마지막 참조를
    // 놓아도, run이 끝난 뒤에 지워진다. 할당하지 않는다.
    //
    // 사용 예:
    //   app.RunHoldingFocus(Delegate<void()>::CreateLambda(
    //       [service, context]() noexcept { service->Deactivate(*context); }));
    void RunHoldingFocus(const Delegate<void()>& run) noexcept;

    // 창의 커서 서비스다(Docs/Design/UiToolkit 23.5절). 잠근 capture(PointerReply::lockCursor)에
    // LockPointer, 풀릴 때 UnlockPointer를 부른다. 빈 포인터면 뗀다(잠금은 capture만 하고 delta는
    // 위치 차이다). 이미 잠근 capture는 잠글 때의 서비스로 푼다.
    Result<void> SetCursorService(SharedPtr<CursorService> service) noexcept;
    // 창의 화면 색 서비스다(Docs/Design/UiToolkit 25.8절 — 스포이드). 빈 포인터면 뗀다. 있고 없음이
    // 바뀌면 스타일 revision이 올라 다음 측정에서 스포이드 버튼이 활성·비활성을 다시 맞춘다.
    Result<void> SetScreenColorService(SharedPtr<ScreenColorService> service) noexcept;
    // 링크 열기 서비스를 단다(Docs/Design/UiToolkit 27.10절 — 빈 포인터면 뗀다). 리치 텍스트 링크가
    // 클릭 콜백이 처리하지 않은 href를 연다.
    Result<void> SetLinkService(SharedPtr<LinkService> service) noexcept;
    // 화면 판독기 알림 서비스를 단다(Docs/Design/UiToolkit 53.14.5절 — 빈 포인터면 뗀다).
    // Announce가 쓴다.
    Result<void> SetAnnouncementService(SharedPtr<AnnouncementService> service) noexcept;
    // 창 주의 서비스를 단다(Docs/Design/UiToolkit 39.1절 — 빈 포인터면 뗀다). FlashWindow·
    // DrawWindowAttention이 쓴다.
    Result<void> SetWindowAttentionService(SharedPtr<WindowAttentionService> service) noexcept;
    // 모달 창 서비스를 단다(Docs/Design/UiToolkit 41.3절 — 빈 포인터면 뗀다). OpenModalWindow·
    // CloseModalWindow가 쓴다.
    Result<void> SetModalWindowService(SharedPtr<ModalWindowService> service) noexcept;
    // 자식 창 서비스를 단다(Docs/Design/UiToolkit 33.27절 — 빈 포인터면 뗀다). ChildWindow가 쓴다.
    Result<void> SetChildWindowService(SharedPtr<ChildWindowService> service) noexcept;
    // 시스템 모달 서비스를 단다(Docs/Design/RocksStrata 23장 STD59 — 빈 포인터면 뗀다). 요소가
    // FindUiHostServices()->SystemModal()로 OS 모달 대화상자를 맡긴다.
    Result<void> SetSystemModalService(SharedPtr<SystemModalService> service) noexcept;
    // Real이 아닌 UI 시계의 소스를 단다(53.6.1절 4항 — Docs/Design/UiToolkit/53-Ut6Completion/
    // 53.06-Uh2Design.ko.md). 빈 포인터면 뗀다. Real·범위 밖은 InvalidArgument, 묶음 할당 실패는
    // OutOfMemory다.
    Result<void> SetClockSource(UiClock clock, SharedPtr<UiClockSource> source) noexcept;
    // 위 층 모듈이 Application마다 하나 두는 부착 자료다(53.6.1절 2항 — ApplicationAttachment).
    // key는 부착 종류마다 둔 상수의 주소다. 같은 key는 AlreadyExists, null key·빈 포인터는
    // InvalidArgument, Shutdown 뒤에는 NotReady다. 찾기는 없으면 nullptr이다.
    Result<void> AddAttachment(const void* key,
                               SharedPtr<ApplicationAttachment> attachment) noexcept;
    ApplicationAttachment* FindAttachment(const void* key) const noexcept;
    // 이 창의 알림 목록이다(Docs/Design/UiToolkit 41.2절 — UE FSlateNotificationManager). 앱이 창
    // 루트 Overlay 맨 위에 둔 목록을 약하게 단다(빈 포인터면 뗀다). NotificationList::Find가 쓴다.
    void SetNotificationList(const SharedPtr<NotificationList>& list) noexcept;
    // 단 목록이다(없거나 이미 사라졌으면 nullptr). 목록은 창 트리가 쥐므로 돌려준 포인터는 그
    // 트리가 바뀌기 전까지만 쓴다(오래 쥘 일은 NotificationList::Find를 다시 부른다).
    NotificationList* GetNotificationList() const noexcept;
    // 그 포인터의 capture가 커서를 잠갔는지다(시험·진단).
    bool IsCursorLocked(PointerSource source, uint32 user, uint32 pointer) const noexcept;
    // 창의 커서 서비스다(달지 않았으면 빈 포인터).
    SharedPtr<CursorService> GetCursorService() const noexcept;

    // 위젯 스타일 색을 풀 테마다(UW3b — 기본은 UE 다크 테마). 바꾸면 그리기 캐시를 모두 다시
    // 만든다. BuildPaintList에 넘긴 목록은 이 Application의 테마를 빌린다.
    void SetTheme(const ThemeColors& theme) noexcept;
    const ThemeColors& Theme() const noexcept;
    // 루트가 물려받는 전경색이다(UE SWindow::SetForegroundColor — Docs/Design/UiToolkit 53.16.2절).
    // 색을 정하지 않은 글자와 아이콘이 이 색으로 그려진다. 기본은 흰색이고(게임 화면), 창
    // (UiWindow)은 ThemeSlot::Foreground를 준다. 물려받을 부모가 없으므로 Specified·Theme 말고는
    // InvalidArgument다. 바꾸면 그리기 캐시를 모두 다시 만든다.
    //
    // 사용 예(창 없이 창 내용을 찍는 캡처):
    //   (void)app.SetForegroundColor(ColorRef::FromTheme(ThemeSlot::Foreground));
    Result<void> SetForegroundColor(ColorRef color) noexcept;
    ColorRef GetForegroundColor() const noexcept;

    // 벡터 brush(SVG 아이콘)를 래스터 자리로 바꿀 resolver다(Docs/Design/UiToolkit 17.2절 —
    // 렌더러의 VectorImageAtlas). resolver는 이 Application보다 오래 살아야 한다. resolver가
    // atlas를 비워 Revision이 바뀌면 다음 그리기 갱신이 테마 revision을 올려 캐시를 모두 다시
    // 만든다.
    void SetVectorImageResolver(VectorImageResolver* resolver) noexcept;

    // UI 에셋 해석기를 단다(Docs/Design/UiToolkit 41.16절 4항 — Image::SetAssetBrush가 lease를
    // 얻는다). 소유하지 않는다. 대상이 바뀌면 스타일 revision이 올라 이미 붙은 Image가 다음
    // 측정에서 다시 얻는다. 해석기 Revision이 바뀌면 다음 PrepareLayout 앞에서 전체를 다시
    // 측정한다(3항). 호스트는 해석기를 부수기 전에 null로 뗀다. 오류: 호스트 묶음 할당 실패
    // OutOfMemory.
    //
    // 사용 예:
    //   (void)app.SetAssetResolver(&assetBrushes);   // 종료: app.SetAssetResolver(nullptr)
    Result<void> SetAssetResolver(UiAssetResolver* resolver) noexcept;
    UiAssetResolver* GetAssetResolver() const noexcept;

    // list를 비우고 이 창의 그리기 값(테마·전경색·벡터 해석기·프레임 시각)을 넣는다. 창 밖에
    // 요소를 따로 그릴 때(탭 끌기 그림) 부르면 창 안에서 그린 것과 색이 같다. list는 테마와
    // 해석기를 빌리므로 이 Application보다 오래 쓰지 않는다.
    //
    // 사용 예:
    //   PaintList list(allocator);
    //   app.PreparePaintList(list);
    //   auto painted = element.Paint(list, 0);
    void PreparePaintList(PaintList& list) const noexcept;
    // 변경된 배치를 반영하고 목록을 새로 기록한다. 지역 CachePanel의 기록은 재사용한다.
    Result<void> BuildPaintList(const Geometry& geometry, float layoutScale,
                                PaintList& list) noexcept;

    // 창 전체 캐시를 선택한 호스트의 프레임 진입점이다. Revision이 같으면 이전 배치를 재사용한다.
    Result<const CacheRoot*> UpdatePaintCache(const Geometry& geometry, float layoutScale) noexcept;

    // 오프스크린 표면을 사용하는 호스트는 배치를 끝낸 뒤 표면을 준비하고 그리기 캐시를 갱신한다.
    Result<void> PrepareLayout(const Geometry& geometry, float layoutScale) noexcept;
    Result<const CacheRoot*> UpdateArrangedPaintCache() noexcept;

    // UI 통계의 이 창 몫이다(Docs/Design/UiToolkit 53.10.4절 — UiStatisticsPublisher가 읽는다):
    // 마지막 캐시 갱신이 한 일, 루트 아래 무효화 누계(이유별), 루트 아래 붙은 가상 목록 행 수다.
    const PaintCacheStats& LastPaintUpdate() const noexcept;
    InvalidationCounts Invalidations() const noexcept;
    usize AttachedListRows() const noexcept;

    // focus는 사용자별이다. 콜백 안에서 focus를 다시 변경하면 Busy를 돌려준다.
    // 빈 scope에는 미처리 키를 받을 창 전역 명령 목록을 지정한다.
    Result<void> SetCommands(const SharedPtr<Element>& scope,
                             const SharedPtr<CommandList>& commands) noexcept;
    // 창 단위 명령 목록을 더한다(Docs/Design/UiToolkit 9.1절 UW7c R4). 초점 경로·전역 목록이
    // 처리하지 않은 키를 더한 차례로 본다. 같은 목록을 다시 더하면 AlreadyExists다. 목록 소유자가
    // 사라지기 전에 RemoveWindowCommands로 뗀다.
    //
    // scope를 주면 그 요소가 창에 보이는 동안만 키를 받는다(보이지 않는 탭 안이거나 숨었거나
    // 사라졌으면 받지 않는다 — Docs/Design/RocksStrata 43장 STD394). 요소를 쥐지 않는다.
    //
    // 사용 예(레벨 탭이 앞에 있을 때만 Ctrl+S가 레벨을 저장한다):
    //   (void)app.AddWindowCommands(levelCommands, levelContent);
    Result<void> AddWindowCommands(const SharedPtr<CommandList>& commands,
                                   const SharedPtr<Element>& scope = {}) noexcept;
    // 메뉴 막대의 가속키(Alt+글자, F10) 목록을 더한다. 더한 차례와 상관없이 AddWindowCommands의
    // 목록이 모두 본 뒤에 키를 받는다. 전역 목록이나 듣고 있는 창 명령에 묶인 키는 그 명령이 꺼져
    // 있어도 받지 않는다 — 단축키를 눌렀는데 메뉴가 열리는 일이 없다(Docs/Design/UiToolkit
    // 33.21절 3). 이미 AddWindowCommands로 더한 목록도 AlreadyExists다. 떼기는
    // RemoveWindowCommands다.
    //
    // 사용 예(Alt+S가 명령이면 명령이, 아니면 Select 메뉴가 받는다):
    //   (void)app.AddWindowCommands(playCommands, levelContent);
    //   (void)app.AddWindowAccelerators(menuAccelerators);
    Result<void> AddWindowAccelerators(const SharedPtr<CommandList>& commands) noexcept;
    void RemoveWindowCommands(const CommandList& commands) noexcept;
    // 명령 id를 매핑한 창 명령 목록 가운데 element에 듣는 첫 번째다(범위가 없거나 element를 담은
    // 범위). 가속키 목록은 보지 않는다. 그 탭이 지금 앞에 있는지는 보지 않는다. 없으면 null이다.
    // element에서 연 다른 창이 같은 명령을 부를 때 쓴다(Docs/Design/UiToolkit 33.27절 8).
    SharedPtr<CommandList> FindWindowCommands(const Element& element, Guid id) const noexcept;
    // 마지막으로 키를 보냈거나 포인터를 누른 사용자다(처음엔 0 — UE
    // FSlateApplication::GetUserIndexForKeyboard). 명령 동작(CommandAction)은 사용자 인자를 받지
    // 않으므로, 초점·편집 상자를 열 사용자가 필요한 동작이 이것을 읽는다(키 명령이면 그 키의
    // 사용자, 메뉴 클릭이면 누른 사용자 — Docs/Design/RocksStrata 26장 STD88).
    uint32 LastInputUser() const noexcept {
        return lastInputUser_;
    }

    bool IsControlDown(uint32 userId) const noexcept;
    bool IsShiftDown(uint32 userId) const noexcept;
    bool IsAltDown(uint32 userId) const noexcept;
    // Super 키(Windows 키·Mac Cmd)가 눌렸는지다. 수정키를 정확히 가리는 단축키(키 보기 Ctrl+Alt+K —
    // Docs/Design/Localization 7.8절)가 쓴다.
    bool IsSuperDown(uint32 userId) const noexcept;
    // key(왼쪽·오른쪽을 가린 Shift·Control·Alt·Super)가 눌렸는지다. 수정키가 아니면 거짓이다. 새로
    // 초점을 얻은 게임 화면이 이미 눌린 수정키를 게임에 알릴 때 쓴다(UE FModifierKeysState).
    //
    // 사용 예:
    //   if (app->IsModifierKeyDown(0, input::Key::LeftControl)) { ... }
    bool IsModifierKeyDown(uint32 userId, input::Key key) const noexcept;

    // 스타일 등록부다(Docs/Design/UiToolkit 20.11절 — 호스트가 하나 만들어 모든 Application에
    // 준다). 바꾸면 활성 집합 이름으로 다시 찾는다.
    void SetStyleRegistry(SharedPtr<StyleRegistry> registry) noexcept;
    // 붙인 등록부다(없으면 null — 밀도 전환 RebuildStandardStyles, 42.7절 UWS5).
    const SharedPtr<StyleRegistry>& GetStyleRegistry() const noexcept;
    // 활성 앱 스타일 집합을 이름으로 고른다(UE FAppStyle — 기본 CoreStyleName, 에디터는
    // EditorStyle). 등록부에 없으면 NotFound이고 바꾸지 않는다. 바뀌면 전체 측정·그리기를 다시
    // 한다.
    Result<void> SetAppStyle(StringView name) noexcept;

    // UI 시계다(Docs/Design/UiToolkit 20.3절 — 툴팁 지연·타이머·애니메이션 부품이 모두 이것을
    // 본다). 비우면 단조 시계다. 시험·snapshot은 ManualClock을 준다. 바꾸면 열린 툴팁을 닫고 다음
    // BeginFrame을 첫 프레임(간격 0)으로 본다.
    void SetClock(ClockFunction&& clock) noexcept;
    // 지금 UI 시각(초)이다(소스 + 교체 차이 — 20.3절). 프레임 시각과 달리 부를 때마다 시계를 읽어
    // 콜백 실행 시간을 잴 수 있다(색 선택기 성능 판정 — 25.6절).
    double ReadClock() const noexcept;
    // 사용자의 키 → navigation 대응이다(Docs/Design/UiToolkit 20.7절 — UE 사용자별
    // FNavigationConfig). 정하지 않은 사용자는 기본값(NavigationConfig::Default)이다.
    Result<void> SetNavigationConfig(uint32 userId, const NavigationConfig& config) noexcept;
    const NavigationConfig& GetNavigationConfig(uint32 userId) const noexcept;
    // 프레임을 시작한다: 시계를 한 번 읽어 프레임 시각을 정하고(간격은 MaxFrameDeltaSeconds로
    // 자른다 — UE TickTime) host 묶음에 싣는다. 호스트는 입력 처리 전에 부른다. 부르지 않은 채
    // PrepareLayout이 오면 그것이 먼저 부른다.
    //
    // 사용 예(호스트 루프):
    //   app.BeginFrame();
    //   adapter.RouteBatch(events, consumed, dropped);
    //   app.PrepareLayout(root, scale);
    void BeginFrame() noexcept;
    // 미룬 해체 통지를 넣는다(Docs/Design/UiToolkit 21.4절 — 소멸자에서 사용자 코드를 부르지 않는
    // 요소가 쓴다). 프레임 시작(BeginFrame·암묵 프레임)과 Shutdown에서 돈다.
    Result<void> DeferTeardown(Delegate<void()>&& teardown) noexcept;
    // 대기열을 지금 돌린다(돈 항목 수). 호스트가 창을 부수기 전에 Shutdown으로 부른다.
    usize RunDeferredTeardown() noexcept;
    usize PendingTeardownCount() const noexcept;
    // 루트를 떼고 미룬 해체 통지를 모두 돌린다. 호스트가 Application을 부수기 전에 부른다 —
    // 부르지 않으면 소멸 때 남은 통지는 돌지 않고(소멸자 규칙) 경고 로그에 개수가 남는다. 대기열
    // 항목은 UserWidget 등을 RootRef로 붙잡으므로 ObjectRegistry는 이 Application보다 오래 살아야
    // 한다(버릴 때도 RootRef가 저장소를 만진다).
    void Shutdown() noexcept;
    // 바깥 시간으로 프레임을 시작한다(월드 위젯 — World 시간, UE WidgetComponent). 유한하지 않은
    // 시각은 무시하고, 간격은 0과 maximumDelta 사이로 자른다. 일부러 드물게 그리는 창은 더 큰
    // 상한을 준다.
    void BeginFrame(const FrameTime& time, double maximumDelta = MaxFrameDeltaSeconds) noexcept;
    const FrameTime& GetFrameTime() const noexcept;
    // 다음 타이머·툴팁 마감까지 남은 초다. 호스트가 펌프 대기 시간을 정한다(Docs/Design/UiToolkit
    // 19.2절 — caret 깜빡임·툴팁 지연·하위 메뉴 지연). 프레임 타이머나 진행 중인 툴팁 페이드가
    // 있으면 0, 기다릴 것이 없으면 NoTimerDeadline이다. 이미 지난 마감도 0이다. 보낼 합성 포인터
    // 이동(SynthesizePointerMoves)이 남았어도 0이다.
    //
    // 사용 예(호스트 루프):
    //   const double wait = app.SecondsUntilNextTimer();
    //   platform::WaitForMessages(ToMilliseconds(wait));   // 입력·깨움·마감 중 먼저 온 것까지
    double SecondsUntilNextTimer() const noexcept;
    // 호스트 서비스에 남은 프레임 동작(DeferFrameAction)이나 배치 전 동작(DeferUntilLayout)이
    // 있는가다 — 매 프레임 결합(Tick)과 다음 배치로 넘긴 지연 결합이 다음 프레임을 기다린다. 유휴
    // 호스트 루프는 참이면 마감 없이 쉬지 않고 약 한 프레임까지만 기다린다(Docs/Design/UiToolkit/
    // 53-Ut6Completion/53.05-Uh1Design.ko.md 53.5.4절 9항).
    //
    // 사용 예(호스트 루프):
    //   const uint32 cap = app.HasPendingHostActions() ? FrameWaitMilliseconds : IdleCap;
    bool HasPendingHostActions() const noexcept;
    // 루트에 아직 처리하지 않은 측정 요청이 있는가다. 배치하는 중에 생긴 요청(스크롤 막대 칸,
    // Arrange가 보이게 한 접힌 자식)은 다음 PrepareLayout에서 처리된다. 유휴 호스트 루프는 그리는
    // 창에서 참이면 약 한 프레임까지만 기다린다(Docs/Design/UiToolkit 33.29절). 루트가 없으면
    // 거짓이다.
    bool HasPendingLayout() const noexcept;

    Result<void> SetToolTipTiming(double delay, double fade) noexcept;
    double ToolTipDelay() const noexcept;
    double ToolTipFade() const noexcept;
    // 활성 화면의 접근성 트리를 부모 우선으로 복사한다. 이름도 값도 동작도 없는 배치용 틀과 버튼
    // 안의 글자는 빠지고 그 자식은 위 노드에 붙는다(Docs/Design/UiToolkit 53.14.3절). 그래서 맨 위
    // 노드(parent가 IndexNone)는 여럿일 수 있다. focused는 user의 초점이다.
    Result<Array<AccessibleNode>> AccessibleTree(uint32 user = 0) const noexcept;
    // 화면 판독기가 text를 읽게 한다. 초점이 가지 않아 판독기가 모르는 변화(알림, 저장 끝남)에
    // 쓴다. NotificationList는 새 알림마다 스스로 부른다. 문구는 이 창의 언어로 푼다. 듣는 도구나
    // 서비스가 없으면 아무 일도 하지 않는다.
    //
    // 사용 예:
    //   app.Announce(Loc("Editor.Saved", "All assets saved"));
    void Announce(const Text& text) const noexcept;
    // 판독기나 자동화 도구가 부탁한 동작을 한다. 사람이 조작한 것과 같은 알림이 온다. 했으면
    // 참이다. 요소가 이 창의 트리에 없거나, 숨었거나, 꺼졌거나(ScrollIntoView는 꺼져도 한다), 그
    // 동작을 받지 않으면 아무것도 하지 않고 거짓이다. 입력 처리와 같은 때(프레임 시작)에 부른다.
    //
    // 사용 예:
    //   for (const AccessibleNode& node : tree) {
    //       if (node.name.View() == "Save") {
    //           (void)app.PerformAccessibleAction(node.native.Lock(), AccessibleAction::Invoke);
    //       }
    //   }
    bool PerformAccessibleAction(const SharedPtr<Element>& element, AccessibleAction action,
                                 const AccessibleArgument& argument = {}) noexcept;
    bool IsToolTipOpen(uint32 user) const noexcept;
    void CloseToolTip(uint32 user) noexcept;
    // content를 그 사용자의 툴팁으로 지연 없이 연다(Docs/Design/Localization 7.8절 키 보기 — 소유
    // 요소 없이 진단 내용을 포인터 자리에 보일 때). position은 창 좌표이고 hover 툴팁처럼 커서
    // 오른쪽 아래(아래가 모자라면 위)에 놓는다. 지연은 없지만 테마의 나타남 페이드는 hover 툴팁처럼
    // 따른다(첫 프레임은 투명). 그 사용자의 열린 툴팁은 먼저 닫는다. 소유 요소가
    // 없으므로 포인터가 position과 다른 자리로 움직이거나, 누르거나, 보조 키가 아닌 키를 누르면
    // 닫힌다(같은 자리의 합성 이동으로는 닫지 않는다). content는 닫힐 때 층에서 떨어진다.
    //
    // 오류: 빈 content·부모가 있는 content·유한하지 않은 position InvalidArgument, 루트가 없음
    // NotFound, 할당 실패(실패하면 열린 툴팁은 닫힌 채다).
    //
    // 사용 예:
    //   auto tip = SharedPtr<ToolTip>::TryMake(allocator, allocator);
    //   (void)tip.Value()->Construct({.text = label});
    //   (void)app.ShowToolTipAt(user, tip.Value(), pointer);
    Result<void> ShowToolTipAt(uint32 user, const SharedPtr<Element>& content,
                               Vec2 position) noexcept;

    bool IsHovered(const Element& target, uint32 user = 0) const noexcept;
    // 어느 사용자든 target(또는 그 자손) 위에 포인터를 두고 있는지다(hover 경로 조회 — 진입·이탈
    // 통지를 세지 않으므로 통지 중 경로가 바뀌어도 어긋나지 않는다).
    bool IsHoveredByAnyUser(const Element& target) const noexcept;
    // user의 마우스 밑에 있는 가장 안쪽 요소다. 마우스가 창 밖이거나 요소가 숨었으면 null이다.
    //
    // 사용 예(커서 밑의 것이 무엇인지 묻는 명령):
    //   if (const SharedPtr<Element> under = app.HoveredElement()) { Explain(*under); }
    SharedPtr<Element> HoveredElement(uint32 user = 0) const noexcept;
    // 어느 사용자든 초점을 target 자신이 쥐고 있는지다(자손의 초점은 세지 않는다 — UE
    // HasKeyboardFocus). 목록이 선택 바탕의 짙고 옅음을 고를 때 쓴다.
    bool HasFocus(const Element& target) const noexcept;
    // 어느 사용자든 초점이 target이나 그 자손에 있는지다(UE HasFocusedDescendants와
    // HasAnyUserFocus를 함께 본 것).
    bool IsFocusWithin(const Element& target) const noexcept;
    // 그 사용자의 모든 포인터(커서와 닿은 손가락)를 hover에서 지우고 툴팁을 닫는다. 사용자가 사라질
    // 때 쓴다.
    void ClearHover(uint32 user) noexcept;
    // 포인터 하나만 hover에서 지운다(Docs/Design/UiToolkit 20.18절). 그 사용자의 다른 포인터가 아직
    // 위에 있는 요소는 나감을 받지 않는다. 마우스는 사용자마다 하나라 pointerId를 보지 않고, 툴팁도
    // 닫는다. 기억이 없으면 아무 일도 없다.
    //
    // 사용 예(커서가 창을 떠남 — 닿아 있는 손가락은 그대로 둔다):
    //   app.ClearHover(PointerSource::Mouse, event.userId, 0);
    void ClearHover(PointerSource source, uint32 user, uint32 pointerId) noexcept;
    // 창이 그 사용자의 커서를 잃었을 때(MouseLeave·PointerCaptureLost) 합성 이동 기억을 지운다
    // (Docs/Design/UiToolkit 20.14절). 다음 실제 마우스 사건까지 그 사용자에게 합성 이동을 보내지
    // 않는다. hover는 건드리지 않는다(떠남이면 ClearHover도 부른다). 기억이 없으면 아무 일도 없다.
    //
    // 사용 예(입력 어댑터 — 커서가 창을 떠남):
    //   app.ClearHover(PointerSource::Mouse, event.userId, 0);
    //   app.ForgetPointer(event.userId);
    void ForgetPointer(uint32 user) noexcept;
    bool HasAnyUserFocus(const Element& element) const noexcept;
    // 여러 가상 창을 가로지르는 포인터의 다음 이벤트를 어느 창에 보낼지 결정한다.
    bool HasPointerCapture(PointerSource source, uint32 user, uint32 pointer) const noexcept;
    bool HasMouseCapture(const Element& element, uint32 user, uint32 pointer) const noexcept;
    // 어느 사용자·포인터든 살아 있는 capture가 있는지다(UE FSlateApplication::HasAnyMouseCaptor —
    // 끄는 중에는 제자리 편집을 시작하지 않는다, Docs/Design/UiToolkit 26.8절).
    bool HasAnyPointerCapture() const noexcept;
    // 이 Application으로 온 마지막 이벤트 기준으로 그 포인터의 button이 눌려 있는지다(Down에서
    // 켜고 Up·Cancel에서 끈다 — capture가 다른 요소에 있어도 안다, Docs/Design/UiToolkit 26.8절
    // 제자리 편집의 "누른 채 끌기"). 창 밖에서 놓아 Up이 오지 않으면 다음 Down·Up까지 남는다.
    bool IsPointerButtonDown(PointerSource source, uint32 user, uint32 pointer,
                             input::MouseButton button) const noexcept;
    // target이 쥔 capture를 모두 푼다(UE FReply::ReleaseMouseCapture — 끄는 중 Esc 등). 잠근 커서는
    // 되돌리고 target에 OnPointerCaptureLost를 보낸다. source를 주면 그 장치의 것만 푼다(닿아 있는
    // 손가락은 두고 마우스만 놓기).
    void ReleasePointerCaptures(const Element& target,
                                Optional<PointerSource> source = {}) noexcept;
    // 포인터 이벤트의 응답 밖에서 target이 마우스를 잡는다(UE FSlateApplication::
    // ProcessExternalReply의 CaptureMouse). 게임 화면처럼 이벤트가 아니라 게임 코드가 잡기를
    // 정하는 요소가 쓴다. 다른 요소가 쥔 capture는 잃는다. lockCursor면 커서를 숨기고
    // at(창 좌표)에 붙인다(PointerReply::lockCursor와 같다). 이미 target이 쥐었으면 잠금만 더한다.
    // 단추를 놓아도 쥐고 있으려면 target의 Up 응답이 capture를 요청해야 한다.
    // 오류: 이 Application의 트리에 없는 target NotFound, 보이지 않거나 비활성 InvalidArgument,
    // 포인터를 취소하는 중 Busy, 할당 실패.
    //
    // 사용 예:
    //   (void)app->CapturePointer(*this, center, true);
    //   ...
    //   app->ReleasePointerCaptures(*this);
    Result<void> CapturePointer(Element& target, Vec2 at, bool lockCursor,
                                uint32 userId = 0) noexcept;
    SharedPtr<Element> GetFocus(uint32 userId) const noexcept;
    // cause가 Navigation이면 대상에 초점 외곽선을 켠다(9.1절 UW4f1). 같은 대상에 다시 부르면
    // 원인과 외곽선만 바꾼다(키보드로 옮긴 초점을 마우스로 누르면 외곽선이 꺼진다).
    Result<void> SetFocus(uint32 userId, const SharedPtr<Element>& target,
                          FocusCause cause = FocusCause::Direct) noexcept;

    // 직접 소유자가 보관한 참조를 찾아 같은 포커스 검사를 적용한다.
    Result<void> SetFocus(uint32 userId, Element& target,
                          FocusCause cause = FocusCause::Direct) noexcept;
    // 사용자 초점의 원인이다. 창 초점이면 Pointer, 초점이 없으면 Direct다.
    FocusCause GetFocusCause(uint32 userId) const noexcept;
    // 요소 초점 없이 창이 그 사용자의 초점을 가졌는지다(UE에서 초점 경로가 SWindow 하나인
    // 상태 — Docs/Design/UiToolkit 20.7절). 요소 초점이 없는 사용자가 scope 없는 라우팅
    // (RoutePointer)으로 초점 받을 요소가 없는 곳을 누르면 켜지고, 그 사용자의 SetFocus(비우기
    // 포함)와 입력 초기화(ResetInput)가 끈다. 창 초점에서 scope 없는 Tab은 첫 대상, Shift+Tab은
    // 마지막 대상으로 가고 방향키는 옮기지 않는다. scope 라우팅(RouteKeyWithin·RoutePointerWithin
    // — 화면·팝업)은 창 초점을 만들지도 쓰지도 않는다(그 범위의 주인이 초점 규칙을 정한다).
    //
    // 사용 예(빈 곳을 눌러 요소 초점이 없어진 것과 초점을 한 번도 받지 않은 것을 가른다):
    //   if (app.HasWindowFocus(0)) { /* 창 초점 — 다음 Tab이 첫 대상으로 간다 */ }
    bool HasWindowFocus(uint32 userId) const noexcept;
    // 요소 초점이 없는 사용자의 키를 창 대신 받을 요소를 정한다(Docs/Design/UiToolkit 20.7절 창 키
    // 대상 — UE 대화상자는 SWindow 자신이라 창 초점에서도 Enter·Escape를 받는다). 빈 포인터면
    // 지운다. 키는 target에서 루트까지의 경로로 가고, 순서는 요소 초점이 있을 때와 같다. Tab은
    // 창 초점처럼 첫 대상, Shift+Tab은 마지막 대상으로 간다. 대상은 초점을 갖지 않으므로 GetFocus와
    // HasWindowFocus는 바뀌지 않는다. scope 라우팅(메뉴·팝업·활성 화면)에서는 쓰지 않는다.
    // 수명: 약한 참조로 든다. 지금 루트 아래에 있고 보이고 활성일 때만 쓰며, 아니면 정하지 않은
    // 것과 같다. 오류 없음. 모달 창의 내용은 창 호스트(UiWindowSet)가 정한다.
    //
    // 사용 예(모달이 아닌 창에서 빈 곳을 누른 뒤에도 Escape로 닫는다):
    //   window->App().SetWindowKeyTarget(content);
    void SetWindowKeyTarget(const SharedPtr<Element>& target) noexcept;

    // focus 경로의 키·문자 이벤트를 전달한다. 문자와 키 해제는 미리보기 없이 전달한다.
    // 패드 버튼 누름·뗌을 키 경로로 보낸다(Docs/Design/UiToolkit 20.8절 — KeyEvent::chord.gamepad,
    // D-pad는 navigation, South 확인·East 뒤로). 하나라도 처리하면 true다.
    bool RouteGamepadButtons(uint32 user, uint32 pressed, uint32 released = 0,
                             const SharedPtr<Element>& scope = {}) noexcept;
    // 패드 상태 하나를 반영한다: 버튼 변화(RouteGamepadButtons)와 왼쪽 스틱 navigation(임계값·반복
    // 간격 — 프레임 시각). index는 패드 자리다. 처리하면 true다.
    Result<bool> RouteGamepadState(uint32 user, uint32 index, const input::GamepadSnapshot& pad,
                                   const SharedPtr<Element>& scope = {}) noexcept;
    // 패드 상태 기억을 지운다(창 초점 잃음·입력 넘침).
    void ResetGamepads() noexcept;
    // 패드 누름을 취소로 끝낸다(끊김·UI 밖으로 넘김 — 뗌을 보내면 버튼이 눌린다). 화면 입력
    // 경로(ScreenInputRouter)가 UI 입력을 끌 때도 부른다.
    void CancelGamepadKeys(uint32 user) noexcept;
    // user의 입력이 잠시 끊긴다(다른 사용자가 화면을 덮고 입력을 모두 받기 시작함). 초점 경로의
    // 키와 패드 누름을 취소로 끝내고, hover와 툴팁, 포인터 자리, 눌린 수정키를 잊는다. 뗌이 이
    // 사용자에게 오지 않기 때문이다. 초점은 그대로 둔다. 포인터 capture는 CancelPointers로 따로
    // 푼다.
    //
    // 사용 예:
    //   app.CancelPointers(PointerSource::Mouse);
    //   app.SuspendUserInput(playerUser);
    void SuspendUserInput(uint32 user) noexcept;
    // 보내지 않고 패드 상태만 기억한다(UI가 이 입력을 받지 않을 때 — 다음 누름·뗌 판정이 맞게).
    void SyncGamepadState(uint32 user, uint32 index, const input::GamepadSnapshot& pad) noexcept;
    Result<bool> RouteKey(uint32 userId, const input::InputEvent& event) noexcept;

    Result<bool> RouteKeyWithin(uint32 userId, const input::InputEvent& event,
                                const SharedPtr<Element>& scope) noexcept;

    // 트리 순서로 focus를 옮긴다. wrap이 false면 끝에서 이동하지 않는다. cause는 옮긴 원인이다:
    // 사용자의 Tab·방향키·게임패드 이동만 Navigation(외곽선·키보드 툴팁)이고, 코드가 옮기는
    // 경우(메뉴·화면의 첫 초점 등)는 기본 Direct다.
    Result<bool> MoveFocus(uint32 userId, bool forward, bool wrap = false,
                           FocusCause cause = FocusCause::Direct) noexcept;

    Result<bool> MoveFocusWithin(uint32 userId, const SharedPtr<Element>& root, bool forward,
                                 bool wrap, FocusCause cause = FocusCause::Direct) noexcept;

    // 방향으로 마주 보는 요소를 고른다. 같은 행·열에 놓인 대상을 먼저 고려한다.
    Result<bool> Navigate(uint32 userId, FocusDirection direction,
                          const SharedPtr<Element>& scope = {},
                          FocusCause cause = FocusCause::Direct) noexcept;

    // 초점 요소의 툴팁을 지연 없이 연다(키보드 사용자가 닫힌 툴팁을 다시 볼 때 — InputAdapter의
    // Ctrl+F1). 툴팁이 없거나 초점이 없으면 false다.
    bool ShowFocusToolTip(uint32 userId) noexcept;

    // 열린 팝업(메뉴·콤보)과 툴팁을 모두 닫는다(창 테두리를 눌렀을 때 — UE DismissAllMenus).
    void DismissPopups() noexcept;
    // 이 앱 루트 아래에 메뉴로 세는 팝업(메뉴·콤보·하위 메뉴·오류 마커)이 열려 있는지다(UE
    // AnyMenusVisible — Docs/Design/UiToolkit 44.6절). 툴팁·끌기 장식·진단 강조는 세지 않는다.
    // 트리를 순회하므로 매 프레임이 아니라 판정 때(예: 자동 저장을 미룰지) 부른다. 창이 여럿이면
    // UiWindowSet::AnyMenusOpen이 모든 창의 앱에 묻는다.
    //
    // 사용 예:
    //   if (app.HasOpenPopups()) {
    //       return AutoSaveDecision::Postpone;
    //   }
    bool HasOpenPopups() const noexcept;

    // 포인터 누름 관찰자다(UE 메뉴 stack이 누름 뒤 초점이 모든 메뉴 밖으로 가면 닫는 것 —
    // FMenuStack::OnMenuContentLostFocus, Docs/Design/UiToolkit 20.15절). capture가 없는 실제
    // 누름(Down)을 경로로 보내고 누름 초점까지 정한 뒤 누름 경로와 함께 부른다. 누름 경로는
    // 라우팅 전에 잡은 맞은 요소와 그 부모들(창 루트까지)이고, 팝업 층(메뉴·툴팁)에 닿으면 그
    // 층을 연 요소로 건너가 이어 간다 — 맞은 요소가 메뉴 안이면 메뉴를 연 anchor와 그 조상도
    // 든다. 라우팅 중 처리기가 메뉴를 닫거나 요소를 떼어도 바뀌지 않는다(알림 동안 살아 있다).
    // 맞은 요소가 없으면 비어 있다. 누름을 소비하지 않는다(이미 아래 요소에 갔다). 그 누름을
    // 보내는 동안이나 알림 동안 붙인 관찰자는 이번 누름을 받지 않는다(그 누름이 연 메뉴를 바로
    // 닫지 않게). 떼기는 알림 중이면 알림이 끝난 뒤 반영된다(뗀 관찰자는 그 뒤 불리지 않는다).
    // 경로를 만들지 못하면(메모리) 오류를 남기고 그 누름은 알리지 않는다.
    //
    // 사용 예(메뉴 막대 — 열린 메뉴 밖을 누르면 닫는다. 누름은 아래 요소도 받는다):
    //   auto id = app.AddPressObserver(Application::PressObserver::CreateLambda(
    //       [this](const PointerEvent&, Span<const SharedPtr<Element>> path) noexcept {
    //           CloseIfOutside(path);
    //       }));
    //   ...
    //   app.RemovePressObserver(id.Value());
    using PressObserver = Delegate<void(const PointerEvent&, Span<const SharedPtr<Element>>)>;
    Result<uint64> AddPressObserver(PressObserver&& observer) noexcept;
    void RemovePressObserver(uint64 id) noexcept;

    // 입력 전처리기다(Docs/Design/UiToolkit 44.2절·48.4절 — UE
    // FSlateApplication::RegisterInputPreProcessor). RoutePointer(Within)·RouteKey(Within)가
    // 끌기·hover·명령·포커스 경로보다 먼저 key의 구간 순서, 구간 안에서는 위치 순서로 부르고(빈
    // 칸은 건너뜀), 하나라도 true를 돌려주면 그 사건을 소비한다(라우팅은 처리됨을 돌려주고 아무
    // 상태도 바꾸지 않는다). 키는 누름·뗌만 보고 Text 사건과 IME 기록은 보지 않는다(UE
    // IInputProcessor에 문자 처리기가 없다 — 입력란 글자를 가로채지 못한다).
    //   - 알림 중 붙이기는 번호를 바로 돌려주고 순회가 끝난 뒤 넣는다(이 사건에는 불리지 않는다).
    //     그 전에 떼면 넣지 않는다. 그때 넣지 못하면(메모리) 오류를 로그로 남기고 다음 사건
    //     앞에서 다시 넣는다.
    //   - 알림 중 떼기는 그 사건부터 부르지 않는다. 알림 중 다시 들어온 라우팅은 전처리기를
    //     부르지 않는다.
    //   - 같은 delegate 함수를 두 번 붙이면 서로 다른 두 처리기다(번호로 뗀다 — 20.12절).
    // 오류: 빈 delegate·Game 밖 구간·InputPreprocessorPriorityLimit 이상인 위치
    // InvalidArgument(알림 중 붙이기도 바로 거절), 할당 실패. 넣지 못한 미룬 등록이 남아 있으면 새
    // 등록은 그 뒤에 넣는다 (등록 순서 유지). 번호는 Application이 사는 동안 유효하고, 없는 번호를
    // 떼면 아무 일도 없다.
    //
    // 사용 예(요소 고르기 — 에디터 구간에서 누름을 삼키고 맞은 요소를 고른다):
    //   auto id = app.AddInputPreprocessor(
    //       Application::InputPreprocessor::CreateLambda(
    //           [&app, this](const InputPreview& input) noexcept {
    //               if (!input.pointer || input.pointer->type != PointerEventType::Down) {
    //                   return false;
    //               }
    //               Pick(app.HitTest(input.pointer->position));
    //               return true;
    //           }),
    //       {.stage = InputPreprocessorStage::Editor});
    //   ...
    //   app.RemoveInputPreprocessor(id.Value());
    using InputPreprocessor = Delegate<bool(const InputPreview&)>;
    Result<uint64> AddInputPreprocessor(InputPreprocessor&& preprocessor,
                                        InputPreprocessorKey key = {}) noexcept;
    void RemoveInputPreprocessor(uint64 id) noexcept;

    // 진단 강조다(Docs/Design/UiToolkit 44.3절 — UE 반사기 VisualizePickAsRectangles). target의 창
    // geometry에 테두리 한 겹(DebugHighlightThickness, 테마 Select 색)을 내용 위에 그린다(입력
    // 없음). target을 anchor로 한 닫히지 않는 팝업 층이고, 그리기 전에 target이 사라졌거나 루트
    // 아래가 아니면 지운다. 같은 target이면 아무 일도 없고, 빈 target은 지우기다. 오류: target이 이
    // 앱 루트 아래가 아님 NotFound, 팝업 붙이기·할당 오류(강조 없음).
    //
    // 사용 예:
    //   (void)app.SetDebugHighlight(WeakPtr<Element>(picked));
    //   ...
    //   app.ClearDebugHighlight();
    Result<void> SetDebugHighlight(const WeakPtr<Element>& target) noexcept;
    void ClearDebugHighlight() noexcept;
    // 강조 중인 요소다(없거나 사라졌으면 빈 포인터).
    SharedPtr<Element> DebugHighlightTarget() const noexcept;

    // 창 포커스 상실 등으로 포인터 입력이 중단되면 모든 capture를 해제한다.
    void CancelAllPointers() noexcept;

    void CancelPointers(PointerSource source) noexcept;

    // 드래그 중에는 캡처한 위젯에, 평소에는 포인터 아래 위젯에 커서를 묻는다.
    // 플랫폼 창의 제목 표시줄 히트 검사에 연결한다. 버튼 등 포커스 가능한 자식은 드래그 영역에서
    // 제외한다.
    input::WindowRegion QueryWindowRegion(Vec2 position) const noexcept;
    // 마지막 그리기의 영역 지도를 만든다(Docs/Design/UiToolkit 19.2절 — 창 backend가 OS 영역
    // 질의에서 UI 트리 대신 읽는다). 점마다 QueryWindowRegion과 같은 답을 낸다: hit 후보를 위에서
    // 보고, Client가 아닌 영역과 그 뒤 영역과 겹치는 Client 구멍을 앞에서부터 담는다. Popup 항목은
    // 팝업 층 아래 hit 판정되는 항목이고, 팝업이 있으면 popupOpen이다. 사각형은 창 좌표(= client
    // 픽셀)로 구멍·Popup은 바깥으로, 영역은 안으로 반올림한다. 넘치면 Caption과 구멍을 빼고 버튼·
    // 시스템 메뉴·Popup만 남긴다(끌기 대신 Client — 보수적). 그리기 전(hit grid 없음)이면 빈
    // 지도다.
    //
    // 사용 예(호스트, 그리기마다):
    //   input::WindowRegionMap map;
    //   app.BuildWindowRegionMap(map);
    //   if (!map.SameAs(published)) { window->PublishRegionMap(map); published = map; }
    void BuildWindowRegionMap(input::WindowRegionMap& map,
                              WindowRegionMapStats* stats = nullptr) const noexcept;
    input::MouseCursor QueryMouseCursor(Vec2 position, uint32 userId = 0) const noexcept;

    // 창 입력이 끊어지면 모든 사용자의 포인터 캡처와 키보드 포커스를 해제한다.
    void ResetInput() noexcept;
    // 재사용될 행의 포커스와 포인터 캡처를 이전 데이터가 아직 연결된 상태에서 해제한다. 초점 바뀜·
    // capture 정리 콜백 안(재진입)에서 부르면 그 순간 subtree 안에 있던 초점·capture 항목을 골라
    // 두고 바깥 정리가 끝날 때 놓는다(RF1 — 버리지 않는다, Docs/Design/UiToolkit 6.1절). 그 사이
    // 다른 대상으로 바뀐 항목은 놓지 않는다. 재진입이면 OnFocusLost·OnPointerCaptureLost가 이
    // 함수가 돌아간 뒤(호출자가 행을 떼거나 다른 항목으로 다시 묶은 뒤)에 오므로, 놓기 콜백에서
    // 값을 확정하는 요소는 묶인 항목을 포인터가 아닌 키로 다시 찾아야 한다(PropertyGrid 값 칸처럼).
    void ReleaseInputForSubtree(const Element& subtree) noexcept;
    // subtree를 모든 사용자의 올림 경로에서 빼고 OnMouseLeave를 잎부터 보낸다. 목록이 반납한 행을
    // 다른 항목에 다시 쓰기 전에 부른다 — 부르지 않으면 포인터가 없는 자리의 행이 다음 합성
    // 이동까지 올린 모습으로 남는다. 포인터 밑의 새 요소는 다음 SynthesizePointerMoves가 찾는다.
    void ReleaseHoverForSubtree(const Element& subtree) noexcept;

    // hit된 Element에서 루트 방향으로 전달한다. 경로 할당에 실패하면 이벤트를 전달하지 않는다.
    Result<bool> RoutePointer(const PointerEvent& event) noexcept;
    Result<bool> RoutePointerWithin(const PointerEvent& event,
                                    const SharedPtr<Element>& scope) noexcept;
    // 커서가 가만히 있어도 UI가 바뀌어 커서 아래 요소가 달라졌으면, 사용자마다 마지막 실제 마우스
    // 자리에 합성 이동을 보낸다(UE FSlateUser::SynthesizeCursorMoveIfNeeded — Docs/Design/UiToolkit
    // 20.14절). hit grid 판이나 범위 루트의 그리기 판이 그 자리의 hover를 구한 뒤 바뀐 사용자에게만
    // 보낸다. 합성 이동은
    // 전처리기·끌기 감지를 거치지 않고 captor에 가지 않는다. hover·툴팁·Move bubble은 실제 이동과
    // 같다. 끌어 놓기 중인 사용자와 잠근 capture는 건너뛴다. 하나라도 보냈으면 true다. 경로를 만들
    // 메모리가 모자라면 그 오류를 돌려준다.
    //
    // 사용 예(호스트 루프 — 입력 묶음 뒤, 배치 전):
    //   app.BeginFrame();
    //   adapter.RouteBatch(events, consumed, dropped);
    //   auto synthesized = app.SynthesizePointerMoves();
    //   app.PrepareLayout(root, scale);
    Result<bool> SynthesizePointerMoves() noexcept;

    // 끌어 놓기(Docs/Design/UiToolkit 29.3절). 한 사용자에 끌기 하나다. 끌기는 누름 reply의
    // detectDrag → 문턱을 넘는 이동 → OnDragDetected reply의 beginDrag로 시작하고, 시작한 버튼의
    // 놓음(놓기)·Escape·입력 끊김·루트 교체로 끝난다.
    bool IsDragging(uint32 user) const noexcept;
    // 그 사용자의 끌기 연산이다(없으면 null — 시험·진단). 돌려준 포인터는 끌기가 끝나면 쓰지
    // 않는다.
    DragOperation* ActiveDrag(uint32 user) const noexcept;
    // 그 사용자의 끌기를 취소한다(경로 Leave → OnDropped(Cancelled) → 장식 떼기). 끌기가 없으면
    // 아무것도 하지 않는다. 콜백 안에서 불러도 된다(두 번 끝나지 않는다).
    void CancelDrag(uint32 user) noexcept;

    // 끄는 동안 받을 수 있으면 후보로 표시할 요소를 등록한다(Docs/Design/UiToolkit 36장 — UE
    // SDropTarget). 약한 참조라 요소의 수명을 늘리지 않고, 사라진 요소는 다음 갱신에서 빠진다. 같은
    // 요소를 다시 등록하면 아무것도 하지 않는다(O(1) — 36.4절). 끄는 세션(내부·외부 끌기)이
    // 있으면 그 요소만 바로 판정해 OnDropHintChanged를 부른다. 요소가 비면 InvalidArgument,
    // 할당 실패는 OutOfMemory다. 후보 통지 안에서 불러도 된다.
    //
    // 사용 예(요소가 Application에 붙을 때):
    //   if (Application* app = Application::Find(*this)) {
    //       (void)app->RegisterDragCandidate(self);
    //   }
    Result<void> RegisterDragCandidate(const SharedPtr<Element>& element) noexcept;
    // 등록을 뗀다(등록되지 않았으면 아무것도 하지 않는다). 표시 중이던 후보면 등록을 다 뗀 뒤
    // OnDropHintChanged(None)를 부른다(통지 안에서 다시 등록·해제해도 된다). 요소 소멸자에서
    // 불러도 된다.
    void UnregisterDragCandidate(const Element& element) noexcept;
    // 대상의 수락 조건(데이터)이 바뀌었을 때 부른다. 보이기·활성·트리 바뀜은 자동이다(36.10절 DT2 —
    // 다음 배치에서 다시 판정한다). 끄는 세션도 표시 중인 후보도 없으면 아무것도 하지 않는다. 통지
    // 안에서 부르면 그 갱신이 끝난 뒤 다시 돈다.
    void RefreshDragCandidates() noexcept;
    // 앱 수준 드롭 표시 켬·끔이다(36.10절 — 기본 켬). 끄면 모든 등록 후보가 None을 받는다. 라우팅·
    // 놓기는 그대로다.
    void SetDropHintsEnabled(bool enabled) noexcept;
    bool DropHintsEnabled() const noexcept;

    // 외부(OS) 끌기다(Docs/Design/UiToolkit 36.10절 DT3 — UE FExternalDragOperation). 창 호스트가
    // OS 끌기 단계를 보낸다. 내부 끌기와 같은 경로 Enter·Leave·Over bubble·Drop bubble·드롭 표시를
    // 쓰고, capture·hover·장식은 건드리지 않는다. 사용자 끌기(IsDragging·ActiveDrag·CancelDrag)에
    // 들지 않는다. Begin·Update는 받아들임(마지막 OnDragOver 응답이 Accept)이고, Drop은 OnDrop이
    // 처리했는지다. 세션이 없으면 Update·Drop은 거짓, Leave는 아무것도 하지 않는다. 앞 세션이
    // 끝나지 않았는데 Begin이 오면 앞 세션을 취소하고(경고) 새로 시작한다. 연산이 비면
    // InvalidArgument, 상태 할당 실패는 그 오류다.
    //
    // 사용 예(창 호스트):
    //   auto accepted = app.BeginExternalDrag(osFiles, point);   // OS DragEnter
    //   bool over = app.UpdateExternalDrag(point);                // OS DragOver
    //   osFiles->SetPaths(paths); bool handled = app.DropExternalDrag(point);   // OS Drop
    Result<bool> BeginExternalDrag(SharedPtr<DragOperation> operation, Vec2 position) noexcept;
    bool UpdateExternalDrag(Vec2 position) noexcept;
    void LeaveExternalDrag() noexcept;
    bool DropExternalDrag(Vec2 position) noexcept;
    bool IsExternalDragging() const noexcept;

private:
    // 마감을 이 시계로 옮긴다.
    friend class UiTimer;
    // resolver revision이 바뀌었으면 테마 revision을 올려 캐시를 다시 만든다.
    void SyncVectorRevision() noexcept;
    // 테마 revision을 올리고 캐시와 호스트 서비스(보관 표면이 찾는 창 테마 — 45.7절 SH-F1)에
    // 넣는다.
    void ThemeChanged() noexcept;
    // focus_의 index부터 끝까지 초점 요소를 쥔 채 run을 부른다. 할당하지 않게 요소마다 한 단계씩
    // 들어간다(깊이는 초점을 가진 사용자 수다).
    void RunHoldingFocusFrom(const Delegate<void()>& run, usize index) noexcept;
    // 초점 요소에 먼저 묻고, 맡는 요소가 없으면 서비스에 기록을 준다.
    void DispatchTextInput(TextInputService& service, uint32 record) noexcept;

    struct Focus {
        uint32 userId;
        WeakPtr<Element> target;
        FocusCause cause;
        // 이 항목이 대상의 초점 외곽선을 켰는지다.
        bool outline;
        // 외곽선을 켤 초점이지만 보유자가 비활성이라 잠시 끈 상태다(20.5절 — 다시 활성이 되면
        // 켠다). 이때 outline은 false다.
        bool outlineSuspended = false;
        // 보유자가 비활성인 것을 알렸는지다(Element::OnFocusHolderEnabledChanged — 20.5절).
        bool holderDisabled = false;
    };

    struct Capture {
        PointerSource source;
        uint32 userId;
        uint32 pointerId;
        input::MouseButton button;
        WeakPtr<Element> target;
        Vec2 pressPosition;
        bool allowTouchPan;
        // 끄는 동안의 커서 잠금이다(23.5절): 잠금 자리, 서비스 없을 때 이동량을 잴 직전 위치, 풀 때
        // 커서를 둘 자리, 잠근 서비스(풀 때 같은 서비스로 — 실패했으면 비어 있다).
        bool cursorLocked = false;
        Vec2 lockPosition{};
        Vec2 lastPosition{};
        Optional<Vec2> releaseAt{};
        SharedPtr<CursorService> cursor{};
    };
    // 미룬 초점·capture 놓기다(그 순간의 대상 — 다른 대상으로 바뀌었으면 놓지 않는다).
    struct DeferredFocusRelease {
        uint32 userId;
        WeakPtr<Element> target;
    };
    struct DeferredCaptureRelease {
        PointerSource source;
        uint32 userId;
        uint32 pointerId;
        WeakPtr<Element> target;
    };

    // 그 포인터의 capture가 target이면 커서를 잠근다(23.5절). 이미 잠갔으면 아무것도 하지 않는다.
    void LockCaptureCursor(const PointerEvent& event, const SharedPtr<Element>& target) noexcept;
    // capture가 풀릴 때 커서를 둘 자리를 기억한다(target의 capture일 때만).
    void StoreCursorRelease(const PointerEvent& event, const SharedPtr<Element>& target,
                            Vec2 at) noexcept;

    Result<bool> NavigateInternal(uint32 user, FocusDirection direction,
                                  const SharedPtr<Element>& scope, bool wrap,
                                  FocusCause cause) noexcept;
    // 스크롤하는 조상마다 target이 보이게 한다. 하나라도 옮기기로 했으면 참이다. 스크롤은 다음
    // 배치에서 일어난다. target이 비어 있으면 거짓이다.
    bool RevealInAncestors(const SharedPtr<Element>& target) noexcept;
    // 원인과 경로의 OnQueryShowFocus로 외곽선을 정한다(UE SetUserFocus 3097–3110행).
    bool ResolveFocusOutline(const Element& target, FocusCause cause) const noexcept;
    bool IsFocusablePath(const Element* element) const noexcept;
    // 초점을 쥐고 있을 수 있는 경로다(보이기·scope만 — 비활성이 된 보유자도 쥔다, 20.5절).
    bool IsFocusHeldPath(const Element* element) const noexcept;
    // 지금 쓸 수 있는 창 키 대상이다(SetWindowKeyTarget). 없으면 빈 포인터다.
    SharedPtr<Element> ActiveWindowKeyTarget() const noexcept;
    // 요소 초점이 없는 사용자의 navigation 키다(20.7절 창 단계): Tab은 첫 대상, Shift+Tab은 마지막
    // 대상으로 가고 방향키는 출발 기하가 없어 옮기지 않는다. 옮기지 못해도 처리된 것이다.
    Result<bool> NavigateFromWindow(uint32 userId, FocusDirection direction) noexcept;
    // 요소 초점이 없는 사용자에게 창 초점을 준다(빈 곳 누름 — 이미 있으면 아무 일도 없다).
    void GrantWindowFocus(uint32 userId) noexcept;
    // 사용자의 창 초점을 끈다(없으면 아무 일도 없다).
    void ClearWindowFocus(uint32 userId) noexcept;
    // 보유자의 활성 변화를 반영한다: 비활성이 되면 외곽선을 잠시 끄고 알리며, 다시 활성이 되면
    // 외곽선을 켜고 알린다(Element::OnFocusHolderEnabledChanged — 20.5절).
    void SyncDisabledHolder(Focus& focus, Element& target) noexcept;

    Result<void> BuildPath(Element* target, const SharedPtr<Element>& root,
                           Array<SharedPtr<Element>>& path) const noexcept;

    Result<void> CollectFocusTargets(const SharedPtr<Element>& element,
                                     Array<SharedPtr<Element>>& targets) const noexcept;

    void ClearAllFocus() noexcept;

    void ReleaseInactiveTargets(const Element* releasing = nullptr) noexcept;
    // 재진입 중 미룬 놓기를 처리한다(바깥 정리가 끝난 곳마다 부른다 — 처리 중 새로 미룬 것도).
    void DrainDeferredReleases() noexcept;

    void ReleaseCapture(PointerSource source, uint32 userId, uint32 pointerId) noexcept;

    Result<void> SetCapture(const PointerEvent& event, const SharedPtr<Element>& target,
                            bool allowTouchPan) noexcept;

    friend class MenuAnchor;

    // 끌기 감지 상태다(누름 reply의 detectDrag — 29.3절).
    struct DragDetect {
        PointerSource source;
        uint32 user;
        uint32 pointer;
        input::MouseButton button;
        WeakPtr<Element> target;
        Vec2 pressPosition;
    };
    // 사용자의 끌기다. path는 안쪽부터(경로[0]이 맞은 요소)다.
    struct DragState {
        PointerSource source;
        uint32 user;
        uint32 pointer;
        input::MouseButton button;
        SharedPtr<DragOperation> operation;
        Array<WeakPtr<Element>> path;
        // 장식 층이다(없으면 장식 없음).
        SharedPtr<Element> layer;
        Vec2 position;
        DragOverReply over;
        // 끌기마다 다른 번호다(콜백이 이 끌기를 끝냈는지 — 다른 사용자의 끌기와 섞이지 않게).
        uint64 id;
        // RoutePointerWithin의 scope 안에서 시작했으면 그 scope다(경로·hover를 그 안에서 구한다).
        WeakPtr<Element> scope;
        bool scoped;
        // 마지막 Over bubble에서 응답한 요소다(드롭 표시 활성·거부 — 36.10절).
        WeakPtr<Element> overTarget{};
        // 외부(OS) 끌기다(36.10절 DT3).
        bool external = false;
    };
    usize FindDrag(PointerSource source, uint32 user, uint32 pointer) const noexcept;
    usize FindUserDrag(uint32 user) const noexcept;
    // 그 포인터의 감지를 지운다(button이 있으면 그 버튼의 감지만).
    void ClearDragDetect(PointerSource source, uint32 user, uint32 pointer,
                         Optional<input::MouseButton> button = {}) noexcept;
    // 처리한 누름 reply의 detectDrag를 기록한다.
    void RecordDragDetect(const PointerEvent& event, const SharedPtr<Element>& target) noexcept;
    // 이동이 감지 문턱을 넘었으면 감지 요소의 OnDragDetected를 부르고, 끌기를 시작했으면 true다.
    // root는 라우팅 뿌리(scope가 있으면 scope)다.
    Result<bool> DetectDrag(const PointerEvent& event, const SharedPtr<Element>& root) noexcept;
    Result<void> BeginDrag(const PointerEvent& event, SharedPtr<DragOperation>&& operation,
                           const SharedPtr<Element>& root) noexcept;
    // 시작하지 못한 연산을 버린다(경고 로그와 OnDropped(Cancelled) — 소스가 되돌리게).
    static void DiscardDrag(SharedPtr<DragOperation>&& operation, StringView reason) noexcept;
    // 그 끌기의 라우팅 뿌리다(scope가 사라졌으면 null).
    SharedPtr<Element> DragRoot(const DragState& drag) const noexcept;
    // 그 끌기가 아직 살아 있는지다(번호까지 같은지).
    bool IsActiveDrag(PointerSource source, uint32 user, uint32 pointer, uint64 id) const noexcept;
    // 끄는 포인터의 이동·시작 버튼 놓음·취소다.
    Result<bool> RouteDragPointer(const PointerEvent& event) noexcept;
    // 끄는 포인터의 사건인지다(이동·취소·시작 버튼의 놓음 — 다른 버튼은 평소 라우팅).
    bool IsDragPointerEvent(const PointerEvent& event) const noexcept;
    // 위치로 끌기 경로를 갱신하고(Leave·Enter) Over를 bubble한다. 콜백이 끌기를 끝내면 멈춘다.
    void UpdateDragPath(PointerSource source, uint32 user, uint32 pointer, Vec2 position) noexcept;
    // 끌기를 끝낸다(놓기면 event가 있고 OnDrop을 bubble한다). restoreHover면 끝난 위치에서 hover를
    // 다시 구한다(입력 끊김 취소는 hover도 함께 지우므로 거짓).
    // 끝난 결과(Dropped·NotHandled·Cancelled)를 돌려준다.
    DragEndReason EndDrag(usize index, DragEndReason reason, const PointerEvent* event,
                          bool restoreHover) noexcept;
    // source가 있으면 그 입력 종류의 끌기·감지만, 없으면 모두 취소한다.
    void CancelDrags(Optional<PointerSource> source) noexcept;
    // 수정키가 바뀌면 지금 위치로 Over·커서를 다시 평가한다.
    void RefreshDragOver(uint32 user) noexcept;
    // 장식 층이 트리에서 떨어진 끌기를 취소한다(프레임마다).
    void AdvanceDrags() noexcept;
    DragEvent MakeDragEvent(const DragState& drag, const PointerEvent& pointer) const noexcept;
    Result<void> AttachDragDecorator(PointerSource source, uint32 user, uint32 pointer) noexcept;
    // 루트에 팝업 호스트가 없으면 투명 Overlay로 감싸 popup을 붙인다(툴팁·끌기 장식 공용).
    Result<void> WrapRootForPopup(const PopupRequest& popup) noexcept;
    // 감싼 호스트에 원래 루트만 남았으면 감싸기를 푼다.
    void ReleaseIdleRootHost() noexcept;
    struct DragCandidate {
        WeakPtr<Element> element;
        // 등록한 요소의 주소다(자리 찾기 키 — 요소가 사라져도 남아 다음 갱신에서 빠진다).
        const Element* address = nullptr;
        DropHintState hint = DropHintState::None;
    };
    // 끄는 세션(내부·외부 끌기)이 있는지다.
    bool HasDragSession() const noexcept;
    // 후보 하나를 판정해 표시 상태가 바뀌었으면 통지한다(바뀌었으면 참).
    bool EvaluateDragCandidate(usize index) noexcept;
    // 그 요소가 등록 후보면 판정한다(Over 응답 대상이 바뀔 때 — 갱신 중이면 다시 돌게만 한다).
    void EvaluateDragCandidateAt(const Element* element) noexcept;
    // 외부 끌기 자리다(없으면 drags_.Size()).
    usize FindExternalDrag() const noexcept;
    // 외부 끌기의 받아들임이다(그 번호의 끌기가 살아 있고 마지막 Over가 Accept).
    bool ExternalDragAccepted(uint64 id) const noexcept;
    // 입력 경로 revision이 바뀌었으면(36.10절 DT2) 후보를 다시 판정하고 끌기 경로 재판정을
    // 예약한다.
    void SyncDropInputPath() noexcept;
    // hit grid를 새로 만든 뒤 예약된 끌기 경로를 지금 위치로 다시 구한다.
    void RefreshStaleDragPaths() noexcept;
    // 후보를 뗀다(마지막 후보를 그 자리로 옮긴다 — 순서는 의미 없다).
    void RemoveDragCandidateAt(usize index) noexcept;
    Array<DragCandidate> dragCandidates_;
    // 요소 주소 → dragCandidates_ 자리다(중복 검사·해제 O(1) — 36.4절).
    HashMap<usize, usize> dragCandidateIndex_;
    // 표시 상태가 None이 아닌 후보 수다.
    usize visibleDragCandidates_ = 0;
    bool dropHintsEnabled_ = true;
    // 마지막으로 본 입력 경로 revision과 경로 재판정 예약이다(DT2).
    uint64 seenInputPathRevision_ = 0;
    bool dragPathsStale_ = false;
    bool refreshingDragCandidates_ = false;
    bool dragCandidatesDirty_ = false;
    Array<DragDetect> dragDetects_;
    Array<DragState> drags_;
    // 다음 끌기 번호다.
    uint64 nextDragId_ = 1;

    SharedPtr<Application*> context_;
    Allocator& allocator_;
    ThemeColors theme_{};
    ColorRef foreground_ = ColorRef::Specified({1, 1, 1, 1});
    // SetTheme마다 늘린다(지역 캐시가 같은 주소의 테마 값이 바뀐 것을 알게 한다).
    uint64 themeRevision_ = 0;
    VectorImageResolver* vectorImages_ = nullptr;
    // 마지막으로 본 resolver revision이다.
    uint64 vectorRevision_ = 0;
    CacheRoot cache_;
    HitGrid hitGrid_;
    SharedPtr<Element> root_;
    // 영역 지도가 넘쳤다는 경고를 한 번만 남겼는지다.
    mutable bool regionMapOverflowLogged_ = false;
    bool runningTimers_ = false;
    void AdvanceTimers() noexcept;
    // 이 트리에 붙은 owner의 타이머를 이어받는다.
    void AdoptTimers(const Element& owner) noexcept;
    // 돌리던 타이머를 놓는다. owner가 다른 트리에 붙으면 거기서 이어진다.
    void ReleaseTimers() noexcept;
    // 다음 툴팁 마감(열기 지연·떠남 지연)까지 남은 초다. 페이드 중이면 0이다.
    double SecondsUntilNextToolTip() const noexcept;
    // 포인터 하나의 hover 경로다(잎부터 — 20.18절). 마우스는 사용자마다 하나이고 pointerId를 보지
    // 않는다. 요소는 사용자마다 첫 포인터가 들어올 때와 마지막 포인터가 나갈 때만 통지를 받는다.
    struct HoverItem {
        WeakPtr<Element> element;
        // 이 사용자의 들어옴을 받은 요소다. 받지 않은 요소에는 나감도 보내지 않는다. 같은 사용자의
        // 다른 포인터가 이어받으면 그 포인터의 항목으로 옮긴다.
        bool entered = false;
    };
    struct Hover {
        PointerSource source;
        uint32 user;
        uint32 pointerId;
        Array<HoverItem> path;

        bool Is(PointerSource otherSource, uint32 otherUser, uint32 otherPointer) const noexcept {
            return source == otherSource && user == otherUser &&
                   (source == PointerSource::Mouse || pointerId == otherPointer);
        }
    };
    // 그 포인터의 경로를 hit까지로 바꾸고 달라진 요소에 알린다. 빈 hit는 지운다. 오류: 할당 실패,
    // scope 밖 hit NotFound.
    Result<void> UpdateHover(PointerSource source, uint32 user, uint32 pointerId, Element* hit,
                             const SharedPtr<Element>& scope) noexcept;
    // 닿은 손가락의 누름 처리기가 끝난 뒤 누른 경로(잎부터)에 들어옴을 보낸다(20.18절). 처리기가
    // 뗀 요소는 건너뛴다. 조상이 누름을 capture했어도 경로 전부가 받는다.
    Result<void> EnterTouchHover(const PointerEvent& event, Span<const SharedPtr<Element>> path,
                                 const SharedPtr<Element>& scope) noexcept;
    // hover_[index]를 빼고 나감을 알린다.
    void ReleaseHover(usize index) noexcept;
    // 모든 손가락의 hover를 지운다(터치 입력이 끊겼을 때).
    void ReleaseTouchHover() noexcept;
    // 포인터 하나의 경로에서 빠진 항목의 나감을 알린다. 그 사용자의 다른 포인터가 아직 위에 있으면
    // 알리지 않고 그 포인터에 넘긴다.
    void LeaveHoverItem(const HoverItem& item, uint32 user) noexcept;
    // 초점이 든 경로다(잎부터 루트까지). 보유자를 떼거나 없앤 뒤에도 남은 조상에게 나감을 알리려고
    // 초점과 따로 적어 둔다.
    struct FocusPath {
        uint32 user;
        Array<WeakPtr<Element>> path;
    };
    // holder의 경로를 path에 만들고 user의 기록 자리를 잡는다. 이것이 성공하면 SwitchFocusPath는
    // 실패하지 않는다. 오류: 루트 밖 NotFound, 할당 실패.
    Result<void> BuildFocusPath(uint32 user, Element& holder,
                                Array<WeakPtr<Element>>& path) noexcept;
    // user의 초점 경로를 next로 바꾸고 두 경로에 알린다(Element::OnFocusWithinChanged — 공통 조상은
    // 빼고, 나감 먼저). 빈 next는 초점을 비운 것이다. focusChanging_ 안에서 부른다.
    void SwitchFocusPath(uint32 user, Array<WeakPtr<Element>>&& next) noexcept;
    // 초점을 쥔 채 트리에서 옮겨진 holder의 경로를 다시 맞춘다. focusChanging_ 안에서 부른다.
    void SyncFocusPath(uint32 user, Element& holder) noexcept;
    // capture를 잡은 순간 그 포인터의 hover 경로를 captor 경로로 줄인다 — captor의 자손 등 captor
    // 조상이 아닌 요소가 나감을 받는다(UE ProcessReply의 capture 설정, SlateApplication.cpp
    // 3497–3535행).
    Result<void> NarrowHoverToCaptor(const PointerEvent& event, const Element& captor,
                                     const SharedPtr<Element>& scope) noexcept;
    // 합성 이동을 위해 기억하는 사용자별 마지막 실제 마우스 사건이다(20.14절). gridRevision·
    // paintRevision은 그 자리의 hover를 마지막으로 구한 hit grid 판과 범위 루트 그리기 판이고,
    // stale이면 아직 구하지 않았다(전처리기가 삼킴·경로로 보내기 전에 끝남).
    struct PointerMemory {
        uint32 user;
        uint32 pointerId;
        Vec2 position;
        WeakPtr<Element> scope;
        bool scoped;
        uint64 gridRevision;
        uint64 paintRevision;
        bool stale;
    };
    // 실제 마우스 사건을 "다시 구함"으로 기억에 적는다(취소는 지운다). hover를 구하면
    // ResolvePointer가 판을 적는다.
    Result<void> RememberPointer(const PointerEvent& event,
                                 const SharedPtr<Element>& scope) noexcept;
    // 그 사용자의 기억에 지금 hit grid 판과 범위 루트 그리기 판을 적는다.
    void ResolvePointer(uint32 user) noexcept;
    // 기억의 범위 루트(없으면 Application 루트) 그리기 판이다. 루트가 없으면 0이다.
    uint64 PointerPaintRevision(const PointerMemory& memory) const noexcept;
    bool HasPendingPointerSynthesis() const noexcept;
    Result<bool> RoutePointerImpl(const PointerEvent& event, const SharedPtr<Element>& scope,
                                  bool synthetic) noexcept;
    struct ToolTipState {
        uint32 user;
        WeakPtr<Element> owner;
        SharedPtr<Element> layer;
        Vec2 point;
        double due;
        double opened;
        double leaveDue;
        uint64 revision;
        bool attempted;
        // 키보드·게임패드 초점으로 연 툴팁이다(소유자 아래에 놓고, 포인터 이동으로 닫지 않는다).
        bool keyboard;
        // ShowToolTipAt으로 연 툴팁이다(owner는 붙인 자리의 루트 — 소유자 확인을 하지 않고, point와
        // 다른 자리로 움직이면 닫는다).
        bool placed = false;
    };
    // 키보드·게임패드로 초점을 옮긴 요소에 툴팁이 있으면 예약하고, 초점이 떠난 키보드 툴팁은
    // 닫는다.
    void ObserveFocusToolTip(uint32 user, const SharedPtr<Element>& target,
                             FocusCause cause) noexcept;
    SharedPtr<Element> FindToolTipOwner(const SharedPtr<Element>& focus) const noexcept;
    void ObserveToolTip(const PointerEvent& event, Element* hit,
                        const SharedPtr<Element>& scope) noexcept;
    void AdvanceToolTips() noexcept;
    Result<void> AttachToolTip(const PopupRequest& popup) noexcept;
    WeakPtr<Element> toolTipHost_;
    // host 서비스 묶음이다(20.2절 — 처음 필요할 때 만든다).
    SharedPtr<UiHostServices> host_;
    struct Attachment {
        const void* key = nullptr;
        SharedPtr<ApplicationAttachment> value;
    };
    // 부착 자료다(더한 순서 — Shutdown·소멸 때 OnShutdown을 부르고 놓는다).
    Array<Attachment> attachments_;
    bool attachmentsClosed_ = false;
    void CloseAttachments() noexcept;
    UiHostServices* EnsureHostServices() noexcept;
    // 지금 루트에 묶음을 단다. 할당에 실패하면 팝업은 창 경계만 지키고 IME 글자는 Text로 온다.
    void ApplyHostServices() noexcept;
    // 시계 소스 값이다(교체 이어 붙이기 차이를 더하기 전).
    double ReadSourceClock() const noexcept;
    // 대기 계산 기준 시각이다(바깥 시각 프레임 뒤에는 그 프레임 시각).
    double WaitClock() const noexcept;
    // 암묵 시작 호스트에서 프레임이 열려 있지 않으면 연다(20.3절).
    void EnsureFrame() noexcept;
    void StartFrame(const FrameTime& time, bool external) noexcept;
    // 옛 루트가 이 묶음을 들고 있으면 뗀다.
    void DetachHostServices() noexcept;
    struct UserNavigation {
        uint32 user;
        NavigationConfig config;
    };
    // 패드 자리마다의 지난 버튼과 스틱 navigation 상태다.
    struct PadState {
        uint32 buttons = 0;
        Optional<FocusDirection> analog{};
        double analogLast = 0;
        uint32 analogRepeats = 0;
        // 스틱을 민 채 이벤트가 오지 않아도 프레임마다 반복한다(UE는 analog를 매 tick 보낸다).
        float analogPressure = 0;
        uint32 user = 0;
        WeakPtr<Element> scope;
        bool scoped = false;
    };
    // 스틱 반복을 진행한다(PrepareLayout — 20.8절).
    void AdvanceAnalogRepeats() noexcept;
    Result<bool> RouteAnalogNavigation(uint32 index) noexcept;
    PadState pads_[input::MaxGamepads]{};
    // 키 경로 본체다(키보드·패드 공용 — 초점 경로 preview·명령·OnKeyEvent·navigation 응답).
    Result<bool> RouteKeyEvent(const KeyEvent& key, const SharedPtr<Element>& scope) noexcept;
    // KeyDown의 navigation 응답을 실행한다(다음·이전은 tree 순서, 방향은 기하 — 20.7절).
    Result<bool> PerformNavigation(uint32 userId, FocusDirection direction,
                                   const SharedPtr<Element>& scope) noexcept;
    // 스타일이 바뀌었으면 테마 revision을 올리고 트리 전체 측정을 다시 하게 한다.
    void SyncStyleRevision() noexcept;
    // 문맥의 화면 언어로 이 Application의 배치 방향을 정한다(Docs/Design/Localization 9.4a절).
    // 프로세스 값(SetLocalizedLayoutDirection)에는 PrepareLayout이 배치 바로 앞에서 알린다.
    void SyncLayoutDirection(const TextContextSnapshot& context) noexcept;
    // 방향이 바뀌면 트리를 다시 배치하게 한다.
    void SetLayoutDirection(FlowDirection direction) noexcept;
    TextContextProvider* textProvider_ = nullptr;
    // layoutDirection_을 정한 문맥의 revision이다(0은 아직 없음).
    uint64 directionRevision_ = 0;
    FlowDirection layoutDirection_ = FlowDirection::LeftToRight;
    SharedPtr<StyleRegistry> styles_;
    uint64 styleRevision_ = 0;
    ClockFunction clock_;
    FrameTime frameTime_{};
    WeakPtr<NotificationList> notificationList_;
    double lastClock_ = 0;
    double clockOffset_ = 0;
    uint64 frameSerial_ = 0;
    uint64 timerFrame_ = 0;
    bool clockStarted_ = false;
    bool frameBegun_ = false;
    bool explicitFrames_ = false;
    bool externalTime_ = false;
    usize FindToolTip(uint32 user) const noexcept;
    double ToolTipTime() const noexcept;
    Array<ToolTipState> toolTips_;
    double TimerTime() const noexcept;
    double toolTipDelay_ = 0.15;
    double toolTipFade_ = 0.1;
    Array<Hover> hover_;
    uint64 hoverVersion_ = 0;
    Array<PointerMemory> pointerMemory_;
    Array<Capture> captures_;
    // 눌린 포인터 단추다(IsPointerButtonDown). 단추는 비트 묶음(1 << MouseButton)이다.
    struct PointerButtons {
        PointerSource source;
        uint32 userId;
        uint32 pointerId;
        uint32 mask;
    };
    void TrackPointerButtons(const PointerEvent& event) noexcept;
    Array<PointerButtons> pointerButtons_;
    Array<Focus> focus_;
    Array<FocusPath> focusPaths_;
    // 창 초점을 가진 사용자다(HasWindowFocus — focus_에 항목이 없는 사용자만).
    Array<uint32> windowFocus_;
    // 요소 초점이 없을 때 키를 대신 받는 요소다(SetWindowKeyTarget).
    WeakPtr<Element> windowKeyTarget_;
    struct UserModifiers {
        uint32 userId;
        uint8 mask;
    };
    struct CommandScope {
        WeakPtr<Element> element;
        SharedPtr<CommandList> list;
    };
    Array<UserModifiers> modifiers_;
    Array<CommandScope> commandScopes_;
    struct PressObserverEntry {
        uint64 id;
        PressObserver observer;
        bool removed;
    };
    // 경로로 보낸 누름을 관찰자에게 알린다. cutoff 이상 번호(누름을 보내는 동안 붙음)는 뺀다.
    void NotifyPressObservers(const PointerEvent& event, Span<const SharedPtr<Element>> path,
                              uint64 cutoff) noexcept;
    // 맞은 요소에서 창 루트까지의 누름 경로를 만든다(팝업 층은 연 요소로 건너간다).
    Result<void> BuildPressPath(const SharedPtr<Element>& hit,
                                Array<SharedPtr<Element>>& path) const noexcept;
    Array<PressObserverEntry> pressObservers_;
    // 알림 중에 붙인 관찰자다. 알림이 끝나면 pressObservers_로 옮긴다(실행 중인 delegate가
    // 옮겨지지 않게 따로 둔다).
    Array<PressObserverEntry> pendingPressObservers_;
    uint64 nextPressObserver_ = 1;
    bool notifyingPress_ = false;
    // 전처리기 칸이다. id 0은 빈 칸이다(48.4절 — 위치 번호가 칸 수를 넘으면 채운다).
    struct InputPreprocessorEntry {
        uint64 id;
        InputPreprocessorStage stage;
        InputPreprocessor preprocessor;
        bool removed;
    };
    // 알림 중에 붙인 전처리기다. 순회가 끝나면 넣는다.
    struct PendingInputPreprocessor {
        uint64 id;
        InputPreprocessorKey key;
        InputPreprocessor preprocessor;
    };
    // 사건을 전처리기들에 보인다. 하나라도 소비하면 true다(알림 중 재진입은 false).
    bool PreviewInput(const InputPreview& input) noexcept;
    // 칸 목록에 key 자리로 넣는다(UE InputPreProcessorsHelper::AddInternal). 크기를 먼저
    // 확보하므로 실패하면 목록은 그대로다.
    Result<void> InsertInputPreprocessor(uint64 id, InputPreprocessorKey key,
                                         InputPreprocessor& preprocessor) noexcept;
    // 미룬 등록을 순서대로 넣는다. 넣지 못하면 오류를 로그로 남기고 그 항목부터 남긴다.
    void FlushPendingInputPreprocessors() noexcept;
    // 구간 순서로 정렬된 칸이다(빈 칸 포함).
    Array<InputPreprocessorEntry> inputPreprocessors_;
    // 알림 중 붙인 전처리기다(실행 중인 delegate가 옮겨지지 않게 따로 둔다).
    Array<PendingInputPreprocessor> pendingInputPreprocessors_;
    uint64 nextInputPreprocessor_ = 1;
    bool previewingInput_ = false;
    // 진단 강조 층·대상이다(44.3절). 층이 없으면 강조가 없다.
    SharedPtr<Element> debugHighlightLayer_;
    WeakPtr<Element> debugHighlightTarget_;
    // 배치 전에 강조 대상을 본다(사라졌거나 루트에서 떨어졌거나 층이 닫혔으면 지운다).
    void PruneDebugHighlight() noexcept;
    // 배치 뒤·그리기 전에 대상 geometry가 앞 그리기와 다르면 층을 다시 그린다.
    void RepaintMovedDebugHighlight() noexcept;
    SharedPtr<CommandList> globalCommands_;
    struct WindowCommands {
        SharedPtr<CommandList> list;
        WeakPtr<Element> scope;
        // scope를 받은 목록이다(요소가 사라진 뒤에도 창 전체 목록이 되지 않게 한다).
        bool scoped = false;
        // 메뉴 막대의 가속키 목록이다(다른 목록이 모두 본 뒤에 받는다).
        bool accelerators = false;
    };
    Array<WindowCommands> windowCommands_;
    Result<void> StoreWindowCommands(WindowCommands&& entry) noexcept;
    // 목록이 지금 이 창의 키를 듣는지다(범위가 없거나 범위 요소가 보인다).
    bool IsListening(const WindowCommands& entry) const noexcept;
    bool ProcessWindowCommands(KeyChord chord, bool repeat) const noexcept;
    Array<UserNavigation> navigationConfigs_;
    String appStyleName_;
    Result<KeyChord> UpdateChord(uint32 userId, const input::InputEvent& event) noexcept;
    bool ProcessCommands(const Element* scope, KeyChord chord, bool repeat) const noexcept;
    uint64 focusVersion_ = 0;
    uint32 lastInputUser_ = 0;
    bool cancelling_ = false;
    bool focusChanging_ = false;
    Array<DeferredFocusRelease> deferredFocus_;
    Array<DeferredCaptureRelease> deferredCaptures_;
    // 재진입 중 들어온 대상 없는 정리(ReleaseInactiveTargets(nullptr))다.
    bool deferredSweep_ = false;
};

} // namespace rocks::ui
