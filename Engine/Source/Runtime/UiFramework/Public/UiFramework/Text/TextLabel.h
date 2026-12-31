#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Localization/TextContext.h>
#include <TextLayout/TextLayoutModel.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiCore/Styles/LabelUnderline.h>
#include <UiFramework/Text/FontUse.h>
#include <UiFramework/Text/LabelVisibleRun.h>
#include <UiFramework/Text/TextOverflow.h>
#include <UiFramework/Text/TextTransformPolicy.h>

namespace rocks::ui {

class TextShaper;

// 한 클러스터에 여러 글리프가 있거나 글리프가 없는 경우를 모두 허용한다.
// position은 클러스터의 시각적 왼쪽과 줄 위쪽을 기준으로 한 글리프 위치다.
struct LabelGlyph {
    usize clusterIndex;
    PaintGlyph glyph;
};

// 논리 클러스터에 연결된 장식이다(Docs/Design/UiToolkit 27.9절). 글리프가 없는 공백도 선·바탕
// 길이에 포함한다.
struct LabelDecoration {
    // 글자색이다. 비어 있으면 레이블 색, 있으면 레이블 색 대신이다(곱하지 않는다 — 테마 슬롯은
    // 그릴 때 활성 테마로 푼다).
    Optional<ColorRef> color{};
    // 글자 뒤 바탕(그 줄 높이 상자)이다. 비어 있으면 없다.
    Optional<ColorRef> highlight{};
    // 0보다 크면 바탕이 줄 높이 대신 글자의 자연 높이만 덮고, 양 끝을 조금 내밀고, 이 반경으로
    // 둥글다(문장 안의 코드 — 27.8c절).
    float highlightRadius = 0;
    LabelUnderline underline = LabelUnderline::None;
    bool strikeThrough = false;
    // 밑줄 위 끝의 기준선 아래 거리와 선 두께(px)다. 두께가 0이면 문단 규칙(문단 줄 아래 끝, 두께는
    // 줄 높이의 1/16 — 최소 1 px)이다.
    float underlineOffset = 0;
    float lineThickness = 0;
    bool operator==(const LabelDecoration&) const noexcept = default;
};

// 원문 byte 구간 [begin, end)다(강조 범위 — TextLabel::SetHighlightRanges).
struct TextByteRange {
    usize begin = 0;
    usize end = 0;
    bool operator==(const TextByteRange&) const noexcept = default;
};

class ROCKS_UIFRAMEWORK_API TextLabel : public Element {
    ROCKS_UI_ELEMENT(TextLabel, Element)

public:
    AccessibleRole GetAccessibleRole() const noexcept override;
    explicit TextLabel(Allocator& allocator) noexcept;

