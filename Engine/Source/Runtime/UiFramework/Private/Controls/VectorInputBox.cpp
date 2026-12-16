#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Atomics.h>
#include <Platform/Memory.h>
#include <UiFramework/Controls/AxisColors.h>
#include <UiFramework/Controls/VectorInputBox.h>

namespace rocks::ui {

namespace {

// 성분 이름 기본값(축 글자는 번역하지 않는다)과 툴팁 앞말이다(UE "{0}: ").
constexpr TextLiteral DefaultComponentNames[MaxVectorComponents] = {Invariant("X"), Invariant("Y"),
                                                                    Invariant("Z"), Invariant("W")};
constexpr TextLiteral ComponentToolTipFormat =
    Loc("UiFramework.VectorInputBox.ComponentToolTip", "{Name}: ");
constexpr LinearColor DefaultComponentColors[MaxVectorComponents] = {AxisColorX, AxisColorY,
                                                                     AxisColorZ, AxisColorW};

constexpr LogCategory LogVectorInputBox{"UiFramework.VectorInputBox"};
// 마지막으로 경고한 잘못된 간격 값의 bit다(0 = 아직 없음 — 0은 올바른 값이라 겹치지 않는다).
// 테마 적용마다 상자 수만큼 같은 경고가 쌓이지 않게 값이 바뀔 때만 다시 경고한다.
uint32 vectorInputWarnedGapBits = 0;

// 축 막대 성분 칸 글자 왼쪽 시작이다 — 막대 여백 x + 막대 폭 + 간격(52.4절). 테마가 음수 간격을
// 주면 0으로 쓰고, 그 잘못된 값마다 Warning을 한 번 남긴다(글자가 막대 위로 겹치지 않게 — 테마
// 값 오류다).
float AxisTextLeft(Vec4 labelPadding, float gap) noexcept {
    if (!(gap >= 0.0f) || !math::IsFinite(gap)) {
        const uint32 bits = platform::BitCast<uint32>(gap);
        if (platform::AtomicExchange(&vectorInputWarnedGapBits, bits) != bits) {
            Log::Warning(LogVectorInputBox,
                         "The theme metric VectorInputBox.AxisBarTextGap is {Gap}; using 0 "
                         "instead (it must be a finite value of 0 or more)",
                         gap);
        }

        gap = 0.0f;
    }

    return math::Max(0.0f, labelPadding.x + NumericNarrowColorLabelWidth + gap);
}

// swizzle이 성분 수 안의 순열인지다.
bool IsPermutation(const VectorInputOptions& options) noexcept {
    bool seen[MaxVectorComponents] = {};
    for (uint32 i = 0; i < options.componentCount; ++i) {
        const uint32 index = options.swizzle[i];
        if (index >= options.componentCount || seen[index]) {
            return false;
        }

        seen[index] = true;
    }

    return true;
}

} // namespace

VectorInputBox::VectorInputBox(Allocator& allocator, SharedPtr<TextShaper> shaper,
                               Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform) {
    for (uint32 i = 0; i < MaxVectorComponents; ++i) {
        names_[i] = DefaultComponentNames[i];
        colors_[i] = DefaultComponentColors[i];
    }
}

VectorInputBox::~VectorInputBox() noexcept = default;

Result<void> VectorInputBox::Initialize(float fontSize,
                                        const VectorInputOptions& options) noexcept {
    if (entries_[0]) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (options.componentCount < MinVectorComponents ||
        options.componentCount > MaxVectorComponents || !IsPermutation(options)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fontSize_ = fontSize;
    options_ = options;
    // 표시 순서대로 자식을 더한다(UE는 swizzle 순서로 칸을 만든다).
    for (uint32 slot = 0; slot < options_.componentCount; ++slot) {
        auto built = BuildEntry(options_.swizzle[slot]);
        if (!built) {
            return built;
        }
    }

    return Result<void>::Success();
}

Result<void> VectorInputBox::BuildEntry(uint32 component) noexcept {
    auto made = SharedPtr<NumericEntryBox>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    NumericEntryBox& entry = *made.Value();
    auto ready = entry.Initialize(fontSize_, options_.allowSpin);
    if (ready) {
        ready = entry.SetUndeterminedText(VectorMultipleValuesText);
    }

    if (ready && options_.displayToggle) {
        ready = entry.SetToggle(true, true);
    }

    // 성분 칸은 숫자 입력 칸 기본 슬라이더 범위(0–100)를 비우고 Delta·선형 감도 1로 시작한다
    // (UE SVectorInputBox ConstructComponent 527–530행 — 빈 TOptional, SpinDelta·
    // LinearDeltaSensitivity 기본 1). 범위 없는 끌기다.
    if (ready) {
        ready = entry.SetSliderRange({}, {});
    }

    if (ready) {
        ready = entry.SetDelta(VectorDefaultSpinDelta);
    }

    if (ready) {
        if (SpinBox* spin = entry.Spin()) {
            spin->SetLinearDeltaSensitivity(VectorDefaultLinearDeltaSensitivity);
        }
    }

    if (ready) {
        ready = TryAddChild(made.Value());
    }

    if (!ready) {
        return ready;
    }

    entries_[component] = Move(made.Value());
    entry.SetOnValueChanged(Delegate<void(double)>::CreateLambda(
        [this, component](double value) noexcept { HandleComponent(component, value, {}); }));
    entry.SetOnValueCommitted(Delegate<void(double, SpinCommitReason)>::CreateLambda(
        [this, component](double value, SpinCommitReason reason) noexcept {
            HandleComponent(component, value, reason);
        }));
    entry.SetOnDragBegin(Delegate<void()>::CreateLambda(
        [this, component]() noexcept { beginDrag_.ExecuteIfBound(component); }));
    entry.SetOnDragEnd(Delegate<void(double)>::CreateLambda(
        [this, component](double value) noexcept { endDrag_.ExecuteIfBound(component, value); }));
    entry.SetOnToggleChanged(Delegate<void(bool)>::CreateLambda(
        [this, component](bool on) noexcept { toggled_.ExecuteIfBound(component, on); }));
    return RefreshLabel(component);
}

Result<void> VectorInputBox::RefreshLabel(uint32 component) noexcept {
    NumericEntryBox* entry = Entry(component);
    if (!entry) {
        return Result<void>::Success();
    }

    Text prefix;
    if (!names_[component].IsEmpty()) {
        prefix = ComponentToolTipFormat.Format({{"Name", names_[component]}});
        if (!prefix.IsValid()) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    auto set = entry->SetToolTipPrefix(prefix);
    if (!set || !options_.colorAxisLabels) {
        return set;
    }

    auto bar = NumericEntryBox::MakeNarrowColorLabel(allocator_, colors_[component]);
    if (!bar) {
        return Result<void>::Failure(bar.Error());
    }

    const Vec4 padding = FindMetric(VectorInputLabelPaddingMetric);
    auto labeled = entry->SetLabel(bar.Value(), NumericLabelLocation::Inside, padding);
    if (!labeled) {
        return labeled;
    }

    return entry->SetFieldLeadingInset(
        AxisTextLeft(padding, FindMetric(VectorInputAxisBarTextGapMetric)));
}

void VectorInputBox::ApplyStyles(const UiHostServices& host) noexcept {
    Element::ApplyStyles(host);
    if (!options_.colorAxisLabels) {
        return;
    }

    const Vec4 padding = host.Metric(VectorInputLabelPaddingMetric);
    const float textLeft = AxisTextLeft(padding, host.Metric(VectorInputAxisBarTextGapMetric));
    for (const auto& entry : entries_) {
        if (entry) {
            (void)entry->SetLabelPadding(padding);
            (void)entry->SetFieldLeadingInset(textLeft);
        }
    }
}

Result<void> VectorInputBox::SetAllowSpin(bool allow) noexcept {
    for (uint32 i = 0; i < options_.componentCount; ++i) {
        NumericEntryBox* entry = Entry(i);
        if (!entry) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        auto set = entry->SetAllowSpin(allow);
        if (!set) {
            return set;
        }
    }

    return Result<void>::Success();
}

uint32 VectorInputBox::ComponentCount() const noexcept {
    return options_.componentCount;
}

NumericEntryBox* VectorInputBox::Entry(uint32 component) const noexcept {
    return component < options_.componentCount ? entries_[component].Get() : nullptr;
}

Result<void> VectorInputBox::SetComponent(uint32 component, Optional<double> value) noexcept {
    NumericEntryBox* entry = Entry(component);
    if (!entry) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto set = entry->SetValue(value);
    if (set) {
        // 칸이 형식·범위로 맞춘 값을 기억한다.
        values_[component] = entry->Value();
    }

    return set;
}

Optional<double> VectorInputBox::Component(uint32 component) const noexcept {
    const NumericEntryBox* entry = Entry(component);
    return entry ? entry->Value() : Optional<double>{};
}

Result<void> VectorInputBox::SetVector(Span<const double> values) noexcept {
    if (!entries_[0] || values.Size() != options_.componentCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (uint32 i = 0; i < options_.componentCount; ++i) {
        if (!math::IsFinite(values[i])) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (uint32 i = 0; i < options_.componentCount; ++i) {
        auto set = SetComponent(i, values[i]);
        if (!set) {
            return set;
        }
    }

    return Result<void>::Success();
}

bool VectorInputBox::IsDetermined() const noexcept {
    if (!entries_[0]) {
        return false;
    }

    for (uint32 i = 0; i < options_.componentCount; ++i) {
        if (!entries_[i]->Value()) {
            return false;
        }
    }

    return true;
}

Result<void> VectorInputBox::SetComponentName(uint32 component, const Text& name) noexcept {
    if (component >= MaxVectorComponents) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Text copy = name.IsEmpty() ? Text() : name.Clone();
    if (!name.IsEmpty() && !copy.IsValid()) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    names_[component] = Move(copy);
    return RefreshLabel(component);
}

Result<void> VectorInputBox::SetComponentColor(uint32 component, LinearColor color) noexcept {
    if (component >= MaxVectorComponents) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    colors_[component] = color;
    return RefreshLabel(component);
}

LinearColor VectorInputBox::ComponentColor(uint32 component) const noexcept {
    return component < MaxVectorComponents ? colors_[component] : LinearColor{};
}

Result<void> VectorInputBox::SetValueRange(uint32 component, Optional<double> minimum,
                                           Optional<double> maximum) noexcept {
    NumericEntryBox* entry = Entry(component);
    if (!entry) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto set = entry->SetValueRange(minimum, maximum);
    if (set) {
        values_[component] = entry->Value();
    }

    return set;
}

Result<void> VectorInputBox::SetSliderRange(uint32 component, Optional<double> minimum,
                                            Optional<double> maximum) noexcept {
    NumericEntryBox* entry = Entry(component);
    return entry ? entry->SetSliderRange(minimum, maximum)
                 : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> VectorInputBox::SetSpinDelta(double delta) noexcept {
    for (uint32 i = 0; i < options_.componentCount && entries_[i]; ++i) {
        auto set = entries_[i]->SetDelta(delta);
        if (!set) {
            return set;
        }
    }

    return Result<void>::Success();
}

void VectorInputBox::SetLinearDeltaSensitivity(int32 pixels) noexcept {
    for (uint32 i = 0; i < options_.componentCount && entries_[i]; ++i) {
        if (SpinBox* spin = entries_[i]->Spin()) {
            spin->SetLinearDeltaSensitivity(pixels);
        }
    }
}

Result<void> VectorInputBox::SetNumericKind(NumericKind kind) noexcept {
    for (uint32 i = 0; i < options_.componentCount && entries_[i]; ++i) {
        auto set = entries_[i]->SetNumericKind(kind);
        if (!set) {
            return set;
        }

        values_[i] = entries_[i]->Value();
    }

    return Result<void>::Success();
}

Result<void> VectorInputBox::SetFractionalDigits(int32 minimum, int32 maximum) noexcept {
    for (uint32 i = 0; i < options_.componentCount && entries_[i]; ++i) {
        auto set = entries_[i]->SetFractionalDigits(minimum, maximum);
        if (!set) {
            return set;
        }

        values_[i] = entries_[i]->Value();
    }

    return Result<void>::Success();
}

Result<void> VectorInputBox::SetUnits(const NumericUnitOptions& units) noexcept {
    if (!IsNumericUnitOptionsValid(units)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (uint32 i = 0; i < options_.componentCount && entries_[i]; ++i) {
        auto set = entries_[i]->SetUnits(units);
        if (!set) {
            return set;
        }
    }

    return Result<void>::Success();
}

Result<void> VectorInputBox::SetComponentToggle(uint32 component, bool checked) noexcept {
    NumericEntryBox* entry = Entry(component);
    if (!entry) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!options_.displayToggle) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return entry->SetToggle(true, checked);
}

bool VectorInputBox::IsComponentToggleChecked(uint32 component) const noexcept {
    const NumericEntryBox* entry = Entry(component);
    return entry && entry->IsToggleChecked();
}

void VectorInputBox::SetOnComponentChanged(Delegate<void(uint32, double)>&& callback) noexcept {
    changed_ = Move(callback);
}

void VectorInputBox::SetOnComponentCommitted(
    Delegate<void(uint32, double, SpinCommitReason)>&& callback) noexcept {
    committed_ = Move(callback);
}

void VectorInputBox::SetOnDragBegin(Delegate<void(uint32)>&& callback) noexcept {
    beginDrag_ = Move(callback);
}

void VectorInputBox::SetOnDragEnd(Delegate<void(uint32, double)>&& callback) noexcept {
    endDrag_ = Move(callback);
}

void VectorInputBox::SetOnToggleChanged(Delegate<void(uint32, bool)>&& callback) noexcept {
    toggled_ = Move(callback);
}

void VectorInputBox::SetOnVectorChanged(Delegate<void(Span<const double>)>&& callback) noexcept {
    vectorChanged_ = Move(callback);
}

void VectorInputBox::SetOnVectorCommitted(
    Delegate<void(Span<const double>, SpinCommitReason)>&& callback) noexcept {
    vectorCommitted_ = Move(callback);
}

void VectorInputBox::SetConstrain(ConstrainVector&& callback) noexcept {
    constrain_ = Move(callback);
}

void VectorInputBox::HandleComponent(uint32 component, double value,
                                     Optional<SpinCommitReason> reason) noexcept {
    const uint32 count = options_.componentCount;
    double previous[MaxVectorComponents] = {};
    double next[MaxVectorComponents] = {};
    bool determined = true;
    for (uint32 i = 0; i < count; ++i) {
        if (i == component) {
            next[i] = value;
            previous[i] = values_[i] ? values_[i].Value() : value;
        } else if (values_[i]) {
            previous[i] = values_[i].Value();
            next[i] = previous[i];
        } else {
            determined = false;
        }
    }

    // 비율 고정은 옛 벡터와 새 벡터가 모두 정해졌을 때만이다(UE도 벡터 값이 있을 때만 부른다).
    if (determined && values_[component] && constrain_.IsBound()) {
        constrain_.Execute(component, Span<const double>(previous, count),
                           Span<double>(next, count));
        // 상자가 다른 성분 칸을 바로 맞춘다(UE는 호출자가 다음 Tick에 값을 다시 준다). 바뀐 성분
        // 자신은 확정 때만 맞춘다 — 끄는 동안 스핀 누적값을 지킨다(UE SSpinBox도 끄는 동안 바깥
        // 값을 읽지 않는다).
        for (uint32 i = 0; i < count; ++i) {
            if (i == component && !reason) {
                next[i] = value;
                continue;
            }

            if (next[i] != entries_[i]->Value().Value()) {
                (void)entries_[i]->SetValue(next[i]);
            }

            // 칸이 형식·범위로 맞춘 값을 알린다.
            next[i] = entries_[i]->Value().Value();
        }
    }

    if (determined) {
        for (uint32 i = 0; i < count; ++i) {
            values_[i] = next[i];
        }
    } else {
        values_[component] = value;
    }

    if (reason) {
        committed_.ExecuteIfBound(component, next[component], reason.Value());
        if (determined) {
            vectorCommitted_.ExecuteIfBound(Span<const double>(next, count), reason.Value());
        }

        return;
    }

    changed_.ExecuteIfBound(component, next[component]);
    if (determined) {
        vectorChanged_.ExecuteIfBound(Span<const double>(next, count));
    }
}

Vec2 VectorInputBox::ComputeDesiredSize(float) const noexcept {
    // 같은 폭 칸이므로 원하는 폭은 가장 넓은 칸 × 칸 수다.
    float width = 0;
    float height = 0;
    for (uint32 i = 0; i < options_.componentCount && entries_[i]; ++i) {
        const Vec2 size = entries_[i]->GetDesiredSize();
        width = math::Max(width, size.x);
        height = math::Max(height, size.y);
    }

    return {width * static_cast<float>(options_.componentCount), height};
}

Result<void> VectorInputBox::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    const Geometry& self = GetGeometry();
    const uint32 count = options_.componentCount;
    if (!entries_[0]) {
        return Result<void>::Success();
    }

    const float width = math::Max(0.0f, geometry.size.x) / static_cast<float>(count);
    for (uint32 slot = 0; slot < count; ++slot) {
        NumericEntryBox& entry = *entries_[options_.swizzle[slot]];
        auto placed = entry.ArrangeIfNeeded(
            self.MakeChild({width, math::Max(0.0f, geometry.size.y)},
                           {1, 0, 0, 1, width * static_cast<float>(slot), 0}, {}, {}));
        if (!placed) {
            return placed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
