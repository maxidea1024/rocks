#pragma once

#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Inspector/FieldHandle.h>
#include <Inspector/InspectorValueEditors.h>
#include <Localization/Loc.h>
#include <UiCore/StackLayout.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Numeric/NumericKind.h>
#include <UiFramework/Numeric/NumericUnitOptions.h>

namespace rocks::ui {
class Button;
class Element;
class NumericEntryBox;
class TextShaper;
class VectorInputBox;
} // namespace rocks::ui

namespace rocks::editor {

// 값 칸 작은 아이콘 단추의 아이콘 크기다(격자 행 단추와 같다 — PropertyGrid 행 아이콘).
inline constexpr Vec2 InspectorValueIconSize{12, 12};

// 값 칸 안쪽 칸과 아이콘 단추 사이 여백이다.
inline constexpr float InspectorValueButtonGap = 2.0f;

// 값 칸 뒤에 붙는 작은 아이콘 단추다(UE PropertyCustomizationHelpers MakeClearButton·
// MakeUseSelectedButton·MakeBrowseButton): SimpleButton 모양, 아이콘 icon(전경색), 툴팁 toolTip,
// 누르면 onClicked. 켜고 끄기는 부르는 쪽 몫이다. 오류: 할당·스타일·툴팁 실패.
Result<SharedPtr<ui::Button>> MakeValueIconButton(const InspectorValueArgs& args,
                                                  ui::VectorImageKey icon, const Text& toolTip,
                                                  Delegate<void()>&& onClicked) noexcept;

// 값 칸 인자 없이 만드는 같은 단추다(공개 에셋 칸 InspectorObjectEntryBox — 29장 ST6d5). shaper는
// 툴팁 글자용이다.
Result<SharedPtr<ui::Button>> MakeValueIconButton(Allocator& allocator,
                                                  const SharedPtr<ui::TextShaper>& shaper,
                                                  ui::VectorImageKey icon, const Text& toolTip,
                                                  Delegate<void()>&& onClicked) noexcept;

// 값 칸 단추가 지금 켜졌는지다(다시 보이기마다 묻는다).
using InspectorButtonEnabled = bool (*)(const FieldHandle& handle) noexcept;

// 안쪽 칸 inside(비면 없음 — 남은 폭을 채운다) 뒤에 단추 button을 둔 줄이다. 다시 보이기는 안쪽 칸
// 위임을 부르고, enabled가 있으면 단추 켜짐을 다시 정한다(만들 때도 정한다 — null이면 부르는 쪽
// 몫). alignment는 단추의 세로 자리다. 오류: 할당·배치 실패.
Result<InspectorValueCell> MakeButtonRow(const InspectorValueArgs& args,
                                         InspectorValueCell&& inside,
                                         const SharedPtr<ui::Element>& button,
                                         ui::StackAlignment alignment,
                                         InspectorButtonEnabled enabled) noexcept;

// 콤보 비우기·빈 값 항목 글이다(UE 클래스·struct·참조 고르기와 SCulturePicker의 LOCTEXT "None").
inline constexpr TextLiteral InspectorComboNoneText = Loc("Inspector.Combo.None", "None");

// 대상마다 값이 다를 때 값 칸에 보이는 문구다(UE PropertyEditorConstants::DefaultUndeterminedText).
inline constexpr TextLiteral InspectorMultipleValuesText =
    Loc("Inspector.MultipleValues", "Multiple Values");

// 고름이 없는 콤보 머리에 보일 글이다: 대상마다 값이 다르면 "Multiple Values", 아니면 빈 Text다.
Text InspectorEmptyComboText(const InspectorValueArgs& args) noexcept;

// PropertyBag 행의 읽기 전용 요약이다(Docs/Design/ReflectionExtensions.ko.md 28.6절 B9n4b — Count는
// 서술 수, 묶음 편집기는 StateTree 편집 단계). 검색 글자는 이 원문이다.
inline constexpr TextLiteral InspectorPropertyBagSummaryText =
    Loc("Inspector.PropertyBag.Summary", "PropertyBag ({Count})");

// 값 칸 공장들이 함께 쓰는 변환·제출이다(Docs/Design/RocksStrata 29.4절 4). 헤드리스 시험이 위젯
// 없이 이것을 본다.

// 숫자 칸으로 보이는 값 종류인지다(정수 8종·실수 2종).
bool IsNumericValueKind(ValueKind kind) noexcept;

// 값 종류의 숫자 칸 형식이다(숫자 종류가 아니면 Double).
ui::NumericKind NumericKindOf(ValueKind kind) noexcept;

// 필드 Units의 숫자 칸 단위다(29장 ST6c1 세부 6): 저장 단위 = Units, FixedUnits면 표시 단위도 그
// 단위, 아니면 크기 맞춤(편집기 표시 단위 설정은 29.7절 후속). Units가 없거나 field가 null이면 단위
// 없음(Unspecified)이다.
ui::NumericUnitOptions FieldUnitOptions(const FieldSchema* field) noexcept;

// 숫자 칸의 범위·끌기 범위·Step·지수다(EditorMetadata 2.3절).
struct InspectorNumberLimits {
    Optional<double> minimum;
    Optional<double> maximum;
    // 양 끝이 다 정해졌을 때만 있다(범위 슬라이더).
    Optional<double> sliderMinimum;
    Optional<double> sliderMaximum;
    Optional<double> step;
    double sliderExponent = 0.0;
};

// handle 행의 kind 숫자에 적용되는 범위다: 경로에 있는 모든 필드의 범위를 겹친다(편집 명령이
// 자르는 것과 같은 규칙 — 칸의 수와 저장 값이 어긋나지 않는다). 끝을 뺀 범위(ExclusiveMin·Max)는
// 그 안쪽 첫 값이 끝이다. 끌기 범위·Step·지수는 정한 필드 가운데 가장 안쪽 것이다. 경로를 풀지
// 못하면 잎 필드 메타만 본다(그 행은 쓰기도 거절된다).
InspectorNumberLimits NumberLimitsOf(const FieldHandle& handle, ValueKind kind,
                                     Allocator& allocator) noexcept;

// limits를 칸에 건다. 값을 보이기 전에 부른다. 오류: 칸이 거절한 범위.
Result<void> ApplyNumberLimits(ui::NumericEntryBox& entry,
                               const InspectorNumberLimits& limits) noexcept;

// 벡터 칸의 모든 성분에 건다(struct 필드의 범위는 성분마다 — UE FMathStructCustomization).
Result<void> ApplyNumberLimits(ui::VectorInputBox& box,
                               const InspectorNumberLimits& limits) noexcept;

// value(숫자 종류)의 수다. 숫자 종류가 아니면 빈 값이다.
Optional<double> FieldNumber(const FieldValue& value) noexcept;

// number를 kind 값으로 out에 둔다(형식으로 반올림·범위 자르기 — RoundToNumericKind). 오류:
// 유한하지 않은 수 InvalidArgument, 숫자 종류가 아님 TypeMismatch.
Result<void> NumberToField(ValueKind kind, double number, FieldValue& out) noexcept;

// enum 콤보 선택지다: 숨김이 아닌 열거자의 표시 이름(표시 이름이 없으면 도구 이름의 기본 표시
// 이름)과 값, 선언 순서.
struct InspectorEnumOptions {
    explicit InspectorEnumOptions(Allocator& allocator) noexcept
        : views(allocator), values(allocator), texts(allocator), helps(allocator) {
    }

