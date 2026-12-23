#include "../Editing/OverlappedKeys.h"
#include "CurveKeyDrag.h"
#include "GradientStopTable.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <ToolElements/Colors/ColorPicker.h>
#include <ToolElements/Curves/CurveIcons.h>
#include <ToolElements/Curves/GradientEditor.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogGradientEditor{"ToolElements.Curves"};
// 막대가 곡선을 읽는 간격이다(UE).
constexpr float GradientSampleStep = 2;
constexpr Vec2 GradientWarningSize{16, 16};
constexpr float GradientWarningGap = 4;

constexpr TextLiteral GradientColorHintText =
    Loc("ToolElements.GradientEditor.ColorHint", "Click here to add color stops",
        {.note = "Hint in the empty color row above a gradient bar."});
constexpr TextLiteral GradientOpacityHintText =
    Loc("ToolElements.GradientEditor.OpacityHint", "Click here to add opacity stops",
        {.note = "Hint in the empty opacity row below a gradient bar."});
constexpr TextLiteral GradientUnpairedText =
    Loc("ToolElements.GradientEditor.UnpairedKeys",
        "Some red, green and blue keys are at different times and are not shown as stops. Add a "
        "color stop at that time, or fix the keys in the curve editor.",
        {.note = "Tooltip of the warning icon on a gradient bar."});
constexpr TextLiteral GradientSummaryText =
    Loc("ToolElements.GradientEditor.Summary",
        "Gradient: {Colors, plural, one {# color stop} other {# color stops}}, "
        "{Opacities, plural, one {# opacity stop} other {# opacity stops}}",
        {.note = "Screen reader summary of a gradient editor."});
constexpr TextLiteral GradientAddText =
    Loc("ToolElements.GradientEditor.AddStop", "Add Gradient Stop", {.note = "Undo entry."});
constexpr TextLiteral GradientRemoveText =
    Loc("ToolElements.GradientEditor.RemoveStop", "Delete Gradient Stop", {.note = "Undo entry."});
constexpr TextLiteral GradientSetTimeText = Loc(
    "ToolElements.GradientEditor.SetTime", "Change Gradient Stop Time", {.note = "Undo entry."});
constexpr TextLiteral GradientSetColorText = Loc(
    "ToolElements.GradientEditor.SetColor", "Change Gradient Stop Color", {.note = "Undo entry."});
constexpr TextLiteral GradientSetOpacityText =
    Loc("ToolElements.GradientEditor.SetOpacity", "Change Gradient Stop Opacity",
        {.note = "Undo entry."});

bool IsValidRange(const Interval<double>& time) noexcept {
    return math::IsFinite(time.min) && math::IsFinite(time.max) && time.min < time.max;
}

float Component(const LinearColor& color, usize channel) noexcept {
    const float parts[] = {color.r, color.g, color.b, color.a};
    return parts[channel];
}

// 그 줄의 채널 [first, last)이다.
usize FirstChannel(GradientStopKind kind) noexcept {
    return kind == GradientStopKind::Color ? 0 : GradientAlphaChannel;
}

usize LastChannel(GradientStopKind kind) noexcept {
    return kind == GradientStopKind::Color ? GradientAlphaChannel : GradientChannelCount;
}

// 끌기 도우미는 0이 아닌 번호로 곡선을 가린다.
CurveId ChannelId(usize channel) noexcept {
    return static_cast<CurveId>(static_cast<uint32>(channel) + 1);
}

usize ChannelOf(CurveId curve) noexcept {
    return static_cast<usize>(curve) - 1;
}

const CurveKeyView* FindKeyAt(Span<const CurveKeyView> keys, double time) noexcept {
    for (const CurveKeyView& key : keys) {
        if (math::Abs(key.time - time) <= KeyOverlapTime) {
            return &key;
        }
    }

    return nullptr;
}

} // namespace

