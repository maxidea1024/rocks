#include <Core/Diagnostics/Log.h>
#include <UiFramework/Materials/MaterialBrush.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/UiWidget.module.generated.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogWidgetNotify{"UiWidget.Notify"};
constexpr LogCategory LogWidgetApply{"UiWidget.Apply"};
// 적용 실패 Warning에 넣는 필드 목록의 최대 byte 수다(넘는 항목부터 생략한다).
constexpr usize ApplyReportTextCapacity = 512;
// 항목 하나의 꾸밈 byte 수다(" (" + ")").
constexpr usize ApplyEntryDecorationBytes = 3;
// 생략 표시("...")의 byte 수다.
constexpr usize ApplyEllipsisBytes = 3;

// 보고 칸을 넘친 실패 수를 덧붙이는 글이다(없으면 빈 글).
StringView OverflowSuffix(usize overflow) noexcept {
    return overflow == 0 ? StringView() : StringView(" and more fields");
}

} // namespace

Result<void> RegisterWidgetTypes(ModuleRegistration& registration) noexcept {
    return generated::UiWidget::RegisterModuleTypes(registration);
}

SharedPtr<MaterialBrush> Widget::AnimatedMaterial() const noexcept {
    return {};
}

Result<SharedPtr<Element>> Widget::TakeElement(ObjectRegistry& objects) noexcept {
    if (auto existing = cached_.Lock()) {
        return Result<SharedPtr<Element>>::Success(Move(existing));
    }

    if (rebuilding_) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::Busy);
    }

    rebuilding_ = true;
    auto built = BuildElement(objects);
    if (built) {
        cached_ = WeakPtr<Element>(built.Value());
        // 기반 값을 먼저 넣고 하위 클래스 값을 뒤에 넣는다(UE UWidget::SynchronizeProperties 순서 —
        // Docs/Design/UiToolkit 46.2절 2항). 실행 환경에 따라 가시성을 고르는 위젯은
        // ApplyVisibility를 재정의한다.
        built.Value()->SetEnabled(enabled_);
        ApplyVisibility(*built.Value());
        built.Value()->SetClipping(ToElement(clipping_));
        built.Value()->SetPixelSnapping(ToElement(pixelSnapping_));
        // 기반 값과 하위 클래스 값의 실패를 한 보고에 모은다(46.7절).
        PropertyApplyReport report;
        report.Check("renderOpacity", built.Value()->SetRenderOpacity(renderOpacity_));
        auto affine = transform_.ToAffine();
        if (!affine) {
            report.Check("renderTransform", Result<void>::Failure(affine.Error()));
        } else if (affine.Value() != AffineTransform2D{}) {
            report.Check("renderTransform",
                         built.Value()->SetRenderTransform(affine.Value(), renderPivot_));
        }

        if (overrideCursor_) {
            built.Value()->SetCursorOverride(ToElement(cursor_));
        }

        built.Value()->SetForceVolatile(forceVolatile_);
        ApplyProperties(*built.Value(), report);
        FinishApply(report, true);
        auto semantics = ApplySemantics(objects, *built.Value());
        if (!semantics) {
            ReleaseElements();
            rebuilding_ = false;
            return Result<SharedPtr<Element>>::Failure(semantics.Error());
        }

        OnRebuilt(objects);
    }

    rebuilding_ = false;
    return built;
}

void Widget::ReleaseElements() noexcept {
    cached_ = {};
}

void Widget::ApplyProperties(Element&, PropertyApplyReport&) noexcept {
}

void Widget::ReapplyProperties(Element& element) noexcept {
    PropertyApplyReport report;
    ApplyProperties(element, report);
    // 기반 값은 이 보고에 없으므로 깨끗해도 다시 무장하지 않는다(46.7절 4항).
    FinishApply(report, false);
}

