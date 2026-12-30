#include "NumericInputRows.h"

#include <UiWindowHost/Text/FontTextShaper.h>

#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Numeric/NumericFormat.h>

namespace rocks::ui::gallery {

namespace {

// 견본 크기다(UE 갤러리 Spin Box 행 높이).
constexpr Vec2 NumericSpinSize{120, 22};
constexpr Vec2 NumericEntrySize{160, 22};
constexpr Vec2 NumericVectorSize{260, 22};
// 견본 값이다.
constexpr double IntegerSample = 42;
constexpr double DecimalSample = 3.14;
constexpr double SliderSample = 25;
constexpr double SliderMaximum = 100;
constexpr double ExponentSample = 10;
constexpr double ExponentMaximum = 1000;
constexpr float ExponentSampleCurve = 3;
constexpr double LengthSample = 150;
constexpr double AngleSample = 90;
constexpr double PercentSample = 50;
constexpr double EntrySample = 600;
constexpr double EntrySliderMaximum = 1000;
constexpr double AngleMaximum = 360;
constexpr double PercentMaximum = 100;
constexpr double LocationSample[] = {0, 100, 50};
constexpr double ScaleSample[] = {1, 2, 4};
// 실수 견본 자릿수다(소수 2자리).
constexpr int32 DecimalDigits = 2;
// 값 레이블 처음 글자다.
constexpr StringView NumberIdle = "Value: (drag or type)";

// 편집기의 클립보드는 창 세션의 것이다.
Platform NumericPlatform() noexcept {
    return Platform{.readClipboardText = &platform::ReadClipboardText,
                    .writeClipboardText = &platform::WriteClipboardText};
}

// 값 레이블에 "Value: 값"(벡터면 "Value: (x, y, z)")을 보인다.
void ShowNumbers(GalleryContext& context, const WeakPtr<TextLabel>& target,
                 Span<const double> values) noexcept {
    auto label = target.Lock();
    if (!label) {
        return;
    }

    StringBuilder<> line(context.allocator);
    bool ok = line.TryAppend("Value: ") && (values.Size() == 1 || line.TryAppend("("));
    for (usize i = 0; ok && i < values.Size(); ++i) {
        String number(context.allocator);
        ok = FormatNumber(values[i], {}, number).IsOk() && (i == 0 || line.TryAppend(", ")) &&
             line.TryAppend(number.View());
    }

    if (ok && (values.Size() == 1 || line.TryAppend(")"))) {
        (void)context.text.SetText(*label, line.View(), NormalFont);
    }
}

// 스핀 값이 바뀌거나 확정되면 레이블에 보인다.
void WatchSpin(GalleryContext& context, SpinBox& spin, const SharedPtr<TextLabel>& label) noexcept {
    GalleryContext* owner = &context;
    const WeakPtr<TextLabel> target(label);
    spin.SetOnChanged(Delegate<void(double)>::CreateLambda([owner, target](double value) noexcept {
        ShowNumbers(*owner, target, Span<const double>(&value, 1));
    }));
    spin.SetOnCommitted(Delegate<void(double, SpinCommitReason)>::CreateLambda(
        [owner, target](double value, SpinCommitReason) noexcept {
            ShowNumbers(*owner, target, Span<const double>(&value, 1));
        }));
}

// 벡터 값이 바뀌거나 확정되면 레이블에 보인다.
void WatchVector(GalleryContext& context, VectorInputBox& vector,
                 const SharedPtr<TextLabel>& label) noexcept {
    GalleryContext* owner = &context;
    const WeakPtr<TextLabel> target(label);
    vector.SetOnVectorChanged(Delegate<void(Span<const double>)>::CreateLambda(
        [owner, target](Span<const double> values) noexcept {
            ShowNumbers(*owner, target, values);
        }));
    vector.SetOnVectorCommitted(Delegate<void(Span<const double>, SpinCommitReason)>::CreateLambda(
        [owner, target](Span<const double> values, SpinCommitReason) noexcept {
            ShowNumbers(*owner, target, values);
        }));
}

// 비율 고정(UE 비율 고정 스케일): 바뀐 성분의 배율을 다른 성분에 곱한다.
void KeepRatio(uint32 component, Span<const double> previous, Span<double> next) noexcept {
    if (previous[component] == 0) {
        return;
    }

    const double ratio = next[component] / previous[component];
    for (usize i = 0; i < next.Size(); ++i) {
        if (i != component) {
            next[i] = previous[i] * ratio;
        }
    }
}

// 행 하나를 만드는 동안의 공용 자원이다.
struct NumericRowBuilder {
    GalleryContext& context;
    GalleryGrid& rows;
    BuildStatus& status;
    SharedPtr<TextShaper> shaper;

