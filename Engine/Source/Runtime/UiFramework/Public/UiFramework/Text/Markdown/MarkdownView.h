#pragma once

#include <Core/Memory/UniquePtr.h>
#include <UiCore/Styles/MarkdownStyle.h>
#include <UiFramework/Text/Markdown/MarkdownDocument.h>
#include <UiFramework/Text/RichText/RichText.h>

namespace rocks::ui {

class Button;

// 마크다운 뷰다(Docs/Design/UiToolkit 28장 — UE에 없음, GitHub 모양). 원문(CommonMark + GFM 표·
// 취소선·작업 목록·자동 링크)을 MarkdownDocument로 분석해 글자 블록마다 RichText 하나를 자식으로
// 만들고 세로로 쌓는다. 코드 바탕·인용 막대·구분선·표 선·목록 표지 도형·작업 체크 상자는 이 요소가
// 그린다. 앱은 자식을 직접 더하지 않는다.
//
// - 링크: 블록 RichText의 클릭은 SetOnLinkClicked 콜백이 먼저, "#조각"은 같은 문서 제목으로 조상
//   ScrollView를 옮긴다, 그 밖은 LinkService(27.10절).
// - 원하는 크기: 마지막으로 배치한 폭으로 줄바꿈한 높이다(처음엔 줄바꿈 없는 크기 — TextLabel
//   규칙). 그래서 세로 ScrollView 안에서 다음 배치부터 스크롤 범위가 줄바꿈 높이다.
// - 스타일: SetStyle을 부르지 않으면 앱 스타일 키 "Markdown"(없으면 DefaultMarkdownStyle)이다.
//
// 사용 예:
//   auto view = SharedPtr<MarkdownView>::TryMake(allocator, allocator, shaper);
//   (void)view.Value()->Initialize({.font = {.size = 10}});
//   (void)view.Value()->SetMarkdown(Loc("Help.Notes", "# Notes\n\n- item"));
class ROCKS_UIFRAMEWORK_API MarkdownView final : public Element {
    ROCKS_UI_ELEMENT(MarkdownView, Element)

public:
    MarkdownView(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;
    ~MarkdownView() noexcept override;

    // 기본 글꼴·색이다. 한 번만 부른다(AlreadyExists). 글꼴 크기가 양의 유한수가 아니면
    // InvalidArgument, 할당 실패는 OutOfMemory다.
    Result<void> Initialize(const TextStyle& style) noexcept;
    // 기본 글꼴·색을 바꾸고 같은 원문으로 다시 만든다. 글꼴 크기가 양의 유한수가 아니면
    // InvalidArgument, Initialize 전이면 NotReady다(실패하면 앞 글꼴·화면을 둔다).
    Result<void> SetTextStyle(const TextStyle& style) noexcept;
    // 원문을 바꾼다(그 창의 언어로 풀고, 언어가 바뀌면 다시 푼다). 앞 원문과 같은 앞쪽 블록은
    // 요소를 그대로 두므로 뒤에 덧붙이며 부르면 고른 글이 풀리지 않는다. 나머지 블록 요소는 새로
    // 만든 뒤 바꿔 끼운다 — 실패하면 앞 문서·화면을 그대로 둔다. 셰이퍼·Initialize가 없으면
    // NotReady, MarkdownDocument::Parse의 오류(잘못된 UTF-8·크기 초과 InvalidArgument 등)는
    // 그대로다.
    Result<void> SetMarkdown(const Text& markdown) noexcept;
    const Text& GetMarkdown() const noexcept;
    // 같은 원문으로 다시 만든다(로캘·데코레이터·선택 설정이 바뀐 뒤).
    Result<void> Refresh() noexcept;
    // 마지막으로 그린 문서다(시험·진단). Initialize 전에는 null이다.
    const MarkdownDocument* Document() const noexcept;

    // 스타일을 정한다(앱 스타일 "Markdown"보다 우선). 다음 배치부터 쓴다 — 글꼴 비율이 바뀌면
    // Refresh를 부른다.
    void SetStyle(const MarkdownStyle& style) noexcept;
    const MarkdownStyle& Style() const noexcept;
    // 블록 RichText마다 다는 앱 데코레이터다(다음 Refresh·SetMarkdown부터). 빈 포인터는
    // InvalidArgument, 할당 실패는 OutOfMemory다.
    Result<void> AddDecorator(const SharedPtr<RichTextDecorator>& decorator) noexcept;
    // 아이콘이 아닌 그림의 해석기다(MarkdownDocument::ImageResolver — 다음
    // Refresh·SetMarkdown부터).
    void SetImageResolver(MarkdownDocument::ImageResolver&& resolver) noexcept;
    // 링크 클릭 콜백이다(참이면 처리 — "#조각"·LinkService보다 먼저).
    void SetOnLinkClicked(RichText::LinkClickedHandler&& handler) noexcept;
    // 블록마다 읽기 전용 선택을 켠다(블록 RichText는 Tab 정지가 아니다 — 28.6절). 클립보드는
    // platform이다.
    void SetSelectable(bool selectable) noexcept;
    void SetPlatform(const Platform& platform) noexcept;
    // 코드 블록마다 오른쪽 위에 내용을 복사하는 단추를 둔다(다음 Refresh·SetMarkdown부터).
    // platform에 클립보드가 있어야 한다.
    void SetCopiesCode(bool copies) noexcept;
    // 코드 블록의 글자색을 정한다. language는 여는 울타리에 적힌 언어이고, 언어가 없는 블록에는
    // 부르지 않는다. colors에 구간을 겹치지 않게 순서대로 더한다. 비워 두거나 실패하면 한 색이다.
    // 다음 Refresh·SetMarkdown부터다.
    //
    // 사용 예(ToolElements의 토큰기를 잇는다):
    //   view.SetCodeColorizer(MarkdownView::CodeColorizer::CreateLambda(
    //       [&](StringView language, StringView code,
    //           Array<RichTextColorRange>& colors) noexcept -> Result<void> {
    //           auto tokenizer = MakeCodeTokenizer(allocator, language);
    //           return tokenizer && tokenizer.Value()
    //                      ? ColorizeCode(*tokenizer.Value(), code, syntax, colors)
    //                      : Result<void>::Success();
    //       }));
    using CodeColorizer = Delegate<Result<void>(StringView language, StringView code,
                                                Array<RichTextColorRange>& colors)>;
    void SetCodeColorizer(CodeColorizer&& colorizer) noexcept;
    // 표마다 그 아래에 둘 요소를 만든다. links는 표 안 링크의 주소(적힌 순서)다. 빈 포인터를 주면
    // 두지 않는다. 실패하면 SetMarkdown이 그 오류를 돌려준다. 다음 Refresh·SetMarkdown부터다.
    //
    // 사용 예(표의 것을 한꺼번에 고르는 단추):
    //   view.SetTableFooter(MarkdownView::TableFooter::CreateLambda(
    //       [&](Span<const StringView> links) noexcept { return MakeSelectAll(links); }));
    using TableFooter = Delegate<Result<SharedPtr<Element>>(Span<const StringView> links)>;
    void SetTableFooter(TableFooter&& footer) noexcept;

    // 시험 접근: 블록 수·종류, 그 블록의 RichText(글자 블록만), 지금 상자(이 요소 로컬), 제목 slug.
    usize BlockCount() const noexcept;
    MarkdownBlockKind BlockKind(usize index) const noexcept;
    SharedPtr<RichText> BlockElement(usize index) const noexcept;
    Optional<Box2<float>> BlockBounds(usize index) const noexcept;
    StringView HeadingSlug(usize index) const noexcept;
    // 목록 항목 표지 자리(이 요소 로컬)다. 표지가 없으면 비어 있다.
    Optional<Box2<float>> MarkerBounds(usize index) const noexcept;
    // 표 아래의 요소다. 표가 아니거나 없으면 빈 포인터다.
    SharedPtr<Element> TableFooterElement(usize index) const noexcept;
    // "#조각" 링크와 같다: 그 slug의 제목을 조상 ScrollView에서 보이게 한다. 없으면 NotFound(경고).
    Result<void> ScrollToHeading(StringView slug) noexcept;

    // 글 전체가 글자 노드 하나이고, 링크만 따로 노드가 있다(RichText와 같다).
    AccessibleRole GetAccessibleRole() const noexcept override;
    Text DefaultAccessibleText() const noexcept override;
    Result<void> TryAddChild(const SharedPtr<Element>& child) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Vec2 MeasureForWidth(float width) noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

protected:
    void ApplyStyles(const UiHostServices& host) noexcept override;
    // 언어가 바뀌었거나 처음 잰다: 그 창의 언어로 다시 풀어 글자가 바뀌었을 때만 블록을 다시
    // 만든다(Docs/Design/Localization 9.2b절 LZ2b4b1). 실패하면 Error 로그와 앞 화면이다.
    void ApplyTextContext(const UiHostServices& host) noexcept override;

private:
    // 문서 블록 하나의 화면 자료다(문서 블록과 같은 번호).
    struct BlockRecord {
        SharedPtr<RichText> text{};
        // 순서 목록 항목의 번호("N.")다.
        SharedPtr<RichText> marker{};
        // 코드 블록의 복사 단추다.
        SharedPtr<Button> copy{};
        // 표 아래의 요소다.
        SharedPtr<Element> footer{};
        Box2<float> bounds{};
        Box2<float> markerBounds{};
        // 글 블록 RichText를 놓은 로컬 원점이다(표지 기준선 — 배율과 무관).
        Vec2 textOrigin{};
        float indent = 0;
        // List 블록의 표지 열 폭이다.
        float markerColumn = 0;
        // 이 블록 하위 트리 끝 다음 블록 번호다.
        usize subtreeEnd = 0;
        bool placed = false;
        bool markerPlaced = false;
    };

    // keepsBlocks면 앞 화면과 글이 같은 앞쪽 블록의 요소를 다시 쓴다(고른 글과 초점이 남는다).
    Result<void> Rebuild(StringView markdown, bool keepsBlocks) noexcept;
    // 새 문서의 앞쪽에서 지금 블록을 그대로 쓸 수 있는 수다.
    usize CountKeptBlocks(const MarkdownDocument& document) const noexcept;
    Result<SharedPtr<Button>> MakeCopyButton(StringView code) noexcept;
    // table번째 블록(표)의 아래 요소를 만든다. end는 표가 끝난 다음 블록이다.
    Result<SharedPtr<Element>> MakeTableFooter(const MarkdownDocument& document, usize table,
                                               usize end) noexcept;
    // 문구를 이 요소의 창 언어로 푼다(트리 밖이면 원문, 빈 문구는 빈 글자). 해석 실패는
    // ResolveDisplayText가 Error 로그를 남기고 원문 패턴을 담으므로 성공으로 본다 — 메모리 부족만
    // 오류다.
    Result<void> ResolveSource(const Text& markdown, String& out) const noexcept;
    // 스타일을 바꾼다. 블록에 구운 값(제목 비율·인용 글자색)이 바뀌면 블록을 다시 만든다.
    void ChangeStyle(const MarkdownStyle& style) noexcept;
    // 앞 kept개는 지금 블록의 요소를 쓴다.
    Result<void> BuildRecords(const MarkdownDocument& document, usize kept,
                              Array<BlockRecord>& records) noexcept;
    Result<SharedPtr<RichText>> MakeBlockText(const MarkdownDocument& document,
                                              const MarkdownBlock& block) noexcept;
    void ColorizeCodeBlock(RichText& text, StringView language) noexcept;
    // 블록을 폭 width로 쌓는다. apply면 상자를 기록하고 자식을 배치한다. 크기(오른쪽 끝·높이)다.
    Vec2 LayoutBlocks(float width, bool apply) noexcept;
    float LayoutTable(usize table, float x, float y, float width, bool apply,
                      float& tableWidth) noexcept;
    void PlaceMarkers(bool apply) noexcept;
    void ArrangeCopyButton(usize index, Vec2 origin) noexcept;
    void ArrangeTableFooter(usize index, Vec2 origin) noexcept;
    // 글 블록 RichText를 로컬 원점·크기로 놓는다(원점 기록, 실패는 경고 로그).
    void ArrangeBlockText(usize index, Vec2 origin, Vec2 size) noexcept;
    // 흐름 블록 index가 앞의 흐름 블록 previous와 떨어질 간격이다.
    float SpacingBefore(usize index, usize previous) const noexcept;
    usize NearestListItem(usize index) const noexcept;
    Result<void> PaintMarker(PaintList& list, int32 layer, usize index) const noexcept;
    bool HandleLink(const RichTextLink& link) noexcept;
    bool ResolveImage(StringView source, StringView alt, String& markup) noexcept;
    // 아직 자식이 아닌 요소를 붙인다. 실패하면 앞서 붙인 것은 남는다.
    Result<void> AttachRecord(const BlockRecord& record) noexcept;
    // shared와 함께 쓰는 것을 뺀 나머지를 뗀다.
    void DetachRecord(const BlockRecord& record, const BlockRecord* shared) noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Text markdown_;
    // 마지막으로 블록을 만든 푼 마크다운이다(언어 전환에 글자가 같으면 다시 만들지 않는다).
    String shownSource_;
    TextStyle textStyle_{};
    MarkdownStyle style_{};
    bool explicitStyle_ = false;
    UniquePtr<MarkdownDocument> document_;
    UniquePtr<MarkdownDocument> staging_;
    Array<BlockRecord> records_;
    Array<SharedPtr<RichTextDecorator>> decorators_;
    MarkdownDocument::ImageResolver imageResolver_;
    RichText::LinkClickedHandler onLinkClicked_;
    TableFooter tableFooter_;
    CodeColorizer codeColorizer_;
    Platform platform_{};
    // 표 열 폭 계산 작업 배열이다(배치마다 다시 쓴다).
    Array<float> columnMin_;
    Array<float> columnMax_;
    Array<float> columnWidth_;
    // 마지막 배치 폭과 그 크기다(원하는 크기 — 28.3절).
    float arrangedWidth_ = 0;
    bool copiesCode_ = false;
    // 다음 SetMarkdown이 블록 요소를 다시 쓰면 안 된다(데코레이터 등이 바뀌었다).
    bool blocksStale_ = false;
    Vec2 arrangedSize_{};
    bool selectable_ = false;
    bool initialized_ = false;
};

} // namespace rocks::ui