    // clusters와 glyphs는 같은 문자열을 셰이핑한 결과다. glyphs는 논리 클러스터 순이어야 한다.
    // 원문과 결과를 함께 교체하므로 중간에 할당에 실패해도 이전 텍스트를 계속 그린다. baseline은
    // 문단 기준선(줄 위에서, 0이면 lineHeight — 글리프 위치가 클러스터 위 기준)이다. 클러스터
    // ascent가 있는(hasMetrics) 문단은 글리프를 그 줄 기준선 − 클러스터 ascent에 놓는다(27.5절).
    Result<void> SetShapedText(StringView source, Span<const text::TextCluster> clusters,
                               Span<const LabelGlyph> glyphs, float lineHeight, bool rightToLeft,
                               Span<const LabelDecoration> decorations = {},
                               float baseline = 0) noexcept;
    // 글꼴 에셋을 아직 읽는 중인 글자로 둔다(Docs/Design/UiToolkit 53.21.4절). 원문만 두고
    // 클러스터·글리프·줄 높이를 비워 크기가 0이고 아무것도 그리지 않는다. 다음 SetShapedText가 이
    // 상태를 푼다. 묶음(BindText)과 ShapeValue의 기억은 SetShapedText와 같은 규칙이다. 접근성
    // 글자는 원문 그대로다. 보통 셰이퍼가 부른다. 잘못된 UTF-8은 InvalidArgument, 할당 실패는 그
    // 오류이고 레이블은 그대로다.
    Result<void> SetPendingText(StringView source) noexcept;
    // 지금 글자가 쓰는 글꼴 에셋의 사용권을 쥔다. 셰이퍼가 SetShapedText나 SetPendingText에 성공한
    // 바로 뒤에 부른다. 두 함수는 앞 사용권을 놓으므로 호스트 기본 글꼴만 쓰면 부르지 않는다.
    void HoldFontUses(Array<SharedPtr<FontUse>>&& uses) noexcept;
    // 쥔 사용권을 꺼낸다. 임시 레이블에 셰이핑한 글리프를 다른 레이블로 옮기는 쪽이 함께 옮긴다.
    //
    // 사용 예:
    //   (void)label.SetShapedText(text, clusters.View(), probe.ShapedGlyphs(), height, false);
    //   label.HoldFontUses(probe.TakeFontUses());
    Array<SharedPtr<FontUse>> TakeFontUses() noexcept;
    // 글꼴을 기다리는 중인지다. 크기나 클러스터 수가 0인 까닭이 이것인지 볼 때 쓴다.
    bool IsTextPending() const noexcept;
    // 클러스터 장식만 바꾼다(배치는 그대로 — 링크 hover·초점 표시). 비우면 장식이 없다. 개수가
    // 클러스터 수와 다르거나 색이 그릴 수 없는 값이면 InvalidArgument다.
    Result<void> SetDecorations(Span<const LabelDecoration> decorations) noexcept;
    // 지금 클러스터 장식이다(비었으면 없음). 셰이퍼가 채운 밑줄 자리·두께를 읽어 색·밑줄을 더할 때
    // 쓴다(27.9절). 다음 SetShapedText·SetDecorations까지 유효하다.
    Span<const LabelDecoration> Decorations() const noexcept;
    // 원문 byte 구간들에 걸친 클러스터의 바탕을 color로 칠한다(Docs/Design/UiToolkit 35.4절 —
    // 검색어 강조, UE에 없는 Rocks 추가). 다른 장식(글자색·밑줄)은 그대로 두고 바탕만 바꾸며, 빈
    // ranges는 강조를 지운다. 배치는 바꾸지 않는다. begin > end·원문 밖은 InvalidArgument다.
    //
    // 사용 예(검색어 "loc"가 "Location"의 0–3 byte에 맞음):
    //   const TextByteRange found[] = {{0, 3}};
    //   (void)label.SetHighlightRanges(found, ColorRef::FromTheme(ThemeSlot::Highlight));
    Result<void> SetHighlightRanges(Span<const TextByteRange> ranges, ColorRef color) noexcept;
    // 선택 바탕이다(Docs/Design/UiToolkit 27.8절 — 읽기 전용 리치 텍스트의 선택). 원문 byte 구간
    // [begin, end)에 든 클러스터(시작이 begin 이상이고 끝이 end 이하)마다 줄 높이 상자를 바탕
    // highlight 위·글리프 아래에 그린다. begin == end면 선택이 없다. opacity(0–1)는 색 알파에
    // 곱한다(초점 없는 선택을 흐리게). 배치는 바꾸지 않는다. SetShapedText는 선택을 지운다.
    // begin > end, 원문 밖, 0–1 밖·비유한 opacity, 그릴 수 없는 색은 InvalidArgument다.
    Result<void> SetSelectionRange(usize begin, usize end, ColorRef color,
                                   float opacity = 1) noexcept;
    // 인라인 객체 클러스터의 폭·기준선 위·아래 높이를 바꾸고 다시 셰이핑하지 않은 채 줄을 다시
    // 나눈다(인라인 Element의 원하는 크기가 바뀔 때 — 27.4절). 범위 밖·비유한·음수 폭·ascent +
    // descent < 0은 InvalidArgument다.
    Result<void> SetObjectMetrics(usize clusterIndex, float advance, float ascent,
                                  float descent) noexcept;
    Result<void> SetWrapping(float width, text::TextAlignment alignment) noexcept;
    // 자동 줄바꿈을 켜면 부모가 할당한 너비와 지정 너비 중 작은 값에서 줄을 나눈다.
    // 지정 너비가 0이면 할당된 너비만 사용한다. 바뀐 줄에 기존 셰이핑 결과를 재사용한다.
    Result<void>
    SetLayoutOptions(float width, text::TextAlignment alignment, bool autoWrap,
                     text::TextWrapPolicy policy = text::TextWrapPolicy::WordOrCluster) noexcept;
    // SetLayoutOptions로 정한 줄바꿈 방식이다(사본을 같은 방식으로 지을 때 — 27.9절).
    text::TextWrapPolicy GetWrapPolicy() const noexcept;
    // 줄을 나눌 때 식별자의 단어 경계도 쓴다(text::IsIdentifierBreak — UE LineBreakPolicy의
    // CreateCamelCaseBreakIterator). 뒤에 바꾸는 글자에도 듣는다. 끌 수 없다.
    //
    // 사용 예(좁은 칸의 에셋 이름 — "SM_MountainRock"을 "SM_Mountain"과 "Rock"으로 나눈다):
    //   auto ready = label.EnableIdentifierBreaks();
    //   if (ready) { ready = label.SetLayoutOptions(0, text::TextAlignment::Left, true); }
    //
    // 오류: 할당 실패. 그때 레이블은 그대로다.
    Result<void> EnableIdentifierBreaks() noexcept;
    // 편집 컨트롤은 자식의 최종 위치를 정하기 전 이 폭으로 줄을 배치해 커서 좌표를 얻는다.
    Result<void> ArrangeForWidth(float width) noexcept;
    // ArrangeForWidth처럼 그 폭으로 줄을 다시 나누고(배치 폭 기록도 바뀐다) 크기를 돌려준다. 실제로
    // 놓을 폭으로만 부른다 — 다른 폭으로 부르면 다음 Arrange까지 줄 배치가 그 폭을 따른다.
    Vec2 MeasureForWidth(float width) noexcept override;
    // 폭 width로 줄을 나눈 크기를 잰다. 레이블의 줄·배치는 바꾸지 않는다(MeasureForWidth와 다르다 —
    // 여러 폭을 견주는 부모가 쓴다, Docs/Design/UiToolkit 28.3절). policy가 없으면 레이블 정책이다.
    // 폭이 유한하지 않거나 음수면 지금 크기다. 계산이 실패하면(할당) 지금 크기이고 경고 로그다.
    Vec2 MeasureText(float width, Optional<text::TextWrapPolicy> policy = {}) const noexcept;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> SetParagraphStyle(const text::ParagraphMetrics& metrics, Vec2 shadowOffset,
                                   LinearColor shadowColor) noexcept;
    // 글자 외곽선이다(UE FSlateFontInfo::OutlineSettings — Docs/Design/UiToolkit 45.2절). 그림자 →
    // 외곽선 → 채움 순으로 그리고, 외곽선 두께만큼 문단 네 변에 여백을 둔다(줄 높이는 그대로).
    // 외곽선은 레이블 값이고 셰이핑(SetShapedText·FontText::SetText)은 건드리지 않는다. 묶인
    // 레이블(BindText)은 그 FontStyle의 외곽선을 넣고, 여기서 바꾸면 쥔 FontStyle도 바꿔 언어
    // 전환(RefreshText) 뒤에도 남는다. 두께가 0–MaxFontOutlineSize 밖·비유한이거나 색이 무효면
    // InvalidArgument다.
    //
    // 사용 예:
    //   (void)label->SetOutline({.size = 2, .color = ColorRef::Specified({0, 0, 0, 1})});
    Result<void> SetOutline(const FontOutline& outline) noexcept;
    const FontOutline& GetOutline() const noexcept;
    void SetDecoration(bool underline, bool strikeThrough) noexcept;
    float LineStride() const noexcept;
    Result<void> SetMinDesiredWidth(float width) noexcept;
    Result<void> CopyParagraphTo(TextLabel& target) const noexcept;
    // 말줄임 표지(보통 "…" — MakeEllipsisMarker)다. 넘침 정책(SetOverflow)이 표지를 쓸 때만
    // 그린다. 표시는 전용 셰이핑 결과를 공유한다(여러 레이블이 같은 표지를 쓸 수 있다). 묶인
    // 표지(BindText)는 이 레이블이 문구 적용 훅(ApplyTextContext)에서 다시 풀어 글꼴 언어가 바뀌면
    // 새 글리프로 다시 셰이핑한다(Docs/Design/Localization 9.3절 LZ3f4) — 묶이지 않은 표지는
    // 만든 쪽이 다시 셰이핑한다. 표지의 글꼴을 아직 읽는 중이면 줄이지 않고 자른다(Clip).
    void SetEllipsisMarker(SharedPtr<TextLabel> marker) noexcept;
    // 넘침 정책이다(기본 Clip — UE와 같다). 표지가 없으면 Fade 말고는 정책과 상관없이 Clip이다.
    //
    // 사용 예(경로 — 끝이 중요한 글자):
    //   label->SetEllipsisMarker(MakeEllipsisMarker(allocator, shaper, fontSize).Value());
    //   label->SetOverflow(TextOverflow::Start);   // "…/Content/Maps/Level_01.rmap"
    //   label->SetFullTextToolTip(true);            // 잘렸을 때만 전체 글자 툴팁
    void SetOverflow(TextOverflow overflow) noexcept;
    TextOverflow GetOverflow() const noexcept;
    // 마지막 배치에서 글자가 받은 영역을 넘쳤는지다(정책과 상관없이 — Clip도 참이다).
    bool IsTruncated() const noexcept;
    // 마지막 배치가 표지로 말줄임했는지와 그때 그리는 시각 구간이다(27.9절). 말줄임 중이 아니면
    // 비어 있다 — 모든 클러스터가 레이아웃 자리 그대로다. 표에 없는 클러스터는 숨었다.
    bool IsElided() const noexcept;
    Span<const LabelVisibleRun> VisibleRuns() const noexcept;
    // 앞에서부터 count개 클러스터만 그린다(글자를 하나씩 드러내는 대사 — Docs/Design/UiToolkit
    // 53.9.4절). 비면 모두 그린다(기본). 단위는 셰이핑한 클러스터라 한글 음절·결합 문자·이모지
    // 묶음이 쪼개지지 않고, 세는 순서는 원문 순서다(RTL 글도 읽는 순서로 나온다). 크기·줄바꿈·판정
    // (HitText)·접근성 글자는 전체 글자 그대로이고 다시 그리기만 한다. 그림자·외곽선·밑줄·취소선·
    // 바탕·선택 바탕도 같은 범위만 그린다. 말줄임 표지는 그 표지가 대신하는 첫 글자의 차례에
    // 나온다. 글자를 바꿔도 수는 그대로다 — 새 글자를 처음부터 드러내려면 0으로 되돌린다. 글꼴을
    // 기다리는 동안(IsTextPending)에는 클러스터가 없으므로 그때 다 나왔다고 보지 않는다.
    //
    // 사용 예(1초에 clustersPerSecond개):
    //   if (label.IsTextPending()) { return; }
    //   shown = math::Min(shown + deltaSeconds * clustersPerSecond, total);
    //   label.SetRevealedClusters(static_cast<usize>(shown));
    //   ...                                   // 다 나왔거나 건너뛰면
    //   label.SetRevealedClusters({});
    void SetRevealedClusters(Optional<usize> count) noexcept;
    // SetRevealedClusters로 준 값이다(비면 모두).
    Optional<usize> RevealedClusters() const noexcept;
    // 논리 클러스터 하나가 드러났는지다(말줄임으로 숨은 것은 보지 않는다).
    bool IsClusterRevealed(usize cluster) const noexcept;
    // 아직 드러나지 않은 클러스터가 있는지다.
    bool IsPartlyRevealed() const noexcept;
    // 켜면 잘렸을 때만 글자 전체를 담은 글자 툴팁을 띄운다(UE보다 개선 — UE는 잘린 글자를 볼
    // 방법이 없다). 묶이지 않은 레이블은 이미 shaping한 결과를 복사하므로 다시 shaping하지 않는다.
    // 묶인 레이블은 같은 문구·양식·변환으로 묶은 레이블이라, 열린 채 언어·글꼴 언어가 바뀌어도
    // 따라간다(Docs/Design/Localization 9.3절 LZ3f4). 끄면 이 레이블의 툴팁 factory를 지운다(다른
    // 툴팁과 함께 쓰지 않는다).
    Result<void> SetFullTextToolTip(bool enabled) noexcept;
    // 글자 전체를 담은 툴팁(복사한 레이블 — 툴팁 줄바꿈 폭)을 만든다. 잘리지 않았거나 아직 드러내는
    // 중이면(SetRevealedClusters — 남은 글자가 미리 보이지 않게) NotFound다.
    // 글자를 감싼 요소(RichText)가 자기 툴팁 칸에서 쓴다(27.9절).
    Result<SharedPtr<Element>> MakeFullTextToolTip() noexcept;
    // 글자 색이다(UE STextBlock ColorAndOpacity). 기본은 부모 전경색
    // 상속(ColorSource::Foreground)이라 버튼 안의 레이블은 버튼 상태 전경색을 따른다. LinearColor는
    // 지정 색(ColorRef::Specified)이다.
    void SetColor(LinearColor color) noexcept;
    void SetColor(ColorRef color) noexcept;
    ColorRef GetColor() const noexcept;
    StringView GetText() const noexcept;
    Text DefaultAccessibleText() const noexcept override;
    // 편집 컨트롤은 셰이퍼가 확정한 클러스터 경계와 실제 줄 위치를 함께 사용한다.
    const text::TextLayoutModel& Layout() const noexcept;
    // 셰이핑한 논리 순서의 원본이다. 리치 텍스트는 이 경계를 유지하면서 클러스터별 스타일을
    // 입힌다. 반환된 뷰는 다음 SetShapedText 호출까지 유효하다.
    Span<const text::TextCluster> ShapedClusters() const noexcept;
    Span<const LabelGlyph> ShapedGlyphs() const noexcept;
    float LineHeight() const noexcept;
    // 문단 기준선이다(SetShapedText의 baseline — 0이면 LineHeight).
    float Baseline() const noexcept;
    bool IsRightToLeft() const noexcept;

