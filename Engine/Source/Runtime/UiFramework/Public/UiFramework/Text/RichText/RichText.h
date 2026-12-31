#pragma once

#include <Core/Delegate.h>
#include <Core/Math/Rect.h>
#include <Localization/Text.h>
#include <UiFramework/Application/Platform.h>
#include <UiCore/Styles/TextStyle.h>
#include <UiFramework/Text/RichText/RichTextColorRange.h>
#include <UiFramework/Text/RichText/RichTextDecorator.h>
#include <UiFramework/Text/RichText/RichTextIconDecorator.h>
#include <UiFramework/Text/RichText/RichTextLink.h>
#include <UiFramework/Text/RichText/RichTextLinkDecorator.h>
#include <UiFramework/Text/RichText/RichTextStyleSet.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

class MenuAnchor;
class RichTextLinkTarget;

// 리치 텍스트다(Docs/Design/UiToolkit 27장 — UE SRichTextBlock·FRichTextLayoutMarshaller). 읽기
// 전용 컨테이너로, 자식은 글자 레이블(TextLabel), 인라인 Element, 문맥 메뉴 자리(열린 동안), 링크
// 초점 자식(끝 — 누름 판정에서 빠진다)이다(앱은 자식을 직접 더하지 않는다).
//
// 마크업(27.2절)을 그 창의 언어로 푼 글자에서 분석하고(Element::ResolveDisplayText), 태그마다 앱
// 데코레이터 → 기본 데코레이터(아이콘 → 링크) → 스타일 집합 이름 순으로 판정한다. 알 수 없는 태그는
// 범위면 내용만 바깥 스타일로, 자체 닫힘이면 아무것도 넣지 않고 경고 로그(이름마다 한 번)다. 글꼴이
// 바뀌는 곳에서만 run을 나눠 TextShaper::ShapeRuns로 셰이핑하고, 색·밑줄·취소선·바탕은 클러스터
// 장식으로 입힌다. 인라인 객체(Element·아이콘·이미지)는 U+FFFC 클러스터 자리에 놓는다 —
// 아이콘·이미지는 글자 위에 그리고, Element는 자식으로 입력을 받는다. 말줄임으로 숨은 객체는 크기
// 0·Hidden으로 놓는다(Tab에서도 빠진다). 툴팁 칸은 링크 href, 링크 밖이고 잘렸으면 전체
// 글자다(27.7·27.9절).
//
// 링크(27.7절 — <a href="…" id="…">): 보통 점선, hover·초점 실선 밑줄, 커서 Hand, href 툴팁. 왼쪽
// 누름 → 같은 링크 위 놓음(끌기 문턱 안)이면 연다. 누름은 키보드 초점을 옮기지 않는다. 링크마다
// 보이지 않는 초점 자식이 있어 Tab·Shift+Tab이 링크 사이를 돌고 Enter·Space로 연다. 열기는 클릭
// 콜백(SetOnLinkClicked)이 먼저, 처리하지 않으면 href를 UiHostServices의 LinkService로 연다. 툴팁
// 칸은 RichText가 쓴다 — 앱은 이 요소에 SetToolTipFactory를 쓰지 않는다(감싸는 요소에 단다).
//
// 선택(27.8절 — SetSelectable): 끌기·Shift·두 번(단어)·세 번(문단) 누름, Ctrl+A·C·Insert, Esc,
// 오른쪽 놓기 문맥 메뉴(Copy·Select All). 복사는 원문 구간이고 객체 자리는 alt다. 클립보드는
// SetPlatform이 준 ui::Platform 쓰기다. 켜면 이 요소가 초점을 받는다.
//
// 사용 예:
//   auto rich = SharedPtr<RichText>::TryMake(allocator, allocator, shaper);
//   (void)rich.Value()->Initialize({.font = {.size = 10}});
//   (void)rich.Value()->SetText(Loc("Help.SaveHint", "Press <Bold>Save</> <icon
//   src=\"Common/Save\"/> or <a href=\"https://example.com\">read more</>"));
//   rich.Value()->SetOnLinkClicked(RichText::LinkClickedHandler::CreateLambda(
//       [](const RichTextLink& link) noexcept { return link.Id() == "settings"; }));
class ROCKS_UIFRAMEWORK_API RichText final : public Element {
    ROCKS_UI_ELEMENT(RichText, Element)

public:
    RichText(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;
    ~RichText() noexcept override;

    // 레이블을 만들고 기본 스타일 집합(RichTextStyleSet::AddDefaults)과 아이콘 데코레이터를 단다.
    // 한 번만 부른다(AlreadyExists). 글꼴 크기가 양의 유한수가 아니면 InvalidArgument다. 셰이퍼가
    // 없으면 빈 글자만 둘 수 있다(글자가 있으면 SetText가 NotReady).
    Result<void> Initialize(const TextStyle& style) noexcept;
    // 마크업을 바꾸고 다시 만든다. 실패하면(셰이핑 등) 앞 글자를 그대로 두고 그 오류다.
    Result<void> SetText(const Text& markup) noexcept;
    const Text& GetText() const noexcept;
    // 태그를 벗긴 원문이다(인라인 객체 자리는 U+FFFC).
    StringView GetPlainText() const noexcept;
    // 원문의 at byte에 놓인 인라인 객체의 대신 글이다(AccessibleText에 들어가는 글). 객체가 없으면
    // 비어 있다. 원문에서 찾은 자리와 대신 글까지 든 글의 자리를 맞출 때 쓴다.
    Optional<StringView> ObjectAlternateAt(usize at) const noexcept;
    // 기본 글꼴과 색을 바꾸고 다시 만든다. 실패하면 앞 스타일과 화면을 유지한다.
    Result<void> SetTextStyle(const TextStyle& style) noexcept;
    // 태그 없는 글자의 run 스타일이다(Docs/Design/UiToolkit 53.9.2절 5항). 값 있는 항목이
    // TextStyle을 덮고, 태그 스타일은 이 스타일 안에 중첩된 것처럼 이것을 덮는다. 빈 글자의 줄
    // 높이는 TextStyle 글꼴이 정하므로 크기는 TextStyle에도 같은 값을 준다. 바꾼 뒤 Refresh를
    // 부른다.
    //
    // 사용 예(태그 없는 글자를 굵은 기울임·밑줄로):
    //   rich.SetBaseRun({.typeface = Typeface::Bold, .italic = true, .underline = true});
    //   (void)rich.Refresh();
    void SetBaseRun(const RichTextRunStyle& style) noexcept;
    // 스타일 집합이다. 바꾼 뒤 Refresh를 부른다.
    RichTextStyleSet& Styles() noexcept;
    // 앱 데코레이터를 더한다(기본 데코레이터보다 먼저 본다 — 등록 순서). 다음 Refresh부터 쓴다.
    Result<void> AddDecorator(const SharedPtr<RichTextDecorator>& decorator) noexcept;
    void ClearDecorators() noexcept;
    // 마크업을 다시 분석·셰이핑한다(로캘·스타일·데코레이터가 바뀌었을 때).
    Result<void> Refresh() noexcept;
    Result<void>
    SetLayoutOptions(float wrapWidth, text::TextAlignment alignment, bool autoWrap,
                     text::TextWrapPolicy policy = text::TextWrapPolicy::WordOrCluster) noexcept;
    // 넘침 정책이다(TextLabel 규칙 — 표지 "…"는 기본 글꼴로 셰이핑한다). 레이블이 없거나 Clip이
    // 아닌데 셰이퍼가 없으면 NotReady다.
    Result<void> SetOverflow(TextOverflow overflow) noexcept;
    TextLabel* Label() const noexcept;
    // 앞에서부터 count개 클러스터만 보인다(TextLabel::SetRevealedClusters 규칙 — 비면 모두, 크기와
    // 줄은 그대로, SetText는 수를 바꾸지 않는다). 인라인 객체도 클러스터 하나다. 아직 드러나지 않은
    // 인라인 Element는 Hidden이고(그리지도 누르지도 않고 Tab에서 빠진다), 링크는 드러난 글자만
    // 누를 수 있다(한 글자도 없으면 Tab에서 빠진다). 접근성 글자는 처음부터 전체다. Initialize
    // 전이면 NotReady다.
    //
    // 사용 예(새 대사를 처음부터):
    //   (void)rich.SetRevealedClusters(0);
    //   (void)rich.SetText(line);
    //   ...                       // 시간이 흐를 때마다 수를 늘린다
    //   (void)rich.SetRevealedClusters(shown);
    Result<void> SetRevealedClusters(Optional<usize> count) noexcept;
    Optional<usize> RevealedClusters() const noexcept;
    // 지금 글자의 클러스터 수다(다 드러났는지 볼 때). 글자·언어·데코레이터가 바뀌면 달라진다.
    // 글꼴을 기다리는 동안(IsTextPending)에는 0이다.
    usize ClusterCount() const noexcept;
    // 글꼴 에셋을 아직 읽는 중이라 글자를 보이지 않는지다(TextLabel::IsTextPending). 그동안 인라인
    // 객체도 숨고, 준비되면 스스로 다시 만든다.
    bool IsTextPending() const noexcept;

    // 시험·배치 확인: 인라인 객체 수·종류·지금 상자(이 요소 로컬, 말줄임으로 숨었거나 아직 드러나지
    // 않았으면 비어 있다).
    usize ObjectCount() const noexcept;
    RichTextObjectKind ObjectKind(usize index) const noexcept;
    Optional<Box2<float>> ObjectBounds(usize index) const noexcept;

    // 링크 클릭 콜백이다(27.7절). 참이면 처리한 것이고, 거짓이거나 없으면 href를 LinkService로
    // 연다. 콜백 안에서 SetText·Refresh를 불러도 된다(넘긴 link는 그 뒤 읽지 않는다). 콜백 안에서
    // 이 함수를 다시 부르지 않는다.
    using LinkClickedHandler = Delegate<bool(const RichTextLink&)>;
    void SetOnLinkClicked(LinkClickedHandler&& handler) noexcept;
    // href 툴팁을 켜고 끈다(기본 켬). 툴팁 칸을 다시 달지 못하면(할당 실패) 그 오류다.
    Result<void> SetLinkToolTips(bool enabled) noexcept;
    usize LinkCount() const noexcept;
    // index번 링크 값이다(다음 SetText·Refresh까지 유효). 범위 밖이면 빈 링크다.
    RichTextLink Link(usize index) const noexcept;
    // 링크의 첫 보이는 조각 상자다(이 요소 로컬, 줄 높이). 말줄임으로 숨었거나 아직 드러나지
    // 않았으면 비어 있다.
    Optional<Box2<float>> LinkBounds(usize index) const noexcept;
    // 마우스가 올라간 링크 번호다. 없으면 MaxSize다.
    usize HoveredLink() const noexcept;
    // 링크의 키보드 초점 자식이다(Tab 대상 — 시험·초점 지정). 범위 밖이면 빈 포인터다.
    SharedPtr<Element> LinkTarget(usize index) const noexcept;
    // 링크를 연다(누름·Enter와 같은 경로). 콜백이 처리하면 성공. 아니면 href를 LinkService로 연
    // 결과다. 실패: 범위 밖 InvalidArgument, href 없는 링크를 콜백이 처리하지 않음 NotFound, 서비스
    // 없음 NotReady, 서비스 실패는 그 오류(모두 원인과 함께 경고 로그).
    Result<void> ActivateLink(usize index) noexcept;

    // 읽기 전용 선택을 켜고 끈다(27.8절 — 기본 끔). 끄면 선택을 지운다.
    void SetSelectable(bool selectable) noexcept;
    bool IsSelectable() const noexcept;
    // 선택이 켜졌을 때 이 요소가 Tab 정지인지다(기본 참 — 끄면 누름으로만 초점을 얻는다, 링크 초점
    // 자식은 그대로 Tab 정지다 — 28.6절).
    void SetSelectionTabStop(bool stop) noexcept;
    // 클립보드 쓰기 등 OS 서비스다(편집 텍스트와 같다). 쓰기가 없으면 복사가 NotReady다.
    void SetPlatform(const Platform& platform) noexcept;
    // 선택 원문 byte 구간 [begin, end)다(begin == end면 없음).
    void GetSelection(usize& begin, usize& end) const noexcept;
    // 구간을 고른다(양 끝을 클러스터 경계로 맞춘다 — 앞으로). 원문 밖·begin > end는
    // InvalidArgument, 선택이 꺼져 있으면 NotReady다.
    Result<void> Select(usize begin, usize end) noexcept;
    void SelectAll() noexcept;
    void ClearSelection() noexcept;
    // 선택 글자다(객체 자리는 alt, 없으면 비움). 선택이 없으면 빈 글자다.
    Result<void> SelectedText(String& out) const noexcept;
    // 선택을 클립보드에 쓴다. 선택이 없으면 NotFound, 쓰기 함수가 없으면 NotReady(경고 한 번)다.
    Result<void> CopySelection() noexcept;
    bool IsContextMenuOpen() const noexcept;

    // 원문 byte 구간들의 바탕을 color로 칠한다(찾은 글 강조 — 27.8a절). 코드 글자 같은 스타일의
    // 바탕을 그 구간에서만 덮고, 고른 글과 링크 밑줄은 그대로다. 빈 ranges는 강조를 지운다. 글자가
    // 바뀌면 지워진다. begin > end이거나 원문 밖이면 InvalidArgument다.
    //
    // 사용 예(GetPlainText에서 찾은 두 곳):
    //   const TextByteRange found[] = {{0, 4}, {20, 24}};
    //   (void)rich.SetHighlightRanges(found, ColorRef::FromTheme(ThemeSlot::Highlight));
    Result<void> SetHighlightRanges(Span<const TextByteRange> ranges, ColorRef color) noexcept;
    // 원문 byte 구간마다 글자색을 덮는다(구문 색 — 27.8b절). 다시 셰이핑하지 않는다. 구간은
    // 앞에서부터 겹치지 않아야 하고, 링크의 색은 덮지 않는다. 빈 colors는 지운다. 글자가 바뀌면
    // 지워진다. 순서가 어긋나거나 원문 밖이면 InvalidArgument이고 앞의 색이 남는다.
    //
    // 사용 예("if x"의 if):
    //   const RichTextColorRange colors[] = {{.begin = 0, .end = 2, .color = keyword}};
    //   (void)rich.SetColorRanges(colors);
    Result<void> SetColorRanges(Span<const RichTextColorRange> colors) noexcept;
    // 원문 byte 구간의 첫 보이는 줄 조각 상자다(이 요소 로컬, 줄 높이). 말줄임으로 숨었거나 아직
    // 배치하지 않았으면 비어 있다.
    Optional<Box2<float>> RangeBounds(usize begin, usize end) const noexcept;

    // 원문에서 객체 자리를 alt 글자로 바꾼 것이다(27.9절).
    // 글 전체가 글자 노드 하나이고, 링크만 따로 노드가 있다.
    AccessibleRole GetAccessibleRole() const noexcept override;
    Text DefaultAccessibleText() const noexcept override;
    Result<void> TryAddChild(const SharedPtr<Element>& child) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    // 그 폭으로 줄을 나눈 크기다(레이블 규칙 — 28.3절).
    Vec2 MeasureForWidth(float width) noexcept override;
    // 레이블을 바꾸지 않고 폭 width로 줄을 나눈 크기를 잰다(TextLabel::MeasureText — 28.3절).
    Vec2 MeasureText(float width, Optional<text::TextWrapPolicy> policy = {}) const noexcept;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaintOverlay(PaintList& list, int32 layer) const noexcept override;
    input::MouseCursor QueryMouseCursor(Vec2 position) const noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    bool SupportsKeyboardFocus() const noexcept override;
    bool IsTabStop() const noexcept override;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    void OnFocusReceived(uint32 user) noexcept override;
    void OnFocusLost(uint32 user) noexcept override;

protected:
    // 링크 초점 자식은 누름을 받지 않는다(자식 끝에 둔다 — 레이블·인라인 Element만 hit 대상).
    Span<const SharedPtr<Element>> HitTestChildren() const noexcept override;
    // 언어가 바뀌었거나 처음 잰다: 그 창의 언어로 다시 풀어 글자가 바뀌었을 때만 다시 분석한다
    // (Docs/Design/Localization 9.2b절 LZ2b4b1). 다시 분석이 실패하면 Error 로그와 앞 화면이다.
    void ApplyTextContext(const UiHostServices& host) noexcept override;

private:
    friend class RichTextLinkTarget;
    // 해석한 run 스타일이다(기본 스타일에 합성한 결과).
    struct ResolvedStyle {
        FontStyle font{};
        Optional<ColorRef> color{};
        Optional<ColorRef> highlight{};
        float highlightRadius = 0;
        bool underline = false;
        bool strikeThrough = false;
    };

    // 원문 구간 하나다: 글자(style 번호) 또는 객체(object 번호).
    // link는 그 구간이 속한 가장 안쪽 링크 번호(없으면 MaxSize)다.
    struct Segment {
        usize end = 0;
        bool object = false;
        usize index = 0;
        usize link = MaxSize;
    };

    // 링크 하나다: 태그 속성 사본(data — 이름·값을 이어 둔다), 접근 글자(text — 이 링크가 가장
    // 안쪽인 구간의 원문, 객체는 alt), 초점 자식.
    struct LinkRecord {
        explicit LinkRecord(Allocator& allocator) noexcept;

        String data;
        Array<RichTextLink::Field> fields;
        String text;
        SharedPtr<RichTextLinkTarget> target{};
    };

    struct ObjectRecord {
        RichTextObjectKind kind = RichTextObjectKind::Element;
        usize byte = 0;
        usize cluster = 0;
        SharedPtr<Element> element{};
        VectorImageKey icon{};
        Optional<ColorRef> color{};
        PaintGlyph image{};
        Vec2 size{};
        Optional<float> baselineOffset{};
        usize altOffset = 0;
        usize altLength = 0;
        // 그 자리 글자색(아이콘 색이 비었을 때)이다.
        Optional<ColorRef> textColor{};
        // 그리기 실패(등록되지 않은 아이콘 키 등)를 이미 경고했는지다.
        mutable bool paintWarned = false;
        // 숨겨(말줄임·드러내기) Hidden으로 바꾸기 전의 보이기 값이다(숨긴 동안만 있다).
        Optional<Visibility> hiddenVisibility{};
    };

    Result<void> Rebuild() noexcept;
    // 푼 마크업 source로 다시 분석한다. 실패하면 앞 화면 그대로다 — 레이블을 이미 바꾼 뒤의
    // 실패(셰이핑 실패 등)는 레이블만 앞 값으로 되돌린다(RestoreLabel). 인라인 Element는 앞 것이
    // 남는다.
    Result<void> RebuildFrom(StringView source) noexcept;
    // 글꼴을 기다리던 글자를 다시 만들다 error로 실패했다. 다시 시도할 수 있으면 다음 프레임에
    // 다시 하게 한다(TextShaper::RequestReshape).
    void RetryPendingText(ErrorCode error) noexcept;
    // RebuildFrom의 본체다. labelTouched는 레이블을 바꾸기 시작했으면 참이 된다.
    Result<void> BuildFrom(StringView source, bool& labelTouched) noexcept;
    // 구간의 셰이핑 run을 runs 끝에 더한다.
    static Result<void> BuildRuns(Span<const Segment> segments, Span<const ResolvedStyle> resolved,
                                  Span<const ObjectRecord> objects,
                                  Array<TextShapeRun>& runs) noexcept;
    // 레이블을 셰이핑하고 objects의 클러스터를 찾아 크기를 넣는다.
    Result<void> ShapeLabel(StringView plain, Span<const TextShapeRun> runs,
                            const FontStyle& defaultFont, Span<ObjectRecord> objects) noexcept;
    // 레이블을 마지막으로 성공한 값(plain_·segments_·objects_ 등)으로 다시 만든다.
    Result<void> RestoreLabel() noexcept;
    // 문구를 이 요소의 창 언어로 푼다(트리 밖이면 원문, 빈 문구는 빈 글자). 해석 실패는
    // ResolveDisplayText가 Error 로그를 남기고 원문 패턴을 담으므로 성공으로 본다 — 메모리 부족만
    // 오류다.
    Result<void> ResolveSource(String& out) const noexcept;
    ResolvedStyle Resolve(const RichTextRunStyle& style) const noexcept;
    // 객체의 기준선 위·아래다(baselineOffset이 비면 문단 글자 상자 가운데).
    void ObjectExtent(const ObjectRecord& object, Vec2 size, float& ascent,
                      float& descent) const noexcept;
    void WarnOnce(StringView name, StringView message) noexcept;
    // 링크 태그의 속성을 복사하고 초점 자식을 만들어 links에 더한다.
    Result<void> AddLink(const RichTextTagView& tag, Array<LinkRecord>& links) noexcept;
    // 창 좌표 아래 링크 번호다(보이는 클러스터의 줄 높이 상자). 없으면 MaxSize다.
    usize LinkAt(Vec2 window) const noexcept;
    void SetHoveredLink(usize link) noexcept;
    // 기본 장식에 hover·초점 링크의 실선 밑줄, 글자색 구간, 강조 구간의 바탕을 입혀 레이블에
    // 준다(배치는 그대로).
    void UpdateDecorations() noexcept;
    // 초점 자식이 초점을 얻거나 잃었다.
    void OnLinkFocusChanged() noexcept;
    Result<void> InstallToolTip() noexcept;
    Result<SharedPtr<Element>> MakeLinkToolTip() noexcept;
    // 잘렸을 때의 전체 글자 툴팁이다(같은 마크업·스타일·데코레이터의 새 RichText — 27.9절).
    // 잘리지 않았거나 아직 드러내는 중이면 NotFound다.
    Result<SharedPtr<Element>> MakeFullTextToolTip() noexcept;
    // 보이는 클러스터를 시각 순서로 돈다: visit(클러스터 번호, 줄 높이 상자) — 거짓이면 멈춘다.
    template <typename Visit>
    void ForEachVisibleCluster(Visit&& visit) const noexcept;
    // 초점 외곽선이 켜진 링크의 조각마다 외곽선을 그린다.
    Result<void> PaintLinkFocus(PaintList& list, int32 layer) const noexcept;
    // 앞 마크업의 초점 자식을 떼고 소유자 연결을 끊는다.
    void DetachLinkTargets() noexcept;

    // 선택 단위다(누른 횟수 — 27.8절).
    enum class SelectionUnit : uint8 {
        Cluster,
        Word,
        Paragraph
    };

    // 창 좌표 아래 원문 byte 위치다(클러스터 경계 — 레이블 HitText).
    usize PointerOffset(Vec2 window) const noexcept;
    // offset 이하의 가장 가까운 클러스터 경계다.
    usize SnapToCluster(usize offset) const noexcept;
    // offset을 담는 단위 구간이다(단어는 UE GetWordAt 규칙, 문단은 강제 줄바꿈 사이).
    bool UnitAt(usize offset, SelectionUnit unit, usize& begin, usize& end) const noexcept;
    void SetSelectionPoints(usize anchor, usize caret) noexcept;
    // 단위 끌기: 처음 단위를 늘 담게 넓힌다.
    void ExtendUnitSelection(usize begin, usize end) noexcept;
    // 레이블 선택 바탕을 지금 선택·초점으로 맞춘다.
    void UpdateSelectionPaint() noexcept;
    // 왼쪽 누름으로 선택을 시작한다(Shift·누른 횟수 반영).
    void BeginSelection(const PointerEvent& event, usize offset) noexcept;
    PointerReply OnRightPointer(const PointerEvent& event) noexcept;
    Result<void> OpenContextMenu(Vec2 local, FocusCause cause) noexcept;
    Result<SharedPtr<Element>> MakeContextMenu() noexcept;
    void OnContextMenuOpenChanged(bool open) noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Text text_;
    TextStyle style_{};
    RichTextStyleSet styles_;
    // 태그 밖 run 스타일이다(SetBaseRun).
    RichTextRunStyle baseRun_{};
    Array<SharedPtr<RichTextDecorator>> decorators_;
    SharedPtr<RichTextIconDecorator> iconDecorator_;
    SharedPtr<RichTextLinkDecorator> linkDecorator_;
    SharedPtr<TextLabel> label_;
    // 마지막으로 분석한 푼 마크업이다(언어 전환에 글자가 같으면 다시 분석하지 않는다).
    String shownSource_;
    // shownSource_를 셰이핑한 셰이퍼 세대다(TextShaper::ShapingGeneration — 글꼴 언어가 바뀌면
    // 같은 글자도 다시 만든다, Docs/Design/Localization 9.3절 LZ3f1).
    uint64 shownGeneration_ = 0;
    String plain_;
    String accessible_;
    String altText_;
    Array<ResolvedStyle> resolved_;
    Array<Segment> segments_;
    Array<ObjectRecord> objects_;
    Array<LinkRecord> links_;
    // 클러스터마다 링크 번호(없으면 MaxSize)다.
    Array<usize> clusterLinks_;
    // hover·초점과 강조를 입히기 전 클러스터 장식이다(링크는 점선).
    Array<LabelDecoration> baseDecorations_;
    // SetHighlightRanges가 준 구간과 색이다.
    Array<TextByteRange> highlights_;
    ColorRef highlightColor_{};
    Array<RichTextColorRange> colors_;
    // 마지막으로 성공한 다시 만들기의 기본 글꼴이다(RestoreLabel이 쓴다).
    FontStyle shownFont_{};
    // 마지막으로 성공한 다시 만들기가 글꼴을 기다리는 상태였다(RestoreLabel이 쓴다).
    bool shownPending_ = false;
    LinkClickedHandler onLinkClicked_;
    usize hoveredLink_ = MaxSize;
    // 누른 링크와 그 포인터다(놓을 때 같은 링크 위이고 끌지 않았으면 연다).
    usize pressedLink_ = MaxSize;
    Vec2 pressPosition_{};
    PointerSource pressSource_ = PointerSource::Mouse;
    uint32 pressUser_ = 0;
    uint32 pressPointer_ = 0;
    bool pressDragged_ = false;
    bool linkToolTips_ = true;
    // 선택(27.8절): 기준점·끝(원문 byte), 끄는 중인지와 단위, 링크 누름 자리(문턱을 넘으면 거기서
    // 선택을 시작한다).
    bool selectable_ = false;
    bool selectionTabStop_ = true;
    usize selectionAnchor_ = 0;
    usize selectionCaret_ = 0;
    bool selecting_ = false;
    SelectionUnit selectionUnit_ = SelectionUnit::Cluster;
    usize unitBegin_ = 0;
    usize unitEnd_ = 0;
    usize pressOffset_ = 0;
    uint32 focusCount_ = 0;
    Platform platform_{};
    bool clipboardWarned_ = false;
    // 문맥 메뉴(오른쪽 놓기)다.
    SharedPtr<MenuAnchor> contextAnchor_;
    bool contextMenuOpen_ = false;
    bool rightPressed_ = false;
    uint32 rightPointer_ = 0;
    uint32 rightUser_ = 0;
    // 이번 마크업에서 이미 경고한 태그 이름이다.
    Array<String> warned_;
    TextOverflow overflow_ = TextOverflow::Clip;
    bool initialized_ = false;
};

} // namespace rocks::ui
