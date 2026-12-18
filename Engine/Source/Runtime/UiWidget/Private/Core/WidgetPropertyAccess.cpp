#include "WidgetPropertyAccess.h"
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Text/EditableTextWidget.generated.h>
#include <UiWidget/Controls/CheckBoxWidget.generated.h>
#include <UiWidget/Controls/ProgressBarWidget.generated.h>
#include <UiWidget/Controls/SliderWidget.generated.h>
#include <UiWidget/Numeric/SpinBoxWidget.generated.h>
#include <UiWidget/Controls/RadialSliderWidget.generated.h>
#include <UiWidget/Controls/ExpandableAreaWidget.generated.h>
#include <UiWidget/Text/TextLabelWidget.generated.h>
#include <UiWidget/Layout/WidgetSwitcherWidget.generated.h>

namespace rocks::ui {

namespace {

template <class Owner, auto Setter>
WidgetPropertyAccess MakeAccess() noexcept {
    return {[](ConstructionContext& stage, ObjectHandle handle, const FieldValue& value,
               Allocator& allocator) noexcept -> Result<void> {
                auto object = stage.GetForWrite<Owner>(handle);
                if (!object) {
                    return Result<void>::Failure(object.Error());
                }

                return ApplyWidgetSetter(*object.Value(), Setter, value, allocator);
            },
            []() noexcept { return WidgetSetter(Setter); }};
}

struct PropertyAccessor {
    TypeId type;
    StringView name;
    WidgetPropertyAccess access;
};
} // namespace

Result<WidgetPropertyAccess> ResolveWidgetProperty(const TypeLease& widget, Guid id) noexcept {
    const auto index = widget.FieldIndex(id);
    if (index == TypeLease::NoField) {
        return Result<WidgetPropertyAccess>::Failure(ErrorCode::NotFound);
    }

    const auto& field = widget.Schema().fields[index];
    const auto name = field.toolName.IsEmpty() ? field.name : field.toolName;
    // ID로 찾은 스키마의 선언 타입과 도구 이름을 엔진의 실제 setter에 대응시킨다.
    // 알 수 없는 속성은 쓰기를 거부해 캐시된 요소와 Object 값이 어긋나지 않게 한다.
    static const PropertyAccessor accessors[] = {
        {GeneratedType<Widget>::Id(), "enabled", MakeAccess<Widget, &Widget::SetEnabled>()},
        {GeneratedType<Widget>::Id(), "visibility",
         MakeAccess<Widget, static_cast<Result<void> (Widget::*)(WidgetVisibility) noexcept>(
                                &Widget::SetVisibility)>()},
        {GeneratedType<Widget>::Id(), "forceVolatile",
         MakeAccess<Widget, &Widget::SetForceVolatile>()},
        {GeneratedType<Widget>::Id(), "renderOpacity",
         MakeAccess<Widget, &Widget::SetRenderOpacity>()},
        {GeneratedType<UserWidget>::Id(), "focusable",
         MakeAccess<UserWidget, &UserWidget::SetFocusable>()},
        {GeneratedType<EditableTextWidget>::Id(), "text",
         MakeAccess<EditableTextWidget, &EditableTextWidget::SetText>()},
        {GeneratedType<EditableTextWidget>::Id(), "fontSize",
         MakeAccess<EditableTextWidget, &EditableTextWidget::SetFontSize>()},
        {GeneratedType<EditableTextWidget>::Id(), "password",
         MakeAccess<EditableTextWidget, &EditableTextWidget::SetPassword>()},
        {GeneratedType<EditableTextWidget>::Id(), "readOnly",
         MakeAccess<EditableTextWidget, &EditableTextWidget::SetReadOnly>()},
        {GeneratedType<CheckBoxWidget>::Id(), "checked",
         MakeAccess<CheckBoxWidget, &CheckBoxWidget::SetChecked>()},
        {GeneratedType<ProgressBarWidget>::Id(), "value",
         MakeAccess<ProgressBarWidget, &ProgressBarWidget::SetValue>()},
        {GeneratedType<ProgressBarWidget>::Id(), "marquee",
         MakeAccess<ProgressBarWidget, &ProgressBarWidget::SetMarquee>()},
        {GeneratedType<SliderWidget>::Id(), "value",
         MakeAccess<SliderWidget, &SliderWidget::SetValue>()},
        {GeneratedType<SpinBoxWidget>::Id(), "value",
         MakeAccess<SpinBoxWidget, &SpinBoxWidget::SetValue>()},
        {GeneratedType<RadialSliderWidget>::Id(), "value",
         MakeAccess<RadialSliderWidget, &RadialSliderWidget::SetValue>()},
        {GeneratedType<ExpandableAreaWidget>::Id(), "expanded",
         MakeAccess<ExpandableAreaWidget, &ExpandableAreaWidget::SetExpanded>()},
        {GeneratedType<TextLabelWidget>::Id(), "text",
         MakeAccess<TextLabelWidget, &TextLabelWidget::SetText>()},
        {GeneratedType<TextLabelWidget>::Id(), "fontSize",
         MakeAccess<TextLabelWidget, &TextLabelWidget::SetFontSize>()},
        {GeneratedType<WidgetSwitcherWidget>::Id(), "activeIndex",
         MakeAccess<WidgetSwitcherWidget, &WidgetSwitcherWidget::SetActiveIndex>()},
    };
    for (const auto& accessor : accessors) {
        if (accessor.name == StringView(name.Data(), name.Size()) && widget.IsA(accessor.type)) {
            return Result<WidgetPropertyAccess>::Success(accessor.access);
        }
    }

    return Result<WidgetPropertyAccess>::Failure(ErrorCode::Unsupported);
}

namespace {

// 결합이 소스 필드에 쓸 수 있는지 본다(TwoWay·OneWayToSource — 위젯 소스는 setter, 그 밖은
// ReadOnly가 아닌 쓰기).
bool BindingSourceWritable(const TypeLease& source, usize field, Guid fieldId) noexcept {
    if (source.IsNativeA(NativeTypeKey<Widget>())) {
        return static_cast<bool>(ResolveWidgetProperty(source, fieldId));
    }

    const auto* ops = source.FieldOps(field);
    return ops && ops->write && !HasFlag(source.Schema().fields[field].flags, FieldFlags::ReadOnly);
}

} // namespace

Result<WidgetPropertyAccess>
ValidateWidgetPropertyBinding(const TypeLease& source, const TypeLease& target, Guid sourceField,
                              Guid targetField, ViewModelBindingMode mode,
                              WidgetCompileDiagnosticCode& code) noexcept {
    // 실패 원인 코드를 적고 오류를 돌려준다(53.5.3절 5항 테이블).
    const auto fail = [&code](WidgetCompileDiagnosticCode reason, ErrorCode error) noexcept {
        code = reason;
        return Result<WidgetPropertyAccess>::Failure(error);
    };

    code = WidgetCompileDiagnosticCode::None;
    const usize from = source.FieldIndex(sourceField);
    const usize to = target.FieldIndex(targetField);
    if (from == TypeLease::NoField || to == TypeLease::NoField) {
        return fail(WidgetCompileDiagnosticCode::BindingFieldMissing, ErrorCode::NotFound);
    }

    const auto& sourceValue = source.Schema().fields[from].value;
    const auto& targetValue = target.Schema().fields[to].value;
    if (sourceValue.kind != targetValue.kind || sourceValue.type != targetValue.type) {
        return fail(WidgetCompileDiagnosticCode::BindingTypeMismatch, ErrorCode::TypeMismatch);
    }

    if (mode == ViewModelBindingMode::OneWayToSource) {
        // 대상 → 소스만 간다(53.5.2절 7항): 대상 필드를 읽고 통지를 받아 소스에 쓴다. 소스 Notify·
        // 소스 읽기·대상 setter는 쓰지 않는다 — 대상 접근자는 없다.
        const auto* targetOps = target.FieldOps(to);
        if (!targetOps || !targetOps->read) {
            return fail(WidgetCompileDiagnosticCode::BindingInvalid, ErrorCode::Unsupported);
        }

        if (target.NotifyIndex(targetField) == NotifyIndexNone) {
            return fail(WidgetCompileDiagnosticCode::ViewModelBindingModeInvalid,
                        ErrorCode::InvalidArgument);
        }

        if (!BindingSourceWritable(source, from, sourceField)) {
            return fail(WidgetCompileDiagnosticCode::ViewModelBindingModeInvalid,
                        ErrorCode::Unsupported);
        }

        return Result<WidgetPropertyAccess>::Success(WidgetPropertyAccess{});
    }

    const auto* ops = source.FieldOps(from);
    if (!ops || !ops->read) {
        return fail(WidgetCompileDiagnosticCode::BindingInvalid, ErrorCode::Unsupported);
    }

    auto forward = ResolveWidgetProperty(target, targetField);
    if (!forward) {
        return fail(WidgetCompileDiagnosticCode::BindingInvalid, forward.Error());
    }

    // 바뀔 때 따라가려면 소스가 Notify 필드여야 한다(자산 컴파일 때 막는다 — 갱신된다고 믿은 결합이
    // 조용히 멈추지 않게, 53.5.3절 3항).
    if (mode != ViewModelBindingMode::OneTime &&
        source.NotifyIndex(sourceField) == NotifyIndexNone) {
        return fail(WidgetCompileDiagnosticCode::ViewModelNotifyMissing,
                    ErrorCode::InvalidArgument);
    }

    if (mode != ViewModelBindingMode::TwoWay) {
        return forward;
    }

    // 양방향은 대상 쪽 변경도 받는다 — 대상 필드도 Notify다.
    if (target.NotifyIndex(targetField) == NotifyIndexNone) {
        return fail(WidgetCompileDiagnosticCode::ViewModelBindingModeInvalid,
                    ErrorCode::InvalidArgument);
    }

    if (!BindingSourceWritable(source, from, sourceField)) {
        return fail(WidgetCompileDiagnosticCode::ViewModelBindingModeInvalid,
                    ErrorCode::Unsupported);
    }

    return forward;
}

} // namespace rocks::ui
