#pragma once

#include <Core/Containers/Span.h>
#include <Localization/Text.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Text/ParagraphShapeOptions.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShapeRun.h>

namespace rocks::ui {

// 화면의 언어·글꼴·아틀라스에 맞춰 글자를 셰이핑한다(Docs/Design/UiToolkit 21.2절). 셰이핑이 어느
// 글꼴·아틀라스에 묶이는지는 호스트가 정하므로, Element(편집 텍스트)와 Widget(WidgetTree)이 같은
// 인터페이스를 받는다. 구현은 Text를 현재 로캘로 해석한 뒤 TextLabel::SetShapedText로 클러스터와
// 글리프를 한 번에 넘긴다. 실패한 호출은 레이블에 이전 문자열과 글리프를 함께 남겨야 한다.
//
// 글꼴 에셋(FontStyle::font)을 아직 읽는 중이면 셰이퍼는 TextLabel::SetPendingText를 부르고 성공을
// 돌려준다(오류도 로그도 아니다 — Docs/Design/UiToolkit 53.21.4절). 준비되면 ShapingGeneration이
// 오르고, 묶인 레이블은 스스로 다시 셰이핑한다. 셰이퍼를 직접 불러 채운 레이블은 부른 쪽이 세대를
// 보고 다시 셰이핑한다. 에셋 글꼴을 쓴 셰이퍼는 레이블에 사용권도 준다(TextLabel::HoldFontUses).
//
// 사용 예:
//   class GameShaper final : public TextShaper { ... };
//   tree.SetTextShaper(shaper);
class ROCKS_UIFRAMEWORK_API TextShaper {
public:
    virtual ~TextShaper() noexcept = default;
    virtual Result<void> Shape(TextLabel& label, const Text& text, float fontSize) noexcept = 0;
    // 이미 푼 글자 resolved를 style(글꼴·크기·자간)로 셰이핑해 label에 넘긴다(Docs/Design/
    // Localization 9.2a절 — TextLabel::BindText가 언어가 바뀔 때마다 부른다). 기본 구현: style이
    // 기본 양식(Regular·자간 0·skew 0)이면 Shape(label, Text::FromValue(resolved), style.size),
    // 아니면(글꼴 에셋을 골랐을 때도) Unsupported다(조용히 Regular로 바꾸지 않는다 — 글꼴 백엔드가
    // 있는 셰이퍼가 재정의한다). 잘못된 UTF-8은 Fatal이다(FromValue 계약 — resolved는 해석 결과라
    // 늘 유효하다).
    virtual Result<void> ShapeStyled(TextLabel& label, StringView resolved,
                                     const FontStyle& style) noexcept;
    // 글꼴이 섞인 문단(plain — 태그 없는 원문, 인라인 객체 자리는 U+FFFC)을 run대로 셰이핑해
    // label에 넘긴다(Docs/Design/UiToolkit 27.6절 — 공용 text::ShapeParagraphRuns). 클러스터는 모두
    // 글꼴 기준선 값(hasMetrics)을 싣고, 문단 기준선은 options.defaultFont다.
    //
    // 기본 구현: run이 하나이고 글꼴이 셰이퍼 기본(Regular·자간 0)이고 객체가 없으면 Shape로
    // 처리한다. 그 밖은 Unsupported다(조용히 한 글꼴로 바꾸지 않는다 — 글꼴 백엔드가 있는 셰이퍼가
    // 재정의한다). run이 원문을 덮지 않으면 InvalidArgument다.
    virtual Result<void> ShapeRuns(Allocator& allocator, TextLabel& label, StringView plain,
                                   Span<const TextShapeRun> runs,
                                   const ParagraphShapeOptions& options) noexcept;
    // label을 font의 빈 줄로 둔다(글자 없이 줄 높이만 있다 — 빈 편집기의 caret과 높이가 글자가 있을
    // 때와 같게, Docs/Design/UiToolkit 22.5절). 공백 하나를 셰이핑해 재고, 글꼴의 사용권도 label에
    // 준다. 글꼴을 아직 읽는 중이면 label은 준비 중인 빈 글자다(IsTextPending). 셰이핑 실패는 그
    // 오류, 줄 높이가 양의 유한수가 아니면 InvalidArgument이고 label은 그대로다. allocator는 이
    // 호출 동안만 쓴다.
    //
    // 사용 예:
    //   auto empty = shaper->ShapeEmptyLine(allocator, *label, FontStyle{.size = 13});
    //   if (empty && !label->IsTextPending()) { height = label->LineHeight(); }
    Result<void> ShapeEmptyLine(Allocator& allocator, TextLabel& label,
                                const FontStyle& font) noexcept;
    // utf8의 단어 경계 byte 위치를 out에 쓴다(0은 빼고 끝은 넣는다, 오름차순 — text::TextBackend
    // FindBoundaries(Word)와 같은 모양, Docs/Design/UiToolkit 22.4절). 편집 텍스트의 더블클릭 단어
    // 선택이 쓴다. 기본 구현은 문자 부류(공백·문장부호·그 밖)가 바뀌는 곳과 문장부호 하나하나에서
    // 나눈다 — 글꼴 백엔드(ICU)가 있는 호스트는 재정의해 UE FTextBreakIterator와 같은 단어 경계를
    // 준다. 잘못된 UTF-8은 InvalidArgument, 할당 실패는 그 오류다.
    virtual Result<void> FindWordBoundaries(StringView utf8, Array<usize>& out) noexcept;
    // 글리프 선택 규칙의 세대다(Docs/Design/Localization 9.3절 LZ3f1). 글꼴 언어(조합 글꼴의
    // culture 우선 구간)가 바뀌면 오른다. 묶인 레이블은 셰이핑한 세대를 기억하고, 언어가 바뀌어
    // 다시 풀 때 세대가 다르면 푼 글자가 같아도 다시 셰이핑한다(번역 없는 문구·숫자도 새 언어의
    // 글리프로). 기다리던 글꼴 에셋이 준비되거나 바뀔 때도 오른다. 기본 구현은 0이다(글리프 선택이
    // 언어와 무관한 셰이퍼).
    virtual uint64 ShapingGeneration() const noexcept {
        return 0;
    }
    // 다음 프레임 앞에서 ShapingGeneration을 한 번 올려 달라고 한다. 글꼴을 기다리던 글자를 다시
    // 만들다 셰이퍼 밖에서 다시 시도할 수 있는 오류(text::IsRetryableFontError)로 실패했을 때
    // 부른다 — 보이던 글자가 없어 그대로 두면 빈 칸으로 굳는다(Docs/Design/UiToolkit 53.21.5절).
    // 셰이퍼 안의 실패는 셰이퍼가 스스로 한다. 여러 번 불러도 한 번 오른다. 기본 구현은 아무 일도
    // 하지 않는다(글꼴을 기다리지 않는 셰이퍼).
    virtual void RequestReshape() noexcept {
    }
    // boxes가 그리는 이 셰이퍼의 글리프 가운데 아직 거리장의 자리표시이거나 GPU에 올리지 않은 것이
    // 있는지다. 프레임마다 다시 그리지 않고 한 번 그려 남기는 쪽(render target에 그리는 글자)이 그
    // 프레임을 미루는 데 쓴다. 기록한 프레임에 묻는다. 기본 구현은 거짓이다.
    //
    // 사용 예:
    //   if (shaper.HasPendingGlyphs(list.Boxes())) { /* 다음 프레임에 다시 기록한다 */ }
    virtual bool HasPendingGlyphs(Span<const PaintBox>) const noexcept {
        return false;
    }
};

} // namespace rocks::ui