    // 스핀 상자를 만든다(값을 정하기 전 설정은 configure가 한다).
    template <typename Configure>
    SharedPtr<SpinBox> MakeSpin(StringView what, double value, Configure&& configure) noexcept {
        Allocator& allocator = context.allocator;
        auto spin = SharedPtr<SpinBox>::TryMake(allocator, allocator, shaper, NumericPlatform());
        if (!status.Take(spin, what)) {
            return {};
        }

        auto ready = spin.Value()->Initialize(NormalFontSize);
        if (ready) {
            ready = configure(*spin.Value());
        }

        if (ready) {
            ready = spin.Value()->SetValue(value);
        }

        return status.Take(ready, what) ? spin.Value() : SharedPtr<SpinBox>{};
    }

    // [견본 칸][값 레이블] 행을 더한다.
    void AddWatched(StringView name, StringView usage, const SharedPtr<Element>& sample, Vec2 size,
                    const SharedPtr<TextLabel>& label) noexcept {
        auto sized = Sized(context, sample, size);
        if (status.Take(sized, name)) {
            const SharedPtr<Element> parts[] = {sized.Value(), label};
            rows.AddRow(name, usage, parts);
        }
    }

    SharedPtr<TextLabel> MakeValueLabel() noexcept {
        auto label = MakeText(context, NumberIdle, NormalFont, ColorRef::Specified(LabelColor));
        return status.Take(label, "Numeric value label") ? label.Value() : SharedPtr<TextLabel>{};
    }

    // 스핀 행(값 레이블 포함)이다.
    template <typename Configure>
    SharedPtr<SpinBox> AddSpinRow(StringView name, StringView usage, double value,
                                  Configure&& configure) noexcept {
        auto spin = MakeSpin(name, value, configure);
        auto label = spin ? MakeValueLabel() : SharedPtr<TextLabel>{};
        if (!spin || !label) {
            return {};
        }

        WatchSpin(context, *spin, label);
        AddWatched(name, usage, spin, NumericSpinSize, label);
        return spin;
    }

    // 벡터 행(값 레이블 포함)이다. values가 비었으면 성분을 정하지 않는다.
    SharedPtr<VectorInputBox> AddVectorRow(StringView name, StringView usage,
                                           const VectorInputOptions& options,
                                           Span<const double> values) noexcept {
        Allocator& allocator = context.allocator;
        auto vector =
            SharedPtr<VectorInputBox>::TryMake(allocator, allocator, shaper, NumericPlatform());
        if (!status.Take(vector, name)) {
            return {};
        }

        auto ready = vector.Value()->Initialize(NormalFontSize, options);
        if (ready && !values.IsEmpty()) {
            ready = vector.Value()->SetVector(values);
        }

        auto label = status.Take(ready, name) ? MakeValueLabel() : SharedPtr<TextLabel>{};
        if (!label) {
            return {};
        }

        WatchVector(context, *vector.Value(), label);
        AddWatched(name, usage, vector.Value(), NumericVectorSize, label);
        return vector.Value();
    }
};

void AddEntryRows(NumericRowBuilder& builder) noexcept {
    GalleryContext& context = builder.context;
    Allocator& allocator = context.allocator;
    // 바깥 글자 레이블 입력 칸(UE SNumericEntryBox Label — BuildLabel).
    {
        auto entry = SharedPtr<NumericEntryBox>::TryMake(allocator, allocator, builder.shaper,
                                                         NumericPlatform());
        if (!builder.status.Take(entry, "Numeric Entry Box")) {
            return;
        }

        auto ready = entry.Value()->Initialize(NormalFontSize, true);
        if (ready) {
            ready = entry.Value()->SetSliderRange(0.0, EntrySliderMaximum);
        }

        if (ready) {
            ready = entry.Value()->SetValue(EntrySample);
        }

        auto label = ready ? NumericEntryBox::MakeLabel(allocator, builder.shaper,
                                                        Loc("Gallery.NumericInput.Speed", "Speed"),
                                                        NormalFontSize,
                                                        ColorRef::FromTheme(ThemeSlot::Foreground),
                                                        ColorRef::FromTheme(ThemeSlot::Input))
                           : Result<SharedPtr<Element>>::Failure(ready.Error());
        if (label) {
            ready = entry.Value()->SetLabel(label.Value(), NumericLabelLocation::Outside);
        }

        if (builder.status.Take(label, "Numeric Entry Box") &&
            builder.status.Take(ready, "Numeric Entry Box")) {
            auto sized = Sized(context, entry.Value(), NumericEntrySize);
            if (builder.status.Take(sized)) {
                builder.rows.AddRow("Numeric Entry Box", "NumericEntryBox + MakeLabel (outside)",
                                    sized.Value());
            }
        }
    }

    // 토글이 있는 입력 칸(UE DisplayToggle — 끄면 칸이 비활성).
    {
        auto entry = SharedPtr<NumericEntryBox>::TryMake(allocator, allocator, builder.shaper,
                                                         NumericPlatform());
        if (!builder.status.Take(entry, "Numeric Entry Box (toggle)")) {
            return;
        }

        auto ready = entry.Value()->Initialize(NormalFontSize, true);
        if (ready) {
            ready = entry.Value()->SetValue(IntegerSample);
        }

        if (ready) {
            ready = entry.Value()->SetToggle(true, true);
        }

        if (builder.status.Take(ready, "Numeric Entry Box (toggle)")) {
            auto sized = Sized(context, entry.Value(), NumericEntrySize);
            if (builder.status.Take(sized)) {
                builder.rows.AddRow("Numeric Entry Box (toggle)", "NumericEntryBox::SetToggle",
                                    sized.Value());
            }
        }
    }
}

} // namespace

void AddNumericInputRows(GalleryContext& context, GalleryGrid& rows, BuildStatus& status,
                         NumericInputSamples& samples) noexcept {
    Allocator& allocator = context.allocator;
    auto made = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, context.text);
    if (!status.Take(made, "Numeric Input shaper")) {
        return;
    }