GradientEditor::GradientEditor(Allocator& allocator, SharedPtr<TextShaper> shaper,
                               Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      colorBar_(allocator), opacityBar_(allocator) {
}

GradientEditor::~GradientEditor() noexcept {
    // 닫힘 알림이 부서지는 편집기를 부르지 않게 먼저 닫고 뗀다.
    for (const SharedPtr<MenuAnchor>& anchor : {menu_, pickerAnchor_}) {
        if (anchor) {
            anchor->Close();
            anchor->SetOnOpenChanged({});
            anchor->DisconnectMenu();
        }
    }
}

Result<void> GradientEditor::MakeHint(GradientStopKind kind, SharedPtr<TextLabel>& out) noexcept {
    auto label = MakePlainLabel(allocator_, shaper_,
                                kind == GradientStopKind::Color ? Text(GradientColorHintText)
                                                                : Text(GradientOpacityHintText),
                                fontSize_);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    label.Value()->SetColor(ColorRef::FromTheme(ThemeSlot::AccentGray));
    label.Value()->SetVisibility(Visibility::Collapsed);
    out = label.Value();
    return TryAddChild(out);
}

Result<void> GradientEditor::Initialize(const Args& args) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !math::IsFinite(args.fontSize) || args.fontSize < 0 ||
        !IsValidRange(args.time)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto table = UniquePtr<GradientStopTable>::TryMake(allocator_, allocator_);
    auto drag = UniquePtr<CurveKeyDrag>::TryMake(allocator_, allocator_);
    auto warning = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto menu = MenuAnchor::MakeContextAnchor(allocator_);
    auto picker = MenuAnchor::MakeContextAnchor(allocator_);
    if (!table || !drag || !warning || !menu || !picker) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    fontSize_ = args.fontSize > 0 ? args.fontSize : SmallFontSize;
    auto ready = MakeHint(GradientStopKind::Color, colorHint_);
    if (ready) {
        ready = MakeHint(GradientStopKind::Opacity, opacityHint_);
    }

    if (ready) {
        warning.Value()->SetDesiredSize(GradientWarningSize);
        ready = warning.Value()->SetStyleBrush(
            StyleBrush::Svg(icons::Warning, GradientWarningSize, ThemeSlot::Warning));
    }

    if (ready) {
        ready = SetTextToolTip(*warning.Value(), allocator_, shaper_, GradientUnpairedText);
    }

    for (const SharedPtr<Element>& child :
         {SharedPtr<Element>(warning.Value()), SharedPtr<Element>(menu.Value()),
          SharedPtr<Element>(picker.Value())}) {
        if (ready) {
            ready = TryAddChild(child);
        }
    }

    if (!ready) {
        return ready;
    }

    warning.Value()->SetVisibility(Visibility::Collapsed);
    menu.Value()->SetMenuFactory(
        MenuAnchor::MenuFactory::CreateRaw(this, &GradientEditor::MakeMenu));
    picker.Value()->SetMenuFactory(
        MenuAnchor::MenuFactory::CreateRaw(this, &GradientEditor::MakePicker));
    // 메뉴의 숫자 칸을 끌다가 닫혀도 편집을 끝낸다.
    menu.Value()->SetOnOpenChanged(Delegate<void(bool)>::CreateLambda([this](bool open) noexcept {
        if (!open) {
            FinishLive(true);
        }
    }));
    picker.Value()->SetOnOpenChanged(Delegate<void(bool)>::CreateLambda([this](bool open) noexcept {
        if (open) {
            return;
        }

        if (const SharedPtr<ColorPicker> closing = picker_.Lock()) {
            closing->NotifyClosed();
        }

        picker_.Reset();
        FinishLive(true);
    }));
    table_ = Move(table.Value());
    drag_ = Move(drag.Value());
    warning_ = warning.Value();
    menu_ = menu.Value();
    pickerAnchor_ = picker.Value();
    listener_ = args.listener;
    themes_ = args.themes;
    time_ = args.time;
    clampToView_ = args.clampToView;
    showStops_ = args.showStops;
    separate_ = args.separateOpacity;
    initialized_ = true;
    return Result<void>::Success();
}

Result<void> GradientEditor::SetSources(const GradientSources& sources) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 앞 소스에 남은 편집을 먼저 끝낸다.
    CancelGesture();
    FinishLive(false);
    menu_->Close();
    pickerAnchor_->Close();
    if (auto set = table_->SetSources(sources); !set) {
        return set;
    }

    SelectMark({});
    StopsChanged();
    return Result<void>::Success();
}

Result<void> GradientEditor::SetTimeRange(const Interval<double>& time) noexcept {
    if (!IsValidRange(time)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!(time == time_)) {
        time_ = time;
        barDirty_ = true;
        InvalidateArrangement();
        InvalidatePaint();
    }

    return Result<void>::Success();
}

