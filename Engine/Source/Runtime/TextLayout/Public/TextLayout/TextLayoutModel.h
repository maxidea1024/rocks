#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>

namespace rocks::text {

// 셰이퍼가 논리 순서로 넘긴 클러스터다. byteEnd는 UTF-8 원문 안의 끝 위치(미포함)다.
// 강제 줄바꿈은 CRLF도 한 항목으로 넘긴다.
//
// whitespace는 클러스터가 공백 글자뿐인지다(셰이퍼가 text::IsWhitespaceCluster로 정한다 — UE
// FText::IsWhitespace). 줄 끝에 이어진 공백은 줄 폭 맞춤 판정에서 빠져 폭 밖으로 걸치고(UE
// FBreakCandidate::TrimmedWidth — TextLayout.cpp 623행), BiDi 수준을 문단 수준으로 되돌린다(UAX #9
// L1).
//
// hasMetrics면 ascent·descent가 이 클러스터의 기준선 위·아래 높이(px)다(여러 글꼴 문단·인라인
// 객체 — Docs/Design/UiToolkit 27.5절, UE run GetMaxHeight·GetBaseLine). 줄 높이는 그 줄의 최대
// ascent + 최대 descent다. 거짓이면 문단 값(Layout의 baseline·lineHeight)을 쓴다. descent는
// 음수일 수 있다(기준선 위에 뜬 객체). ascent + descent는 0 이상이어야 한다.
//
// spaceLeft·spaceRight는 advance 가운데 글자의 왼쪽·오른쪽에 비운 폭(px)이다(ParagraphRun의
// spaceBefore·spaceAfter). 배치는 advance만 보고, 글자 바탕은 이만큼을 빼고 칠한다.
struct TextCluster {
    usize byteEnd = 0;
    float advance = 0;
    uint8 bidiLevel = 0;
    bool breakAfter = false;
    bool hardBreak = false;
    bool whitespace = false;
    bool hasMetrics = false;
    float ascent = 0;
    float descent = 0;
    float spaceLeft = 0;
    float spaceRight = 0;
};

enum class TextAlignment : uint8 {
    Left,
    Center,
    Right
};

// 긴 단어가 한 줄의 폭을 넘을 때 자를 수 있는 경계를 정한다.
// Word는 셰이퍼가 허용한 줄바꿈 경계만 사용하고, WordOrCluster는 긴 단어도 클러스터 단위로 나눈다.
enum class TextWrapPolicy : uint8 {
    WordOrCluster,
    Word
};

// 문단 여백은 왼쪽·위·오른쪽·아래 순서이며 배치와 히트 테스트가 같은 좌표계를 쓴다.
struct ROCKS_TEXTLAYOUT_API ParagraphMetrics {
    Vec4 margin{};
    float lineHeightScale = 1;
    bool scaleLastLine = true;
    // 참이면 줄 높이 배율로 늘어난 공간을 줄의 위아래에 반씩 둔다(CSS half-leading — Docs/Design/
    // UiToolkit 27.5a절). 글이 상자 안에서 가운데로 보인다. 거짓이면 모두 기준선 아래다(UE).
    // 이때 배율은 문단 글꼴의 줄 높이에만 걸린다(CSS strut). 다른 글꼴과 글 안의 객체는 제 높이
    // 그대로라, 칩이 있는 줄도 옆줄과 높이가 같다.
    bool centersLines = false;