    NumericRowBuilder builder{context, rows, status, made.Value()};
    // 정수(범위 없음 — 끌면 Delta 1씩, UE 정수 형식).
    samples.integer = builder.AddSpinRow("Spin Box (integer)", "SpinBox + NumericKind::Int32",
                                         IntegerSample, [](SpinBox& spin) noexcept {
                                             auto kind = spin.SetNumericKind(NumericKind::Int32);
                                             if (!kind) {
                                                 return kind;
                                             }

                                             return spin.SetDelta(1.0);
                                         });
    // 실수 소수 2자리(글자 모드에서 수식을 읽는다 — "10+5*2").
    samples.decimal =
        builder.AddSpinRow("Spin Box (decimal)", "SpinBox + SetFractionalDigits(2, 2)",
                           DecimalSample, [](SpinBox& spin) noexcept {
                               return spin.SetFractionalDigits(DecimalDigits, DecimalDigits);
                           });
    // 슬라이더 범위 채움(UE 1313–1328행 — 범위 0–100이라 채움 막대가 보인다).
    (void)builder.AddSpinRow(
        "Spin Box (slider range)", "SpinBox + SetValueRange(0, 100)", SliderSample,
        [](SpinBox& spin) noexcept { return spin.SetValueRange(0.0, SliderMaximum); });
    // 지수 슬라이더(작은 값 쪽이 넓다 — UE SliderExponent).
    (void)builder.AddSpinRow("Spin Box (exponent)", "SpinBox + SetSliderExponent(3)",
                             ExponentSample, [](SpinBox& spin) noexcept {
                                 auto set = spin.SetValueRange(0.0, ExponentMaximum);
                                 if (!set) {
                                     return set;
                                 }

                                 return spin.SetSliderExponent(ExponentSampleCurve);
                             });
    // 단위(UE TNumericUnitTypeInterface): 길이는 크기에 맞는 단위로 보인다.
    (void)builder.AddSpinRow("Spin Box (length)", "SpinBox + SetUnits(cm, best fit)", LengthSample,
                             [](SpinBox& spin) noexcept {
                                 return spin.SetUnits(
                                     {.underlying = NumericUnit::Centimeters, .bestFit = true});
                             });
    (void)builder.AddSpinRow("Spin Box (angle)", "SpinBox + SetUnits(degrees)", AngleSample,
                             [](SpinBox& spin) noexcept {
                                 auto units = spin.SetUnits({.underlying = NumericUnit::Degrees});
                                 if (!units) {
                                     return units;
                                 }

                                 return spin.SetValueRange(0.0, AngleMaximum);
                             });
    (void)builder.AddSpinRow("Spin Box (percent)", "SpinBox + SetUnits(percentage)", PercentSample,
                             [](SpinBox& spin) noexcept {
                                 auto units =
                                     spin.SetUnits({.underlying = NumericUnit::Percentage});
                                 if (!units) {
                                     return units;
                                 }

                                 return spin.SetValueRange(0.0, PercentMaximum);
                             });
    AddEntryRows(builder);
    // 축 색 벡터(UE bColorAxisLabels — X·Y·Z 좁은 색 막대, 스핀).
    (void)builder.AddVectorRow("Vector Input Box", "VectorInputBox + colorAxisLabels",
                               {.componentCount = 3, .allowSpin = true, .colorAxisLabels = true},
                               LocationSample);
    // 여러 값 미정(여러 대상을 골라 Y가 다름 — "Multiple Values").
    if (auto mixed = builder.AddVectorRow(
            "Vector Input Box (multiple values)", "VectorInputBox::SetComponent(1, {})",
            {.componentCount = 3, .allowSpin = true, .colorAxisLabels = true}, LocationSample)) {
        auto cleared = mixed->SetComponent(1, {});
        (void)status.Take(cleared, "Vector Input Box (multiple values)");
    }

    // 비율 고정(UE ConstrainVector — 한 성분을 바꾸면 비율대로).
    samples.constrained = builder.AddVectorRow(
        "Vector Input Box (constrain)", "VectorInputBox::SetConstrain (keep ratio)",
        {.componentCount = 3, .allowSpin = true, .colorAxisLabels = true}, ScaleSample);
    if (samples.constrained) {
        samples.constrained->SetConstrain(VectorInputBox::ConstrainVector::CreateLambda(
            [](uint32 component, Span<const double> previous, Span<double> next) noexcept {
                KeepRatio(component, previous, next);
            }));
    }
}

} // namespace rocks::ui::gallery