    // 말줄임 중이면 그리는 자리(VisibleRuns의 이동량)로 판정한다.
    usize HitText(Vec2 localPosition) const noexcept;
    Result<Vec2> CaretPosition(usize byteOffset, bool trailing) const noexcept;

    Result<void> TryAddChild(const SharedPtr<Element>& child) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

    // text를 이 레이블에 묶는다(Docs/Design/Localization 9.2a절). 레이블이 Text·shaper·글꼴 양식을
    // 쥐고, 호스트의 해석 문맥이 바뀌면(언어 전환) 다음 측정 전에 스스로 다시 풀어 셰이핑한다. 바로
    // 한 번 셰이핑한다(같은 shaper·양식으로 다시 묶었고 푼 글자가 지금 글자와 같으면 건너뛴다):
    // 트리에 붙어 호스트에 문맥이 있으면 그 문맥으로, 아니면 원문 문맥으로
    // 잠정 셰이핑하고 첫 측정(그리기 전)에 호스트 문맥으로 다시 푼다. 묶인 채 문맥 없는 호스트에서
    // 측정되면 Fatal이다(공급자 없는 호스트는 없다 — Localization 8.3절). 잠정 글자는 그려지면 안
    // 된다: 트리 밖 레이블은 owner가 그리기 전에 RefreshText를 불러야 하고, 안 부른 채 OnPaint가
    // 불리면 Fatal이다. SetShapedText(그래서 TextShaper::Shape)가 성공하면 묶음이 풀린다. shaper는
    // 레이블이 쥔다.
    // 오류: 빈 text·null shaper·유한하지 않거나 0 이하인 style.size·유한하지 않은 style.skew·무효
    // style.outline InvalidArgument. 셰이핑 뒤 외곽선을 넣다 다시 배치가 실패하면(할당) Error
    // 로그와 그 오류이고, 새 글자·묶음은 남되 외곽선은 이전 값이다(쥔 FontStyle은 새 값이라 다음
    // RefreshText가 다시 넣는다). 해석
    // 실패(한도 초과)는 Error 로그와 그 오류이고 레이블은 원문 패턴(Text::SourcePattern —
    // `{Count}`가 보인다)을 보이며 묶음은 남는다(다음 문맥 바뀜에 다시 푼다). 셰이핑 오류(또는
    // 보일 패턴이 없는 해석 실패)는 Error 로그와 그 오류이고 레이블은 이전 묶음과 이전 글자를
    // 그대로 가진다.
    //
    // 사용 예:
    //   auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    //   (void)label.Value()->BindText(Loc("Menu.File", "File"), shaper, style);
    Result<void> BindText(const Text& text, SharedPtr<TextShaper> shaper,
                          const FontStyle& style) noexcept;
    // 묶인 문구를 context로 다시 푼다. 트리 밖에서 owner가 직접 그리거나 붙이지 않고 재는 레이블은
    // 측정 훅(ApplyTextContext)을 받지 않으므로 owner가 자기 ApplyTextContext에서 부른다. 푼 글자가
    // 지금 글자와 같으면 셰이핑하지 않는다. 묶이지 않았으면 아무것도 하지 않는다. 부르면 잠정
    // 표시가 지워진다(그려도 된다). 오류: 무효 context InvalidArgument. 해석 실패는 BindText처럼
    // 원문 패턴을 보이고, 셰이핑 실패는 Error 로그와 함께 이전 글자를 둔다 — 어느 쪽이든 묶음은
    // 남는다.
    Result<void> RefreshText(const TextContextSnapshot& context) noexcept;
    // value를 묶지 않고 fontSize의 보통 양식(Regular·자간 0)으로 셰이핑한다(shaper.Shape — owner가
    // 트리 밖에서 그리는 값 레이블: 차트 눈금·상자 글자). 같은 shaper로 같은 크기·같은 글자를
    // 셰이퍼 세대(TextShaper::ShapingGeneration)가 그대로일 때 이미 보이면 셰이핑하지 않는다 — 값이
    // 자주 바뀌는 레이블을 매번 불러도 비용이 없고, 글꼴 언어가 바뀌면 같은 글자도 새 글리프로 다시
    // 셰이핑한다(Docs/Design/Localization 9.3절 LZ3f4). 다른 경로(SetShapedText·BindText)로 글자를
    // 바꾸면 기억이 지워진다. 묶여 있었으면 묶음이 풀린다(SetShapedText와 같다). 트리 안 레이블은
    // 이것 대신 BindText(Text::FromValue(value))로 묶는다(언어가 바뀌면 스스로 다시 셰이핑한다).
    // 오류: shaper.Shape의 오류(실패는 기억하지 않는다 — 다음 호출이 다시 셰이핑한다). Text::
    // FromValue 할당 실패는 OutOfMemory다.
    //
    // 사용 예:
    //   (void)label.ShapeValue(*shaper, "12.5 ms", fontSize);
    Result<void> ShapeValue(TextShaper& shaper, StringView value, float fontSize) noexcept;
    // BindText로 묶인 문구가 있으면 참이다.
    bool IsTextBound() const noexcept;
    // BindText로 묶인 문구다(Docs/Design/Localization 7.8절 키 보기 — 레이블이 보이는 글자의 키와
    // 상태를 찾는다). 묶이지 않았으면 빈 Text다. 다음 BindText·SetShapedText·ShapeValue까지
    // 유효하다(오래 쥐려면 Clone한다).
    //
    // 사용 예:
    //   Array<Text> parts(allocator);
    //   (void)CollectTextKeyParts(label.BoundText(), parts, TextKeyViewMaxParts);
    const Text& BoundText() const noexcept;
    // 묶인 글자를 보일 때의 대소문자 변환이다(UE STextBlock::SetTransformPolicy — Docs/Design/
    // Localization 9.2b절 LZ2b3). 묶인 Text를 풀 때마다 푼 결과에 적용하므로 언어가 바뀌어도
    // 유지된다. 묶이지 않은 글자(SetShapedText로 직접 준 글자)에는 적용하지 않는다 — 다음
    // BindText부터 적용된다. 묶여 있으면 BindText처럼 바로 다시 셰이핑한다(붙은 호스트에 문맥이
    // 있으면 그 문맥, 아니면 잠정 — 트리 밖 레이블은 owner가 다시 RefreshText를 불러야 한다). 오류:
    // BindText와 같다 — 셰이핑 실패면 이전 정책과 이전 글자를 그대로 둔다.
    //
    // 사용 예:
    //   (void)heading->SetTransformPolicy(TextTransformPolicy::ToUpper);
    Result<void> SetTransformPolicy(TextTransformPolicy policy) noexcept;
    TextTransformPolicy GetTransformPolicy() const noexcept;

protected:
    void ApplyTextContext(const UiHostServices& host) noexcept override;

private:
    // 새 글자를 받으며 앞 글자의 글꼴 사용권과 ShapeValue의 기억을 버린다. 셰이핑 밖에서 바꾼
    // 글자면 묶음도 버린다(SetShapedText·SetPendingText 공용).
    void ForgetTextOrigin() noexcept;
    // 묶인 문구를 context로 풀어 셰이핑한다(force면 같은 글자여도 셰이핑한다). shown은 레이블이
    // context로 푼 글자(또는 원문 패턴)를 보이게 되면 참이다 — 셰이핑 실패나 보일 패턴이 없는
    // 해석 실패면 거짓이고 레이블은 이전 글자를 가진다.
    Result<void> ShapeBound(const TextContextSnapshot& context, bool force, bool& shown) noexcept;
    // 붙은 호스트에 문맥이 있으면 그 문맥으로, 아니면 원문 문맥으로 잠정 셰이핑하고 보이게 되면
    // 잠정 표시와 적용 기록을 맞춘다(BindText·SetTransformPolicy 공용).
    Result<void> ShapeBoundForHost(bool force, bool& shown) noexcept;
    // 글꼴을 기다리던 글자를 셰이퍼에 넘기기 전에 error로 실패했다. 다시 시도할 수 있으면 다음
    // 프레임에 다시 하게 한다(TextShaper::RequestReshape).
    void RetryPendingText(TextShaper& shaper, ErrorCode error) const noexcept;

