#pragma once

#include <Core/Text/StringView.h>
#include <ToolElements/Filtering/TextFilterComparison.h>
#include <ToolElements/Filtering/TextFilterTextMode.h>

namespace rocks::ui {

// 필터 식이 평가하는 항목이다(Docs/Design/UiToolkit 41.1절 — UE ITextFilterExpressionContext).
// 비교는 TextFilterCompareText·TextFilterCompareValue(TextFilterCompare.h — ASCII 대소문자 무시,
// 수끼리는 수 비교)로 하면 UE와 같다.
//
// 사용 예:
//   class AssetTarget final : public TextFilterTarget {
//       bool TestText(StringView value, TextFilterTextMode mode) const noexcept override {
//           return TextFilterCompareText(asset_.name, value, mode);
//       }
//       bool TestKey(StringView key, StringView value, TextFilterComparison comparison,
//                    TextFilterTextMode mode) const noexcept override {
//           return EqualsIgnoringAsciiCase(key, "Type") &&
//                  TextFilterCompareValue(asset_.type, value, comparison, mode);
//       }
//   };
class TextFilterTarget {
public:
    virtual ~TextFilterTarget() noexcept = default;
    // 기본 글자(이름 등)가 value와 mode로 맞는가다(UE TestBasicStringExpression).
    virtual bool TestText(StringView value, TextFilterTextMode mode) const noexcept = 0;
    // key 값을 value와 comparison·mode로 비교한다(UE TestComplexExpression). 모르는 키는 거짓이다
    // (NOT은 그 결과를 뒤집는다 — UE와 같다).
    virtual bool TestKey(StringView key, StringView value, TextFilterComparison comparison,
                         TextFilterTextMode mode) const noexcept = 0;
};

} // namespace rocks::ui