void Widget::FinishApply(const PropertyApplyReport& report, bool complete) noexcept {
    if (report.IsClean()) {
        // 모든 값을 본 적용(Element 만들기)이 깨끗할 때만 다시 무장한다 — 하위 클래스 값만 본
        // 적용이 무장하면 남은 기반 값 실패를 다음 만들기에서 또 알린다.
        if (complete) {
            applyWarned_ = false;
        }

        return;
    }

    if (applyWarned_) {
        return;
    }

    applyWarned_ = true;
    // 필드 목록은 고정 버퍼에 항목 단위로 담는다(로그 한 줄 — 할당 없이). 들어가지 않는 항목부터는
    // 생략 표시를 붙인다.
    char fields[ApplyReportTextCapacity];
    usize length = 0;
    bool truncated = false;
    const auto append = [&fields, &length](StringView piece) noexcept {
        for (usize index = 0; index < piece.ByteCount(); ++index) {
            fields[length + index] = piece.Data()[index];
        }

        length += piece.ByteCount();
    };
    for (const auto& entry : report.Entries()) {
        const StringView separator(length != 0 ? ", " : "");
        const StringView detail(entry.corrected ? "corrected" : ErrorCodeName(entry.error));
        const usize need = separator.ByteCount() + entry.field.ByteCount() + detail.ByteCount() +
                           ApplyEntryDecorationBytes;
        if (length + need > ApplyReportTextCapacity - ApplyEllipsisBytes) {
            truncated = true;
            break;
        }

        append(separator);
        append(entry.field);
        append(" (");
        append(detail);
        append(")");
    }

    if (truncated) {
        append("...");
    }

    StringView typeName("Unknown");
    auto type = TryGetType();
    if (type) {
        const auto& schema = type.Value().Schema();
        const Span<const char> name = schema.toolName.Size() != 0 ? schema.toolName : schema.name;
        typeName = StringView(name.Data(), name.Size());
    }

    // 거부된 값은 Element의 이전 값(새 Element면 기본값)이 남고, corrected 값은 규칙대로 바꿔
    // 읽은 값이 들어간다.
    Log::Warning(LogWidgetApply,
                 "{Type} (object slot {Slot}) could not apply its stored values: {Fields}{More}; "
                 "rejected values keep the element's previous or default value, corrected values "
                 "are read by the widget's rule",
                 typeName, Handle().slot, StringView(fields, length),
                 OverflowSuffix(report.OverflowCount()));
}

void Widget::OnRebuilt(ObjectRegistry&) noexcept {
}

bool Widget::IsEnabled() const noexcept {
    return enabled_;
}

SharedPtr<Element> Widget::CachedElement() const noexcept {
    return cached_.Lock();
}

void Widget::SetEnabled(bool enabled) noexcept {
    if (enabled_ != enabled) {
        enabled_ = enabled;
        if (auto element = cached_.Lock()) {
            element->SetEnabled(enabled);
        }

        LogNotifyFailure(NotifyChanged<&Widget::enabled_>(), "enabled");
    }
}

Result<void> Widget::SetVisibility(Visibility visibility) noexcept {
    if (visibility > Visibility::SelfHitTestInvisible) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const WidgetVisibility next = ToWidgetVisibility(visibility);
    if (next == visibility_) {
        return Result<void>::Success();
    }

    visibility_ = next;
    if (auto live = CachedElement()) {
        ApplyVisibility(*live);
    }

    LogNotifyFailure(NotifyChanged<&Widget::visibility_>(), "visibility");
    return Result<void>::Success();
}

Result<void> Widget::SetVisibility(WidgetVisibility visibility) noexcept {
    return SetVisibility(ToElement(visibility));
}

Visibility Widget::GetVisibility() const noexcept {
    if (auto live = CachedElement()) {
        return live->GetVisibility();
    }

    return ToElement(visibility_);
}

void Widget::SetForceVolatile(bool enabled) noexcept {
    if (forceVolatile_ == enabled) {
        return;
    }

    forceVolatile_ = enabled;
    if (auto live = CachedElement()) {
        live->SetForceVolatile(enabled);
    }

    LogNotifyFailure(NotifyChanged<&Widget::forceVolatile_>(), "forceVolatile");
}

bool Widget::IsForceVolatile() const noexcept {
    return forceVolatile_;
}

void Widget::SetClipping(WidgetClipping clipping) noexcept {
    clipping_ = clipping;
    if (auto live = CachedElement()) {
        live->SetClipping(ToElement(clipping));
    }
}

WidgetClipping Widget::GetClipping() const noexcept {
    return clipping_;
}

void Widget::SetClipToBounds(bool enabled) noexcept {
    SetClipping(enabled ? WidgetClipping::ClipToBounds : WidgetClipping::Inherit);
}

void Widget::SetPixelSnapping(WidgetPixelSnapping snapping) noexcept {
    pixelSnapping_ = snapping;
    if (auto live = CachedElement()) {
        live->SetPixelSnapping(ToElement(snapping));
    }
}

WidgetPixelSnapping Widget::GetPixelSnapping() const noexcept {
    return pixelSnapping_;
}

ObjectHandle Widget::Slot() const noexcept {
    return slot_.Handle();
}

void Widget::LogNotifyFailure(const Result<void>& result, StringView field) const noexcept {
    if (!result) {
        Log::Warning(LogWidgetNotify, "Widget field {Field} could not notify its bindings: {Error}",
                     field, ErrorCodeName(result.Error()));
    }
}

Guid Widget::StableId() const noexcept {
    return stableId_;
}

} // namespace rocks::ui