    // 말줄임 표지 하나의 자리다(줄 번호와 x). cluster는 표지가 대신하는 첫 논리 클러스터다(그
    // 차례가 되어야 표지를 그린다 — SetRevealedClusters).
    struct MarkerPlace {
        usize line = 0;
        float x = 0;
        usize cluster = 0;
    };

    Result<void> Reflow(Span<const text::TextCluster> clusters, Span<const LabelGlyph> glyphs,
                        float width, float lineHeight, text::TextAlignment alignment,
                        bool rightToLeft, float alignmentWidth, text::TextWrapPolicy policy,
                        const text::ParagraphMetrics& metrics, Vec4 inkMargin,
                        float baseline) noexcept;
    Result<void> ReflowCurrent() noexcept;
    // 지금 배치 영역으로 말줄임 표(visibleRuns_·markers_)를 다시 만든다(Arrange — 27.9절).
    Result<void> PlanElision() noexcept;
    // 폭 width를 넘는 줄의 끝을 흐리는 표를 만든다(TextOverflow::Fade). 흐린 클러스터는 저마다 한
    // 구간이다.
    Result<void> PlanFade(float left, float width, usize visibleLines) noexcept;
    // 줄의 클러스터 중 visibleRuns_[firstRun..]에 없는 첫 논리 클러스터다. 모두 보이면 그 줄 다음
    // 클러스터다.
    usize FirstElidedCluster(const text::TextLine& line, usize firstRun) const noexcept;