const Interval<double>& GradientEditor::TimeRange() const noexcept {
    return time_;
}

void GradientEditor::SetSeparateOpacity(bool separate) noexcept {
    if (separate != separate_) {
        separate_ = separate;
        InvalidatePaint();
    }
}

bool GradientEditor::IsSeparateOpacity() const noexcept {
    return separate_;
}

Span<const GradientStopMark> GradientEditor::Stops(GradientStopKind kind) const noexcept {
    return table_ ? table_->Stops(kind) : Span<const GradientStopMark>{};
}

bool GradientEditor::HasUnpairedKeys() const noexcept {
    return table_ && table_->HasUnpairedKeys();
}

LinearColor GradientEditor::ColorAt(double time) const noexcept {
    return table_ ? table_->ColorAt(time) : LinearColor{0, 0, 0, 1};
}

const Optional<GradientStopMark>& GradientEditor::Selected() const noexcept {
    return selected_;
}

Result<void> GradientEditor::Select(GradientStopKind kind, usize index) noexcept {
    const Span<const GradientStopMark> stops = Stops(kind);
    if (index >= stops.Size()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    SelectMark(stops[index]);
    return Result<void>::Success();
}

void GradientEditor::ClearSelection() noexcept {
    SelectMark({});
}

void GradientEditor::SetOnSelectionChanged(ChangedHandler&& handler) noexcept {
    onSelectionChanged_ = Move(handler);
}

void GradientEditor::SelectMark(const Optional<GradientStopMark>& mark, bool sameStop) noexcept {
    const bool same = mark.HasValue() == selected_.HasValue() &&
                      (!mark || (mark->SameKeys(*selected_) && mark->time == selected_->time));
    if (!sameStop && !(mark && selected_ && mark->SameKeys(*selected_))) {
        ++selectionVersion_;
    }

    selected_ = mark;
    if (!same) {
        InvalidatePaint();
        onSelectionChanged_.ExecuteIfBound();
    }
}

void GradientEditor::Refresh() noexcept {
    Sync();
}

void GradientEditor::Sync() noexcept {
    if (!table_ || !table_->Sync()) {
        return;
    }

    StopsChanged();
    if (!selected_) {
        return;
    }

    // 되돌리기는 핸들을 새로 줄 수 있다. 같은 키가 없으면 같은 시간의 정지점이다.
    Optional<GradientStopMark> next;
    for (const GradientStopMark& stop : table_->Stops(selected_->kind)) {
        if (stop.SameKeys(*selected_)) {
            next = stop;
            break;
        }

        if (!next && math::Abs(stop.time - selected_->time) <= KeyOverlapTime) {
            next = stop;
        }
    }

    SelectMark(next, true);
}

void GradientEditor::StopsChanged() noexcept {
    barDirty_ = true;
    const bool empty = showStops_ && table_->HasSources() &&
                       table_->Stops(GradientStopKind::Color).IsEmpty() &&
                       table_->Stops(GradientStopKind::Opacity).IsEmpty();
    const auto show = [](Element& element, bool shown) noexcept {
        element.SetVisibility(shown ? Visibility::HitTestInvisible : Visibility::Collapsed);
    };
    show(*colorHint_, empty && table_->IsEditable(GradientStopKind::Color));
    show(*opacityHint_, empty && table_->IsEditable(GradientStopKind::Opacity));
    warning_->SetVisibility(showStops_ && table_->HasUnpairedKeys() ? Visibility::Visible
                                                                    : Visibility::Collapsed);
    InvalidateArrangement();
    InvalidatePaint();
}

void GradientEditor::StartPolling() noexcept {
    if (poll_) {
        return;
    }

    Application* app = Application::Find(*this);
    const SharedPtr<Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    if (!app || !self) {
        return;
    }

    auto timer = app->StartFrameTimer(
        self, Delegate<void(double)>::CreateLambda([this](double) noexcept { Sync(); }));
    if (!timer) {
        Log::Warning(LogGradientEditor,
                     "The gradient editor cannot follow outside changes: {Error}",
                     ErrorCodeName(timer.Error()));
        return;
    }

    poll_ = timer.Value();
}

Box2<float> GradientEditor::BarBox() const noexcept {
    const Vec2 size = GetGeometry().size;
    if (!showStops_) {
        return {{0, 0}, size};
    }

    const float side = icons::GradientStopSize.x * 0.5f;
    const float strip = icons::GradientStopSize.y;
    const float bottom = table_ && table_->HasAlpha() ? strip : 0.0f;
    return {{side, strip}, {math::Max(side, size.x - side), math::Max(strip, size.y - bottom)}};
}

float GradientEditor::TimeToX(double time) const noexcept {
    const Box2<float> bar = BarBox();
    return bar.min.x + static_cast<float>((time - time_.min) / time_.Size() *
                                          static_cast<double>(bar.max.x - bar.min.x));
}

double GradientEditor::XToTime(float x) const noexcept {
    const Box2<float> bar = BarBox();
    const float width = bar.max.x - bar.min.x;
    return width > 0 ? time_.min + static_cast<double>((x - bar.min.x) / width) * time_.Size()
                     : time_.min;
}

Vec2 GradientEditor::StopPosition(const GradientStopMark& stop) const noexcept {
    const float half = icons::GradientStopSize.y * 0.5f;
    const float y = stop.kind == GradientStopKind::Color ? half : GetGeometry().size.y - half;
    return GetGeometry().render.Apply({TimeToX(stop.time), y});
}

Result<void> GradientEditor::SampleBar() noexcept {
    colorBar_.Clear();
    opacityBar_.Clear();
    transparent_ = false;
    const Box2<float> bar = BarBox();
    const float width = bar.max.x - bar.min.x;
    if (!(width > 0) || !(bar.max.y > bar.min.y) || !table_->HasSources()) {
        return Result<void>::Success();
    }

    const auto steps = math::Max(static_cast<usize>(width / GradientSampleStep), usize{1});
    auto reserved = colorBar_.TryReserve(steps + 1);
    if (reserved) {
        reserved = opacityBar_.TryReserve(steps + 1);
    }

    if (!reserved) {
        return reserved;
    }

    for (usize i = 0; i <= steps; ++i) {
        const float at = static_cast<float>(i) / static_cast<float>(steps);
        const LinearColor color =
            table_->ColorAt(time_.min + static_cast<double>(at) * time_.Size());
        const float alpha = math::Clamp(color.a, 0.0f, 1.0f);
        transparent_ = transparent_ || alpha < 1;
        (void)colorBar_.TryPushBack({at, {color.r, color.g, color.b, alpha}});
        (void)opacityBar_.TryPushBack({at, {alpha, alpha, alpha, 1}});
    }

    return Result<void>::Success();
}

Vec2 GradientEditor::ComputeDesiredSize(float) const noexcept {
    return GradientEditorDefaultSize;
}

Result<void> GradientEditor::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    StartPolling();
    if (barDirty_ || !(barSize_ == geometry.size)) {
        barDirty_ = false;
        barSize_ = geometry.size;
        if (auto sampled = SampleBar(); !sampled) {
            Log::Warning(LogGradientEditor, "The gradient bar could not be sampled: {Error}",
                         ErrorCodeName(sampled.Error()));
        }
    }

    const auto place = [&geometry](Element& child, Vec2 size, Vec2 at) noexcept {
        return child.ArrangeIfNeeded(geometry.MakeChild(size, {1, 0, 0, 1, at.x, at.y}, {}, {}));
    };
    // 안내 글은 자기 줄의 가운데다.
    const float strip = icons::GradientStopSize.y;
    const auto placeHint = [&](TextLabel& hint, float top) noexcept {
        const Vec2 size = hint.GetDesiredSize();
        return place(hint, size,
                     {(geometry.size.x - size.x) * 0.5f, top + (strip - size.y) * 0.5f});
    };
    auto placed = placeHint(*colorHint_, 0);
    if (placed) {
        placed = placeHint(*opacityHint_, geometry.size.y - strip);
    }

    if (placed) {
        const Box2<float> bar = BarBox();
        placed = place(*warning_, GradientWarningSize,
                       {bar.max.x - GradientWarningSize.x - GradientWarningGap,
                        (bar.min.y + bar.max.y - GradientWarningSize.y) * 0.5f});
    }

    // 팝업 자리는 원점에 크기 0이다(지점은 OpenAt이 준다).
    if (placed) {
        placed = place(*menu_, {}, {});
    }

    return placed ? place(*pickerAnchor_, {}, {}) : Move(placed);
}