    // 선택지 원문 표시 이름(선택지 값·EnableIf 대조)이다. texts[i].SourcePattern()을 가리킨다 —
    // texts가 바뀌기 전까지 유효하다.
    Array<StringView> views;
    Array<int64> values;
    // 선택지 표시 문구다(EnumeratorDisplayName — 콤보 labelFor, Docs/Design/Localization 6.2절
    // LZ5a3b2).
    Array<Text> texts;
    // 선택지 도움말 문구다(EnumeratorHelp — 없으면 빈 Text, 콤보 toolTipFor, Docs/Design/
    // Localization 6.2절 LZ5a3b3). texts와 같은 색인이다.
    Array<Text> helps;

    // value의 선택지 번호다(없으면 -1).
    int32 IndexOf(int64 value) const noexcept;
};

// schema의 선택지를 out에 채운다(Hidden 열거자는 뺀다). 오류: 할당 실패, 열거자 표시 이름·도움말
// Text 오류(EnumeratorDisplayName·EnumeratorHelp).
Result<void> BuildEnumOptions(const EnumSchema& schema, InspectorEnumOptions& out) noexcept;

// value가 Hidden 열거자의 값이면 그 표시 이름이다. 선택지에 없는 값이 이미 적혀 있을 때 콤보가 빈칸
// 대신 보인다(고를 수는 없다). Hidden 열거자가 아니면 빈 Text다. 오류: 표시 이름 Text 오류.
//
// 사용 예:
//   auto hidden = HiddenEnumeratorText(schema, value.signedInteger);
//   if (hidden && !hidden.Value().IsEmpty()) { (void)combo.SetEmptyText(hidden.Value()); }
Result<Text> HiddenEnumeratorText(const EnumSchema& schema, int64 value) noexcept;

// 형 콤보 선택지 index의 표시 문구다(TextComboBox labelFor — 29장 ST6 리뷰): hasNone이고 0번이면
// "None"(번역한다 — UE LOCTEXT "None"), 나머지는 후보의 타입 표시 이름 Text 복제다(Docs/Design/
// Localization 6.2절 LZ5a3b2). 범위 밖이면 무효 Text다(콤보가 그 칸을 만들지 않는다).
Text InspectorTypeComboText(Span<const InspectorTypeChoice> choices, usize index,
                            bool hasNone) noexcept;

// handle 호출 오류를 Warning 한 줄로 알린다(action은 "edit"·"drag" 같은 동사 — 필드 이름과 오류).
void WarnHandleError(const FieldHandle& handle, StringView action, ErrorCode error) noexcept;

// parent(struct 행)의 멤버 member 값을 숫자로 읽는다. 대상마다 다르거나 읽지 못하거나 숫자 멤버가
// 아니면 빈 값이다(값 칸은 그 성분을 "Multiple Values"로 보인다).
Optional<double> ReadMemberNumber(const FieldHandle& parent, StringView member,
                                  Allocator& allocator) noexcept;

// handle에 value를 쓴다(Set). handle 오류(읽기 전용·없는 행 등)는 Warning이다 — 명령 결과는
// 원본이 이미 알렸다.
void SubmitValue(const FieldHandle& handle, const FieldValue& value) noexcept;

// 글 text를 handle 행(String·Name)의 값으로 out에 둔다(Name은 이름 pool에 넣는다). 오류: 글 행이
// 아님 TypeMismatch, 이름 만들기·할당 실패.
Result<void> TextToField(const FieldHandle& handle, StringView text, FieldValue& out) noexcept;

// 숫자 칸 끌기 상태다(행 콜백들이 함께 쥔다 — SharedPtr). 끌기 시작 값과 같은 값으로 끝나면
// 기록을 남기지 않고 취소한다(SpinBox의 Esc 취소도 시작 값으로 끝난다).
struct InspectorNumericEdit {
    FieldHandle handle;
    ValueKind kind = ValueKind::Opaque;
    double start = 0;
    // 콜백의 임시 값 allocator다(행 allocator — 행이 콜백보다 오래 산다).
    Allocator* allocator = nullptr;

    // 숫자 칸 사건들이다(NumericEntryBox 콜백이 부른다).
    void BeginDrag() noexcept;
    void Changed(double number) noexcept;
    void Committed(double number) noexcept;
};

} // namespace rocks::editor