    // 구간별 그리기 단계다. 단계마다 모든 줄·구간을 그린 뒤 다음 단계로 간다(다음 줄 외곽선이
    // 윗줄 채움을 덮지 않게 — 45.2절 7항).
    enum class SpanPhase : uint8 {
        // 바탕 highlight·선택 바탕
        Background,
        // 글자 외곽선
        Outline,
        // 글리프·밑줄·취소선
        Content
    };

    Result<void> PaintOverflow(PaintList& list, int32 layer) const noexcept;
    // 줄의 시각 구간 [first, first + count)에서 드러난 이어진 조각마다 visit(first, count)을 부른다
    // (모두 드러났으면 구간 전체 한 번). visit의 첫 실패에서 멈춘다.
    template <typename Visit>
    Result<void> VisitRevealed(const text::TextLine& line, usize first, usize count,
                               Visit&& visit) const noexcept;
    // 줄의 시각 구간에서 드러난 글리프의 그림자를 그린다(geometry는 그림자 offset을 더한 자리).
    Result<void> PaintShadowSpan(PaintList& list, const Geometry& geometry,
                                 const text::TextLine& line, usize first, usize count,
                                 LinearColor tint, int32 layer) const noexcept;
    // 줄의 시각 구간 [first, first + count)에서 드러난 조각의 phase 단계를 그린다. area는 이동량을
    // 더한 레이블 영역이고, opacity는 그 조각의 모든 색에 곱한다.
    Result<void> PaintSpan(PaintList& list, const Geometry& area, int32 layer,
                           const text::TextLine& line, usize first, usize count, LinearColor color,
                           float opacity, SpanPhase phase) const noexcept;
    // PaintSpan의 조각 하나다(모두 드러난 구간).
    Result<void> PaintRevealedSpan(PaintList& list, const Geometry& area, int32 layer,
                                   const text::TextLine& line, usize first, usize count,
                                   LinearColor color, float opacity,
                                   SpanPhase phase) const noexcept;
    // 선택 바탕을 그린다(바탕 highlight 다음, 글리프 앞 — 27.8절).
    Result<void> PaintSelection(PaintList& list, const Geometry& area, int32 layer,
                                const text::TextLine& line, usize firstIndex, usize count,
                                float opacity) const noexcept;
    Result<void> PaintHighlights(PaintList& list, const Geometry& area, int32 layer,
                                 const text::TextLine& line, usize first, usize count,
                                 float opacity) const noexcept;
    Result<void> PaintGlyphSpans(PaintList& list, const Geometry& area, int32 layer,
                                 const text::TextLine& line, usize first, usize count,
                                 LinearColor color, float opacity) const noexcept;
    // glyphs의 그림자를 tint로 그린다. geometry는 그림자 offset을 더한 자리다. 그림자에 외곽선을
    // 쓰면 외곽선 글리프로 그리고, 채움 분리일 때만 채움 글리프도 그린다(45.2절 9항).
    Result<void> PaintShadowGlyphs(PaintList& list, const Geometry& geometry,
                                   Span<const PaintGlyph> glyphs, LinearColor tint,
                                   int32 layer) const noexcept;
    // glyphs의 외곽선을 외곽선 색으로 그린다(외곽선이 없으면 아무것도 하지 않는다).
    Result<void> PaintOutlineGlyphs(PaintList& list, const Geometry& geometry,
                                    Span<const PaintGlyph> glyphs, float opacity,
                                    int32 layer) const noexcept;
    PaintGlyphOutline RasterOutline() const noexcept;
    Result<void> PaintDecorations(PaintList& list, const Geometry& area, int32 layer,
                                  const text::TextLine& line, usize first, usize count,
                                  float opacity) const noexcept;
    // 클러스터별 색·바탕이 있어 구간마다 나눠 그려야 하는지다.
    bool HasClusterPaint() const noexcept;
    float ParagraphBaseline() const noexcept;
    // 지금 그림자·외곽선이 차지하는 문단 여백(왼쪽·위·오른쪽·아래)이다(45.2절 4항 — 배치·재기·
    // 말줄임이 같은 값을 쓴다).
    Vec4 CurrentInkMargin() const noexcept;