Result<void> GradientEditor::AddStop(GradientStopKind kind, double time,
                                     const Optional<LinearColor>& color) noexcept {
    if (editing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!math::IsFinite(time) || (color && !color->IsFinite())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!table_ || !table_->IsEditable(kind)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Sync();
    const auto selectAt = [this, kind, time]() noexcept {
        for (const GradientStopMark& stop : table_->Stops(kind)) {
            if (math::Abs(stop.time - time) <= KeyOverlapTime) {
                SelectMark(stop);
                return true;
            }
        }

        return false;
    };
    if (selectAt()) {
        return Result<void>::Success();
    }

    // 짝 없는 키가 있으면 두고, 없는 채널만 채운다.
    struct Added {
        CurveSource* source = nullptr;
        CurveKeyHandle key;
    };
    Added added[GradientChannelCount];
    usize count = 0;
    editing_ = true;
    if (listener_) {
        listener_->BeginEdit(GradientAddText);
    }

    Result<void> result = Result<void>::Success();
    for (usize channel = FirstChannel(kind); result && channel < LastChannel(kind); ++channel) {
        const Span<const CurveKeyView> keys = table_->Keys(channel);
        if (FindKeyAt(keys, time) != nullptr) {
            continue;
        }

        CurveKeyShape shape;
        shape.interp = CurveInterp::Linear;
        for (const CurveKeyView& key : keys) {
            if (key.time > time) {
                break;
            }

            shape.interp = key.shape.interp;
        }

        CurveSource& source = *table_->Source(channel);
        const double value = color            ? static_cast<double>(Component(*color, channel))
                             : keys.IsEmpty() ? 1.0
                                              : source.Evaluate(time);
        auto key = source.AddKey(time, value, shape);
        if (!key) {
            result = Result<void>::Failure(key.Error());
            break;
        }

        added[count++] = {&source, key.Value()};
    }

    for (usize i = 0; !result && i < count; ++i) {
        if (auto removed = added[i].source->RemoveKeys({&added[i].key, 1}); !removed) {
            Log::Error(LogGradientEditor,
                       "A partly added gradient stop could not be removed: {Error}",
                       ErrorCodeName(removed.Error()));
        }
    }

    editing_ = false;
    if (listener_) {
        listener_->EndEdit(static_cast<bool>(result));
    }

    Sync();
    if (result) {
        (void)selectAt();
    }

    return result;
}

Result<void> GradientEditor::RemoveSelected() noexcept {
    if (editing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    Sync();
    if (!selected_) {
        return Result<void>::Success();
    }

    const GradientStopMark stop = *selected_;
    if (!table_->IsEditable(stop.kind)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    editing_ = true;
    if (listener_) {
        listener_->BeginEdit(GradientRemoveText);
    }

    // 지운 키는 같은 핸들로 되살릴 수 없다. 하나라도 지웠으면 묶음을 남겨 되돌릴 수 있게 한다.
    const usize first = FirstChannel(stop.kind);
    usize removed = 0;
    Result<void> result = Result<void>::Success();
    for (; result && removed < stop.KeyCount(); ++removed) {
        result = table_->Source(first + removed)->RemoveKeys({&stop.keys[removed], 1});
    }

    editing_ = false;
    if (listener_) {
        listener_->EndEdit(result || removed > 1);
    }

    SelectMark({});
    Sync();
    return result;
}

Result<void> GradientEditor::OpenEdit(const Text& label) noexcept {
    if (editing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    Sync();
    if (!selected_ || !table_->IsEditable(selected_->kind)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    drag_->Clear();
    const usize first = FirstChannel(selected_->kind);
    for (usize i = 0; i < selected_->KeyCount(); ++i) {
        const usize channel = first + i;
        for (const CurveKeyView& key : table_->Keys(channel)) {
            if (!(key.handle == selected_->keys[i])) {
                continue;
            }

            if (auto added =
                    drag_->AddCurve(ChannelId(channel), *table_->Source(channel), {&key, 1});
                !added) {
                drag_->Clear();
                return added;
            }
        }
    }

    editing_ = true;
    if (listener_) {
        listener_->BeginEdit(label);
    }

    return Result<void>::Success();
}

Result<void> GradientEditor::WriteTime(double time, EditChange change) noexcept {
    Result<void> written = Result<void>::Success();
    for (usize i = 0; written && i < drag_->CurveCount(); ++i) {
        written = drag_->MoveTo(i, time, {}, change);
    }

    return written;
}

Result<void> GradientEditor::WriteColor(const LinearColor& color, EditChange change) noexcept {
    Result<void> written = Result<void>::Success();
    for (usize i = 0; written && i < drag_->CurveCount(); ++i) {
        const float value = Component(color, ChannelOf(drag_->CurveAt(i)));
        written = drag_->MoveTo(i, {}, static_cast<double>(value), change);
    }

    return written;
}

Result<void> GradientEditor::CloseEdit(bool apply) noexcept {
    // 제자리로 돌려놓았으면 바뀐 것이 없으니 기록을 남기지 않는다.
    apply = apply && drag_->HasMoved();
    Result<void> closed = apply ? drag_->Finish() : Result<void>::Success();
    const bool applied = apply && closed;
    if (applied) {
        // 옮긴 자리는 확정됐다. 겹친 정지점을 못 지워도 편집은 남는다.
        closed = drag_->RemoveOverlapped();
    } else if (auto restored = drag_->Cancel(); !restored) {
        Log::Error(LogGradientEditor, "A gradient stop could not be restored: {Error}",
                   ErrorCodeName(restored.Error()));
        closed = closed ? Move(restored) : Move(closed);
    }

    drag_->Clear();
    editing_ = false;
    if (listener_) {
        listener_->EndEdit(applied);
    }

    Sync();
    return closed;
}

Result<void> GradientEditor::SetSelectedTime(double time) noexcept {
    if (!math::IsFinite(time)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Sync();
    if (!selected_ || selected_->time == time) {
        return Result<void>::Success();
    }

    if (auto opened = OpenEdit(GradientSetTimeText); !opened) {
        return opened;
    }

    auto written = WriteTime(time, EditChange::Interactive);
    auto closed = CloseEdit(static_cast<bool>(written));
    return written ? Move(closed) : Move(written);
}

Result<void> GradientEditor::OpenColorEdit() noexcept {
    const bool opacity = selected_ && selected_->kind == GradientStopKind::Opacity;
    return OpenEdit(opacity ? Text(GradientSetOpacityText) : Text(GradientSetColorText));
}

LinearColor GradientEditor::SelectedColor() const noexcept {
    return selected_ ? table_->ColorAt(selected_->time) : LinearColor{0, 0, 0, 1};
}

Result<void> GradientEditor::SetSelectedColor(const LinearColor& color) noexcept {
    if (!color.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Sync();
    if (!selected_) {
        return Result<void>::Success();
    }

    const LinearColor now = SelectedColor();
    const bool opacity = selected_->kind == GradientStopKind::Opacity;
    if (opacity ? color.a == now.a : color.r == now.r && color.g == now.g && color.b == now.b) {
        return Result<void>::Success();
    }

    if (auto opened = OpenColorEdit(); !opened) {
        return opened;
    }

    auto written = WriteColor(color, EditChange::Interactive);
    auto closed = CloseEdit(static_cast<bool>(written));
    return written ? Move(closed) : Move(written);
}

void GradientEditor::WriteLive(const LinearColor& color) noexcept {
    auto written = editing_ ? Result<void>::Success() : OpenColorEdit();
    if (written) {
        written = WriteColor(color, EditChange::Interactive);
        Sync();
    }

    if (!written) {
        Log::Warning(LogGradientEditor, "The gradient stop could not be changed: {Error}",
                     ErrorCodeName(written.Error()));
    }
}

void GradientEditor::FinishLive(bool apply) noexcept {
    // 끌기는 자기 손으로 끝난다.
    if (!editing_ || gesture_ == Gesture::MoveStop) {
        return;
    }

    if (auto closed = CloseEdit(apply); !closed) {
        Log::Warning(LogGradientEditor, "The gradient stop edit could not be finished: {Error}",
                     ErrorCodeName(closed.Error()));
    }
}

bool GradientEditor::IsDraggingStop() const noexcept {
    return gesture_ == Gesture::MoveStop;
}

AccessibleRole GradientEditor::GetAccessibleRole() const noexcept {
    return AccessibleRole::Image;
}

Text GradientEditor::DefaultAccessibleText() const noexcept {
    return GradientSummaryText.Format({{"Colors", Stops(GradientStopKind::Color).Size()},
                                       {"Opacities", Stops(GradientStopKind::Opacity).Size()}});
}

} // namespace rocks::ui
