#include <SkeletonView/ViewportDigits.h>

#include <Core/Text/String.h>
#include <Localization/CultureRules.h>

namespace rocks::editor {

Text ViewportDigits(Allocator& allocator, double value) noexcept {
    TextNumber number = TextNumber::Real(value);
    number.minFractionDigits = number.maxFractionDigits;
    String digits(allocator);
    CultureRules::Root().FormatNumber(number, true, digits);
    return Text::FromValue(digits.View());
}

} // namespace rocks::editor