    Allocator& allocator_;
    String source_;
    Array<text::TextCluster> clusters_;
    Array<LabelGlyph> glyphs_;
    text::TextLayoutModel layout_;
    Array<PaintGlyph> positioned_;
    Array<usize> visualGlyphStarts_;
    SharedPtr<TextLabel> ellipsisMarker_;
    TextOverflow overflow_ = TextOverflow::Clip;
    bool fullTextToolTip_ = false;
    Array<LabelDecoration> decorations_;
    // 선택 바탕 구간·색·불투명도다(27.8절).
    usize selectionBegin_ = 0;
    usize selectionEnd_ = 0;
    ColorRef selectionColor_{ColorSource::Foreground};
    float selectionOpacity_ = 1;
    text::ParagraphMetrics metrics_{};
    Vec2 shadowOffset_{};
    LinearColor shadowColor_{0, 0, 0, 0};
    FontOutline outline_{};
    bool underline_ = false;
    bool strikeThrough_ = false;
    ColorRef color_{ColorSource::Foreground};
    text::TextWrapPolicy policy_ = text::TextWrapPolicy::WordOrCluster;
    float minDesiredWidth_ = 0;
    float wrapWidth_ = 0;
    float allottedWidth_ = 0;
    bool autoWrap_ = false;
    bool identifierBreaks_ = false;
    float lineHeight_ = 0;
    float baseline_ = 0;
    text::TextAlignment alignment_ = text::TextAlignment::Left;
    bool rightToLeft_ = false;
    Array<LabelVisibleRun> visibleRuns_;
    Array<MarkerPlace> markers_;
    bool elided_ = false;
    // 글꼴을 기다리는 글자다(SetPendingText).
    bool textPending_ = false;
    // 글자가 쓰는 글꼴 에셋의 사용권이다(호스트 기본 글꼴만 쓰면 비어 있다).
    Array<SharedPtr<FontUse>> fontUses_;
    // 표지의 글꼴을 기다리느라 말줄임하지 못했다. 표지가 준비되면 다시 배치한다.
    bool elisionWaitsForMarker_ = false;
    // 그리는 클러스터 수다(비면 모두 — SetRevealedClusters).
    Optional<usize> revealed_{};
    // BindText로 묶은 문구·shaper·글꼴 양식이다(묶이지 않았으면 boundText_가 비어 있다).
    Text boundText_;
    SharedPtr<TextShaper> boundShaper_;
    FontStyle boundStyle_{};
    // 묶은 글자(또는 ShapeValue 값)를 마지막으로 셰이핑한 셰이퍼 세대다(TextShaper::
    // ShapingGeneration — 다르면 같은 글자도 다시 셰이핑한다).
    uint64 shapedGeneration_ = 0;
    // ShapeValue로 지금 글자를 셰이핑한 shaper(비교에만 쓴다)와 글꼴 크기다. 다른 경로로 글자가
    // 바뀌면 null이다.
    const TextShaper* valueShaper_ = nullptr;
    float valueSize_ = 0;
    // 묶인 글자를 보일 때의 대소문자 변환이다.
    TextTransformPolicy transformPolicy_ = TextTransformPolicy::None;
    // 묶인 문구를 셰이핑하는 동안 참이다(그동안의 SetShapedText는 묶음을 풀지 않는다).
    bool shapingBound_ = false;
    // 원문 문맥으로 잠정 셰이핑한 뒤 아직 호스트(또는 owner) 문맥으로 풀지 않았으면 참이다(그
    // 동안 OnPaint는 Fatal이다).
    bool provisional_ = false;
};

} // namespace rocks::ui