    bool IsValid() const noexcept;
    bool operator==(const ParagraphMetrics&) const noexcept = default;
};

// baseline은 줄 위에서 기준선까지다(줄 높이 배율의 남는 공간은 기준선 아래에 붙고, centersLines면
// 위아래에 반씩 붙는다).
//
// width는 줄 끝 공백까지 모두 든 그리기 폭이다(UE FLineView::Size.X). justifyWidth는 정렬·넘침
// 판정이 쓰는 폭이다: 줄바꿈 폭에서 나뉜 줄(soft line)은 줄 끝 공백을 뺀 폭, 강제 줄바꿈 앞 줄과
// 마지막 줄은 width다(UE FLineView::JustificationWidth — TextLayout.cpp 766–773행, 명시한 끝 공백은
// 보이는 글자다). hangingCount는 soft line 끝에 걸친 공백 클러스터 수다(문단 방향의 시각 끝에
// 놓인다 — UAX #9 L1: LTR 문단이면 오른쪽, RTL 문단이면 왼쪽).
struct TextLine {
    usize byteBegin;
    usize byteEnd;
    usize firstVisual;
    usize visualCount;
    float x;
    float width;
    float y = 0;
    float height = 0;
    float baseline = 0;
    float justifyWidth = 0;
    usize hangingCount = 0;
};

struct VisualCluster {
    usize logicalIndex;
    float x;
    float advance;
    bool rightToLeft;
};

// 문자열 경계와 글리프 폭은 backend가 결정한다. 여기서는 줄별 시각 순서와 좌표를 계산한다.
class ROCKS_TEXTLAYOUT_API TextLayoutModel {
public:
    explicit TextLayoutModel(Allocator& allocator) noexcept;

    // wrapWidth가 0이면 명시적인 줄바꿈만 적용한다. 한 번의 호출은 같은 기본 방향의 단락들이다.
    // alignmentWidth로 줄 정렬에 쓸 공간을 지정한다. 0이면 지정 폭 또는 가장 긴 줄을 쓴다.
    // baseline은 문단 기준선(줄 위에서, 0이면 lineHeight — 글리프가 클러스터 위 기준이다)이고
    // 0 이상 lineHeight 이하다. hasMetrics가 아닌 클러스터와 빈 문단은 ascent = baseline,
    // descent = lineHeight - baseline이다. 빈 줄은 바로 앞 클러스터(강제 줄바꿈)의 값을 쓴다.
    Result<void> Layout(Span<const TextCluster> clusters, float wrapWidth, float lineHeight,
                        TextAlignment alignment, bool rightToLeft, float alignmentWidth = 0,
                        TextWrapPolicy policy = TextWrapPolicy::WordOrCluster,
                        const ParagraphMetrics& metrics = {}, float baseline = 0) noexcept;

    // 원하는 크기다. 폭은 가장 긴 줄의 그리기 폭이고, 줄바꿈 폭이 있는데 그보다 넓으면 줄마다 "끝
    // 공백을 뺀 폭 + 첫 끝 공백"의 최대다(UE GetWrappedSize — SlateEditableTextLayout.cpp
    // 3760–3766행). 여백을 더한다.
    Vec2 DesiredSize() const noexcept;
    // 가장 긴 줄의 그리기 폭(줄 끝 공백 모두) + 좌우 여백이다(UE GetSize().X = DrawWidth — 편집기
    // 스크롤 내용 폭).
    float DrawWidth() const noexcept;
    // 줄마다 정렬 폭(`TextLine::justifyWidth` — soft line 끝에 걸친 공백은 뺀다)의 최대 + 좌우
    // 여백이다. 보이는 글자가 가로로 잘렸는지 볼 때 쓴다(걸친 공백만 넘친 줄은 잘린 것이 아니다).
    float VisibleWidth() const noexcept;
    Span<const TextLine> Lines() const noexcept;
    Span<const VisualCluster> VisualClusters() const noexcept;

    // 줄 밖의 점은 가장 가까운 줄과 클러스터 끝으로 제한한다. 줄은 y로 찾는다(줄 높이가 줄마다
    // 다를 수 있다).
    usize HitTest(Vec2 local) const noexcept;
    // 줄 경계에서 trailing이면 이전 줄, 아니면 다음 줄의 시작 위치를 돌려준다.
    Result<Vec2> CaretPosition(usize byteOffset, bool trailing) const noexcept;

private:
    Allocator* allocator_;
    Array<usize> ends_;
    Array<TextLine> lines_;
    Array<VisualCluster> visual_;
    Vec2 size_{};
    float drawWidth_ = 0;
    float visibleWidth_ = 0;
    bool rightToLeft_ = false;
};

} // namespace rocks::text
