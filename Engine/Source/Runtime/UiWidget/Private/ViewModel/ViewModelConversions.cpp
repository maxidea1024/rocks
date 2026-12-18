#include <UiWidget/ViewModel/ViewModelConversions.h>
#include <UiWidget/ViewModel/ViewModelConversions.generated.h>

#include <Localization/Loc.h>

namespace rocks::ui {

ViewModelConversions::ViewModelConversions(Allocator& allocator) noexcept
    : ViewModelConversionLibrary(allocator) {
}

bool ViewModelConversions::Not(bool value) noexcept {
    return !value;
}

WidgetVisibility ViewModelConversions::BoolToVisibility(bool value, WidgetVisibility whenTrue,
                                                        WidgetVisibility whenFalse) noexcept {
    return value ? whenTrue : whenFalse;
}

Text ViewModelConversions::IntToText(int32 value) noexcept {
    return Text::Integer(value);
}

Text ViewModelConversions::FloatToText(float value) noexcept {
    return Text::Format(Invariant("{Value}"), {{"Value", value}});
}

} // namespace rocks::ui
