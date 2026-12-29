#include "AnimationBlendGridView.h"

#include "../EditorAnimationLog.h"
#include "AnimationBlendGridIcons.h"
#include "AnimationBlendGridMetrics.h"
#include "AnimationBlendGridSource.h"
#include "AnimationBlendGridTexts.h"

#include <AnimationRuntime/Blend/AnimationBlendInput.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <ToolElements/Editing/ElementInput.h>
#include <ToolElements/Editing/ReplaceHandler.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

#include <Base/InitializerList.h>

// 격자 화면의 자료, 배치, 글자다(Docs/Design/AnimationBlend 10.5절). 그리기는
// AnimationBlendGridViewPaint.cpp, 입력은 AnimationBlendGridViewInput.cpp에 있다.

namespace rocks::editor {

namespace animation_blend_grid_view {

constexpr TextLiteral NoClipText =
    Loc("AnimationBlendEditor.Grid.NoAnimation", "No Animation Set",
        {.note = "Shown in place of the name of a blend sample without an animation."});
constexpr TextLiteral SampleTitleText =
    Loc("AnimationBlendEditor.Grid.SampleTitle", "{Name} ({Index})",
        {.note = "Name of a blend sample: its animation and its number."});
constexpr TextLiteral SampleFrameTitleText =
    Loc("AnimationBlendEditor.Grid.SampleFrameTitle", "{Name} ({Index}) (Frame {Frame})",
        {.note = "Name of a blend sample that uses a single frame of its animation."});
constexpr TextLiteral EmptyText =
    Loc("AnimationBlendEditor.Grid.Empty",
        "Drag and drop animations from the Asset Browser to place samples");
constexpr TextLiteral WeightText = Invariant("{Weight, number, percent}");
constexpr TextLiteral NumberText = Invariant("{Value, number}");
constexpr TextLiteral PairText = Invariant("{X}, {Y}");
constexpr TextLiteral UnknownText = Invariant("-");
constexpr TextLiteral AxisValueText = Loc("AnimationBlendEditor.Grid.AxisValue", "{Name}: {Value}",
                                          {.note = "Tooltip line: a blend axis and its value."});
constexpr TextLiteral FrameText =
    Loc("AnimationBlendEditor.Grid.Frame", "Frame: {Frame}",
        {.note = "Tooltip line of a blend sample that uses a single frame."});
constexpr TextLiteral PreviewText = Loc("AnimationBlendEditor.Grid.PreviewValue", "Preview Value",
                                        {.note = "Tooltip title of the preview point."});
constexpr TextLiteral ZeroSelfWeightText =
    Loc("AnimationBlendEditor.Grid.SelfWeightZero", "Self weight is zero",
        {.note = "Tooltip line: the sample has no weight at its own position."});
constexpr TextLiteral LowSelfWeightText =
    Loc("AnimationBlendEditor.Grid.SelfWeightLow", "Self weight is low: {Weight}",
        {.note = "Tooltip line: the sample has little weight at its own position."});
constexpr TextLiteral SelfWeightText =
    Loc("AnimationBlendEditor.Grid.SelfWeight", "Self weight: {Weight}",
        {.note = "Tooltip line: the weight of the sample at its own position."});
constexpr TextLiteral SummaryText =
    Loc("AnimationBlendEditor.Grid.Summary",
        "{Samples, plural, one {# blend sample} other {# blend samples}}",
        {.note = "Screen reader summary of the blend grid."});

// 너무 얇거나 작은 삼각형이다(범위로 나눈 좌표 — UE와 같다). 내각이 1도보다 작거나, 넓이가 이보다
// 작다.
constexpr double ThinAngleCosine = 0.99984769515639;
constexpr double ThinArea = 5.0e-4;
// 자기 자리의 가중이 이보다 1에 가까우면 알리지 않는다.
constexpr float FullSelfWeightTolerance = 1.0e-3f;

bool IsThin(const AnimationBlendLayout& layout, const AnimationBlendTriangle& triangle) noexcept {
    Vec2d corners[AnimationBlendTriangle::VertexCount];
    for (uint32 i = 0; i < AnimationBlendTriangle::VertexCount; ++i) {
        corners[i] = layout.positions[triangle.samples[i]];
    }

    if (math::Abs(Cross(corners[1] - corners[0], corners[2] - corners[0])) * 0.5 < ThinArea) {
        return true;
    }

    for (uint32 i = 0; i < AnimationBlendTriangle::VertexCount; ++i) {
        const Vec2d next = corners[(i + 1) % AnimationBlendTriangle::VertexCount] - corners[i];
        const Vec2d last = corners[(i + 2) % AnimationBlendTriangle::VertexCount] - corners[i];
        if (Dot(next, last) > ThinAngleCosine * next.Length() * last.Length()) {
            return true;
        }
    }

    return false;
}

Text ShowNumber(double value) noexcept {
    return math::IsFinite(value) ? NumberText.Format({{"Value", value}}) : Text(UnknownText);
}

} // namespace animation_blend_grid_view

AnimationBlendGridView::AnimationBlendGridView(Allocator& allocator,
                                               SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), axes_(allocator),
      layout_(allocator), thin_(allocator), samples_(allocator), labels_(allocator),
      tags_(allocator), scratch_(allocator), dropMarks_(allocator) {
    SetClipToBounds(true);
}

AnimationBlendGridView::~AnimationBlendGridView() noexcept {
    // 처리기의 주인이 먼저 사라졌을 수 있으므로 소스의 묶음만 닫는다.
    if (gesture_ == Gesture::MoveSample) {
        source_->EndEdit(false);
    }
}

Result<void> AnimationBlendGridView::Initialize(const Args& args) noexcept {
    if (isInitialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !math::IsFinite(args.fontSize) || args.fontSize < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!args.readOnly) {
        if (auto tip = SetOwnToolTipFactory(
                ToolTipFactory::CreateLambda([this]() noexcept { return MakeHoverToolTip(); }));
            !tip) {
            return tip;
        }

        auto menu = ui::MenuAnchor::MakeContextAnchor(allocator_);
        if (!menu) {
            return Result<void>::Failure(menu.Error());
        }

        if (auto added = TryAddChild(menu.Value()); !added) {
            return added;
        }

        menu_ = menu.Value();
    }

    source_ = args.source;
    readOnly_ = args.readOnly;
    showsAxes_ = args.showsAxes;
    fontSize_ = args.fontSize > 0 ? args.fontSize : ui::SmallFontSize;
    isInitialized_ = true;
    ViewChanged();
    return Result<void>::Success();
}

void AnimationBlendGridView::SetSource(AnimationBlendGridSource* source) noexcept {
    if (source == source_) {
        return;
    }

    EndGesture(false);
    isHeld_ = false;
    source_ = source;
    isRead_ = false;
    hasLayout_ = false;
    axes_.Clear();
    samples_.Clear();
    thin_.Clear();
    PlaceSamples();
    dropMarks_.Clear();
    SetHovered({});
    ChangeSelection({});
    ViewChanged();
    StateChanged();
}

AnimationBlendGridSource* AnimationBlendGridView::Source() const noexcept {
    return source_;
}

void AnimationBlendGridView::SetOptions(const AnimationBlendGridOptions& options) noexcept {
    if (!(options == options_)) {
        options_ = options;
        PlaceSamples();
        ViewChanged();
    }
}

const AnimationBlendGridOptions& AnimationBlendGridView::Options() const noexcept {
    return options_;
}

void AnimationBlendGridView::SetPreview(const Optional<Vec2d>& input,
                                        const Optional<Vec2d>& smoothed) noexcept {
    const auto usable = [](const Optional<Vec2d>& value) noexcept {
        return value && math::IsFinite(value->x) && math::IsFinite(value->y) ? value
                                                                             : Optional<Vec2d>{};
    };
    const Optional<Vec2d> nextInput = usable(input);
    const Optional<Vec2d> nextSmoothed = nextInput ? usable(smoothed) : Optional<Vec2d>{};
    if (gesture_ == Gesture::MovePreview) {
        if (nextInput) {
            // 끄는 동안의 자리는 사용자가 정한다. 완화한 점만 따라간다.
            if (!(nextSmoothed == smoothed_)) {
                smoothed_ = nextSmoothed;
                PreviewChanged();
            }

            return;
        }

        // 점이 없어졌다. 되돌릴 자리도 없다.
        gesture_ = Gesture::None;
        StateChanged();
    }

    if (nextInput == preview_ && nextSmoothed == smoothed_) {
        return;
    }

    if (nextInput.HasValue() != preview_.HasValue()) {
        StateChanged();
    }

    preview_ = nextInput;
    smoothed_ = nextSmoothed;
    PreviewChanged();
}

const Optional<Vec2d>& AnimationBlendGridView::Preview() const noexcept {
    return preview_;
}

void AnimationBlendGridView::SetOnPreviewMoved(PreviewHandler&& handler) noexcept {
    ui::ReplaceHandler(onPreviewMoved_, Move(handler));
}

void AnimationBlendGridView::SetOnSelectionChanged(ChangedHandler&& handler) noexcept {
    ui::ReplaceHandler(onSelectionChanged_, Move(handler));
}

void AnimationBlendGridView::SetOnStateChanged(ChangedHandler&& handler) noexcept {
    ui::ReplaceHandler(onStateChanged_, Move(handler));
}

void AnimationBlendGridView::SetOnRightClick(ClickHandler&& handler) noexcept {
    ui::ReplaceHandler(onRightClick_, Move(handler));
}

void AnimationBlendGridView::SetOnDoubleClick(ClickHandler&& handler) noexcept {
    ui::ReplaceHandler(onDoubleClick_, Move(handler));
}

void AnimationBlendGridView::SetOnKey(KeyHandler&& handler) noexcept {
    ui::ReplaceHandler(onKey_, Move(handler));
}

void AnimationBlendGridView::SetDropHandler(AnimationBlendGridDropHandler&& handler) noexcept {
    ui::ReplaceHandler(dropHandler_.over, Move(handler.over));
    ui::ReplaceHandler(dropHandler_.drop, Move(handler.drop));
    ui::ReplaceHandler(dropHandler_.leave, Move(handler.leave));
}

void AnimationBlendGridView::SetDropMarks(Span<const AnimationBlendDropMark> marks) noexcept {
    bool isSame = marks.Size() == dropMarks_.Size();
    for (usize i = 0; isSame && i < marks.Size(); ++i) {
        isSame = marks[i] == dropMarks_[i];
    }

    if (isSame) {
        return;
    }

    dropMarks_.Clear();
    if (auto added = dropMarks_.TryAppend(marks); !added) {
        Log::Warning(LogEditorAnimation, "The drop positions could not be shown: {Error}",
                     ErrorCodeName(added.Error()));
    }

    InvalidatePaint();
}

Span<const AnimationBlendDropMark> AnimationBlendGridView::DropMarks() const noexcept {
    return dropMarks_.View();
}

void AnimationBlendGridView::SetMenuFactory(ui::MenuAnchor::MenuFactory&& factory) noexcept {
    if (!menu_) {
        return;
    }

    if (factory.IsBound()) {
        menu_->SetMenuFactory(Move(factory));
    } else {
        menu_->DisconnectMenu();
    }
}

ui::MenuAnchor* AnimationBlendGridView::Menu() const noexcept {
    return menu_.Get();
}

void AnimationBlendGridView::ViewChanged() noexcept {
    dirty_ = true;
    InvalidateArrangement();
    InvalidatePaint();
}

void AnimationBlendGridView::PreviewChanged() noexcept {
    UpdateWeights();
    // 가중과 끄는 값은 글자라 다시 놓아야 한다. 그 밖에는 점과 원만 옮긴다.
    if (showsDetail_ || gesture_ == Gesture::MovePreview) {
        ViewChanged();
    } else {
        InvalidatePaint();
    }
}

void AnimationBlendGridView::StateChanged() noexcept {
    isStateStale_ = true;
}

void AnimationBlendGridView::ApplyTextContext(const ui::UiHostServices& host) noexcept {
    Element::ApplyTextContext(host);
    ViewChanged();
}

void AnimationBlendGridView::StartPolling() noexcept {
    if (poll_) {
        return;
    }

    ui::Application* app = ui::Application::Find(*this);
    const SharedPtr<ui::Element> self =
        Parent() ? Parent()->FindChild(this) : SharedPtr<ui::Element>{};
    if (!app || !self) {
        return;
    }

    auto timer = app->StartFrameTimer(
        self, Delegate<void(double)>::CreateLambda([this](double) noexcept { Poll(); }));
    if (!timer) {
        Log::Warning(LogEditorAnimation, "The blend grid cannot follow outside changes: {Error}",
                     ErrorCodeName(timer.Error()));
        return;
    }

    poll_ = timer.Value();
}

void AnimationBlendGridView::Refresh() noexcept {
    Poll();
}

void AnimationBlendGridView::Poll() noexcept {
    Sync();
    if (!readOnly_) {
        const ui::ModifierKeys keys = ui::ModifiersOf(*this, pointerUser_);
        if (gesture_ == Gesture::MoveSample && keys.shift != snapsMove_) {
            UpdateSampleMove(keys.shift);
        }

        const bool showsDetail = keys.alt && (isOver_ || IsDragging());
        if (showsDetail != showsDetail_) {
            showsDetail_ = showsDetail;
            ViewChanged();
        }
    }

    if (isStateStale_) {
        isStateStale_ = false;
        onStateChanged_.ExecuteIfBound();
    }
}

void AnimationBlendGridView::Sync() noexcept {
    if (source_ == nullptr) {
        return;
    }

    const uint64 revision = source_->Revision();
    if (isRead_ && revision == revision_) {
        return;
    }

    const usize count = samples_.Size();
    const Optional<ShownSample> chosen = IsSampleShown(selected_)
                                             ? Optional<ShownSample>(samples_[*selected_])
                                             : Optional<ShownSample>{};

    // 읽지 못해도 같은 번호를 다시 읽지 않는다. 프레임마다 같은 경고가 나온다.
    isRead_ = true;
    revision_ = revision;
    if (auto read = ReadSource(); !read) {
        hasLayout_ = false;
        samples_.Clear();
        Log::Warning(LogEditorAnimation, "The blend samples could not be read: {Error}",
                     ErrorCodeName(read.Error()));
    }

    // 배치를 기다리지 않는다. 같은 사건에서 바로 표본을 찾거나 값을 구할 수 있다.
    PlaceSamples();
    UpdateWeights();
    const Optional<uint32> kept = chosen
                                      ? FindSame(*chosen, samples_.Size() == count)
                                      : (IsSampleShown(selected_) ? selected_ : Optional<uint32>{});
    if (!(kept == selected_)) {
        // 끌던 표본이 밖에서 없어졌거나 번호가 밀렸다. 점을 끌고 있었으면 그대로 둔다.
        if (gesture_ == Gesture::MoveSample || gesture_ == Gesture::PressSample) {
            EndGesture(false);
        }

        ChangeSelection(kept);
    }

    if (hovered_.sample && !IsSampleShown(hovered_.sample)) {
        SetHovered({});
    }

    ViewChanged();
    StateChanged();
}

Optional<uint32> AnimationBlendGridView::FindSame(const ShownSample& sample,
                                                  bool isSameCount) const noexcept {
    // 수가 그대로면 번호도 그대로다. 클립을 바꾸거나 옮긴 것은 같은 표본이다.
    if (isSameCount && (samples_[*selected_].clip == sample.clip ||
                        samples_[*selected_].position == sample.position)) {
        return selected_;
    }

    // 지우기, 더하기, 되돌리기로 번호가 밀렸다. 같은 클립을 쓰는 이웃과 헷갈리지 않게 둘 다 본다.
    for (uint32 index = 0; index < samples_.Size(); ++index) {
        if (samples_[index].clip == sample.clip && samples_[index].position == sample.position) {
            return index;
        }
    }

    return {};
}

Result<void> AnimationBlendGridView::ReadSource() noexcept {
    using animation_blend_grid_view::IsThin;
    hasLayout_ = false;
    usesGrid_ = source_->UsesGrid();
    triangle_ = 0;
    axes_.Clear();
    samples_.Clear();
    thin_.Clear();
    if (auto added = axes_.TryAppend(source_->Axes()); !added) {
        return added;
    }

    const Span<const AnimationBlendSample> samples = source_->Samples();
    if (auto reserved = samples_.TryReserve(samples.Size()); !reserved) {
        return reserved;
    }

    for (usize i = 0; i < samples.Size(); ++i) {
        const bool isInvalid = !source_->SampleIssue(static_cast<uint32>(i)).IsEmpty();
        (void)samples_.TryPushBack({.clip = source_->SampleClip(static_cast<uint32>(i)),
                                    .position = samples[i].position,
                                    .isInvalid = isInvalid});
    }

    // 나누는 함수는 배치가 맞는 값만 받는다.
    if (source_->HasPlacementIssue()) {
        return Result<void>::Success();
    }

    AnimationBlendLayout built(allocator_);
    if (auto made =
            BuildAnimationBlendLayout(axes_.View(), samples, usesGrid_, source_->Diagonal(), built);
        !made) {
        return made;
    }

    // 재생은 같은 한 장을 쓰는 표본을 하나로 합친다. 화면은 저마다의 가중을 제자리에 보인다.
    for (usize i = 0; i < built.mergedSamples.Size(); ++i) {
        built.mergedSamples[i] = static_cast<uint16>(i);
    }

    for (const AnimationBlendTriangle& triangle : built.triangles) {
        if (auto added = thin_.TryPushBack(IsThin(built, triangle)); !added) {
            return added;
        }
    }

    layout_ = Move(built);
    hasLayout_ = true;
    for (usize i = 0; usesGrid_ && i < samples_.Size(); ++i) {
        AnimationBlendWeights weights;
        FindAnimationBlendWeights(axes_.View(), layout_, Vec2d(samples_[i].position), triangle_,
                                  weights);
        samples_[i].selfWeight = 0.0f;
        for (const AnimationBlendWeight& weight : weights) {
            if (weight.sample == i) {
                samples_[i].selfWeight = weight.weight;
            }
        }
    }

    return Result<void>::Success();
}

void AnimationBlendGridView::PlaceSamples() noexcept {
    transform_ =
        AnimationBlendGridTransform(axes_.View(), GetGeometry().size, margin_, options_.stretches);
    for (ShownSample& sample : samples_) {
        sample.center = transform_.ToLocal(Vec2d(sample.position), transform_.Area());
    }
}

void AnimationBlendGridView::UpdateWeights() noexcept {
    for (ShownSample& sample : samples_) {
        sample.weight = 0.0f;
    }

    const Optional<Vec2d>& input = smoothed_ ? smoothed_ : preview_;
    if (!hasLayout_ || !input) {
        return;
    }

    AnimationBlendWeights weights;
    FindAnimationBlendWeights(axes_.View(), layout_, *input, triangle_, weights);
    for (const AnimationBlendWeight& weight : weights) {
        samples_[weight.sample].weight = weight.weight;
    }
}

const AnimationBlendGridTransform& AnimationBlendGridView::Transform() const noexcept {
    return transform_;
}

usize AnimationBlendGridView::TriangleCount() const noexcept {
    return hasLayout_ && !usesGrid_ ? layout_.triangles.Size() : 0;
}

bool AnimationBlendGridView::IsThinTriangle(usize triangle) const noexcept {
    return triangle < TriangleCount() && thin_[triangle];
}

bool AnimationBlendGridView::IsSampleShown(const Optional<uint32>& sample) const noexcept {
    return sample && *sample < samples_.Size();
}

Vec2 AnimationBlendGridView::SampleCenter(uint32 sample) const noexcept {
    return sample < samples_.Size() ? samples_[sample].center : Vec2{};
}

float AnimationBlendGridView::SampleWeight(uint32 sample) const noexcept {
    return sample < samples_.Size() ? samples_[sample].weight : 0.0f;
}

float AnimationBlendGridView::SelfWeight(uint32 sample) const noexcept {
    return sample < samples_.Size() ? samples_[sample].selfWeight : 0.0f;
}

Box2<float> AnimationBlendGridView::Bounds() const noexcept {
    return {{0, 0}, GetGeometry().size};
}

Vec2 AnimationBlendGridView::PointCenter(Vec2d value) const noexcept {
    return readOnly_ ? transform_.ToLocal(hasLayout_ ? ClampAnimationBlendInput(axes_.View(), value)
                                                     : value,
                                          transform_.Area())
                     : transform_.ToLocal(value, Bounds());
}

Vec2 AnimationBlendGridView::ComputeDesiredSize(float) const noexcept {
    return AnimationBlendGridViewDefaultSize;
}

Result<void> AnimationBlendGridView::Arrange(const ui::Geometry& geometry) noexcept {
    dirty_ = dirty_ || !(geometry.size == GetGeometry().size);
    SetGeometry(geometry);
    if (!isInitialized_) {
        return Result<void>::Success();
    }

    // 그리기만 하는 화면은 스스로 읽지 않는다. 프레임 타이머가 쉬는 창을 계속 깨운다.
    if (!readOnly_) {
        StartPolling();
    }

    if (!isRead_) {
        Sync();
    }

    if (dirty_) {
        dirty_ = false;
        if (auto rebuilt = Rebuild(); !rebuilt) {
            Log::Warning(LogEditorAnimation, "The blend grid could not lay out its text: {Error}",
                         ErrorCodeName(rebuilt.Error()));
        }
    }

    if (auto arranged = labels_.Arrange(geometry); !arranged || !menu_) {
        return arranged;
    }

    return menu_->ArrangeIfNeeded(geometry.MakeChild({}, {}, {}, {}));
}

Result<void> AnimationBlendGridView::Rebuild() noexcept {
    using blend_grid::TextMargin;
    AnimationBlendGridMargin margin{TextMargin, TextMargin, TextMargin, TextMargin};
    labels_.Begin();
    tags_.Clear();
    for (ShownSample& sample : samples_) {
        sample.isNamed = false;
    }

    axisLabels_ = 0;
    auto built = AddAxisLabels(margin);
    margin_ = margin;
    PlaceSamples();
    if (built) {
        PlaceAxisLabels();
        built = AddTags();
    }

    if (!built) {
        // 일부만 남은 글자는 번호가 어긋난다.
        labels_.Begin();
        tags_.Clear();
        axisLabels_ = 0;
    }

    labels_.End();
    return built;
}

Result<void> AnimationBlendGridView::AddLabel(const Text& text, ui::ColorRef color) noexcept {
    if (auto resolved = ResolveDisplayText(text, scratch_); !resolved) {
        return resolved;
    }

    return labels_.Add(*shaper_, scratch_.View(), fontSize_, color, {0, 0}, {0, 0});
}

Result<void> AnimationBlendGridView::AddAxisLabels(AnimationBlendGridMargin& margin) noexcept {
    using namespace animation_blend_grid_view;
    using namespace blend_grid;
    if (!showsAxes_ || source_ == nullptr) {
        return Result<void>::Success();
    }

    const uint32 count =
        static_cast<uint32>(math::Min(axes_.Size(), static_cast<usize>(AnimationBlendGridAxes)));
    for (uint32 axis = 0; axis < count; ++axis) {
        const Text texts[LabelsPerAxis] = {AnimationBlendAxisTitle(*source_, axis),
                                           ShowNumber(static_cast<double>(axes_[axis].min)),
                                           ShowNumber(static_cast<double>(axes_[axis].max))};
        for (const Text& text : texts) {
            if (auto added = AddLabel(text, ui::ColorRef::FromTheme(ui::ThemeSlot::Foreground));
                !added) {
                return added;
            }
        }
    }

    axisLabels_ = static_cast<usize>(count) * LabelsPerAxis;
    if (count == 0) {
        return Result<void>::Success();
    }

    const Vec2 lowest = labels_.SizeAt(MinimumLabel);
    margin.left = lowest.x * 0.5f + TextMargin;
    margin.right = labels_.SizeAt(MaximumLabel).x * 0.5f + TextMargin;
    margin.bottom = lowest.y + TextMargin * 2;
    if (count == AnimationBlendGridAxes) {
        float width = 0;
        for (usize i = LabelsPerAxis; i < axisLabels_; ++i) {
            width = math::Max(width, labels_.SizeAt(i).x);
        }

        margin.left = math::Max(margin.left, width + TextMargin * 2);
        margin.top = math::Max(margin.top, lowest.y * 0.5f);
    }

    return Result<void>::Success();
}

void AnimationBlendGridView::PlaceAxisLabels() noexcept {
    using namespace blend_grid;
    for (bool& shows : showsAxisName_) {
        shows = false;
    }

    if (axisLabels_ == 0) {
        return;
    }

    const Box2<float>& area = transform_.Area();
    const Vec2 center = (area.min + area.max) * 0.5f;
    {
        const float top = area.max.y + TextMargin;
        const Vec2 name = labels_.SizeAt(NameLabel);
        labels_.MoveTo(MinimumLabel, {area.min.x, top}, {0.5f, 0});
        labels_.MoveTo(MaximumLabel, {area.max.x, top}, {0.5f, 0});
        const float width = name.x + ArrowGap + ArrowSize.x;
        const float left = center.x - width * 0.5f;
        labels_.MoveTo(NameLabel, {left, top}, {0, 0});
        axisArrowAt_[0] = {left + name.x + ArrowGap, top + (name.y - ArrowSize.y) * 0.5f};
        // 양 끝의 값과 겹치면 이름을 그리지 않는다.
        showsAxisName_[0] =
            left >= area.min.x + labels_.SizeAt(MinimumLabel).x * 0.5f + ArrowGap &&
            left + width <= area.max.x - labels_.SizeAt(MaximumLabel).x * 0.5f - ArrowGap;
    }

    if (axisLabels_ > LabelsPerAxis) {
        const usize first = LabelsPerAxis;
        const float right = area.min.x - TextMargin;
        const Vec2 name = labels_.SizeAt(first + NameLabel);
        labels_.MoveTo(first + MinimumLabel, {right, area.max.y}, {1, 0.5f});
        labels_.MoveTo(first + MaximumLabel, {right, area.min.y}, {1, 0.5f});
        const float height = name.y + ArrowSize.y;
        const float top = center.y - height * 0.5f;
        labels_.MoveTo(first + NameLabel, {right, top + ArrowSize.y}, {1, 0});
        axisArrowAt_[1] = {right - (name.x + ArrowSize.x) * 0.5f, top};
        showsAxisName_[1] =
            top >= area.min.y + labels_.SizeAt(first + MaximumLabel).y * 0.5f + ArrowGap &&
            top + height <= area.max.y - labels_.SizeAt(first + MinimumLabel).y * 0.5f - ArrowGap;
    }
}

Result<void> AnimationBlendGridView::AddTag(const Text& text, Vec2 anchor, Vec2 pivot) noexcept {
    using blend_grid::TagPadding;
    if (auto added = AddLabel(text, ui::ColorRef::FromTheme(ui::ThemeSlot::ForegroundHover));
        !added) {
        return added;
    }

    const usize label = labels_.Count() - 1;
    const Vec2 size = labels_.SizeAt(label) + TagPadding * 2;
    const Vec2 bounds = GetGeometry().size;
    // 요소 밖으로 나간 글자는 안으로 민다. 요소보다 넓으면 앞쪽을 보인다.
    const Vec2 at{math::Max(math::Min(anchor.x - size.x * pivot.x, bounds.x - size.x), 0.0f),
                  math::Max(math::Min(anchor.y - size.y * pivot.y, bounds.y - size.y), 0.0f)};
    labels_.MoveTo(label, at + TagPadding, {0, 0});
    return tags_.TryPushBack({.label = label, .box = {at, at + size}});
}

Result<void> AnimationBlendGridView::AddTags() noexcept {
    using namespace animation_blend_grid_view;
    constexpr Vec2 Above{0.5f, 1.0f};
    const Vec2 gap{0, blend_grid::TagGap};
    if (source_ == nullptr || !transform_.IsVisible()) {
        return Result<void>::Success();
    }

    if (samples_.IsEmpty()) {
        const Vec2 center = (transform_.Area().min + transform_.Area().max) * 0.5f;
        return readOnly_ ? Result<void>::Success() : AddTag(EmptyText, center, {0.5f, 0.5f});
    }

    if (options_.showsNames) {
        if (auto added = AddNames(); !added) {
            return added;
        }
    }

    const bool movesSample = gesture_ == Gesture::MoveSample && IsSampleShown(selected_);
    for (uint32 i = 0; i < samples_.Size(); ++i) {
        const ShownSample& sample = samples_[i];
        // 끄는 표본의 위에는 값이 있다.
        if (showsDetail_ && sample.weight > 0 && !(movesSample && *selected_ == i)) {
            if (auto added = AddTag(WeightText.Format({{"Weight", sample.weight}}),
                                    sample.center - gap, Above);
                !added) {
                return added;
            }
        }
    }

    if (movesSample) {
        const ShownSample& sample = samples_[*selected_];
        return AddTag(ValueText(Vec2d(sample.position)), sample.center - gap, Above);
    }

    if (gesture_ == Gesture::MovePreview && preview_) {
        const Vec2 rise{0, icons::BlendPreviewPointSize.y * 0.5f + blend_grid::TagPadding.y};
        return AddTag(ValueText(*preview_), PointCenter(*preview_) - rise, Above);
    }

    return Result<void>::Success();
}

Result<void> AnimationBlendGridView::AddNames() noexcept {
    const bool isSelectedShown = IsSampleShown(selected_);
    if (isSelectedShown) {
        if (auto added = AddName(*selected_); !added) {
            return added;
        }
    }

    for (uint32 i = 0; i < samples_.Size(); ++i) {
        if (isSelectedShown && *selected_ == i) {
            continue;
        }

        if (auto added = AddName(i); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationBlendGridView::AddName(uint32 sample) noexcept {
    ShownSample& shown = samples_[sample];
    if (auto added =
            AddTag(SampleTitle(sample), shown.center + Vec2{0, blend_grid::TagGap}, {0.5f, 0});
        !added) {
        return added;
    }

    // 이름은 가장 먼저 놓으므로 앞의 상자는 모두 이름이다.
    const Box2<float> box = tags_.Last().box;
    for (usize i = 0; i + 1 < tags_.Size(); ++i) {
        if (tags_[i].box.Overlaps(box)) {
            // 만든 글자는 상자가 없으면 그리지 않는다.
            (void)tags_.TryPopBack();
            return Result<void>::Success();
        }
    }

    shown.isNamed = true;
    return Result<void>::Success();
}

bool AnimationBlendGridView::IsNameShown(uint32 sample) const noexcept {
    return sample < samples_.Size() && samples_[sample].isNamed;
}

Text AnimationBlendGridView::ValueText(Vec2d value) const noexcept {
    using namespace animation_blend_grid_view;
    return axes_.Size() < AnimationBlendGridAxes
               ? ShowNumber(value.x)
               : Text::Format(PairText, {{"X", ShowNumber(value.x)}, {"Y", ShowNumber(value.y)}});
}

Text AnimationBlendGridView::SampleTitle(uint32 sample) const noexcept {
    using namespace animation_blend_grid_view;
    Text name = source_->SampleName(sample);
    if (name.IsEmpty()) {
        name = Text(NoClipText);
    }

    if (const Optional<int32> frame = source_->SampleFrame(sample)) {
        return SampleFrameTitleText.Format({{"Name", name}, {"Index", sample}, {"Frame", *frame}});
    }

    return SampleTitleText.Format({{"Name", name}, {"Index", sample}});
}

Result<void> AnimationBlendGridView::AppendToolTipLine(const Text& line,
                                                       String& out) const noexcept {
    String shown(allocator_);
    if (auto resolved = ResolveDisplayText(line, shown); !resolved) {
        return resolved;
    }

    if (!out.IsEmpty()) {
        if (auto added = out.TryAppend("\n"); !added) {
            return added;
        }
    }

    return out.TryAppend(shown.View());
}

Result<SharedPtr<ui::Element>> AnimationBlendGridView::MakeHoverToolTip() noexcept {
    using namespace animation_blend_grid_view;
    using Made = Result<SharedPtr<ui::Element>>;
    const bool showsSample = IsSampleShown(hovered_.sample);
    if (gesture_ != Gesture::None || source_ == nullptr ||
        (!showsSample && !(hovered_.isPreview && preview_))) {
        return Made::Failure(ErrorCode::NotFound);
    }

    String lines(allocator_);
    Result<void> added = Result<void>::Success();
    const auto add = [&](const Text& line) noexcept {
        if (added) {
            added = AppendToolTipLine(line, lines);
        }
    };
    const auto addValue = [&](Vec2d value) noexcept {
        for (uint32 axis = 0; axis < axes_.Size() && axis < AnimationBlendGridAxes; ++axis) {
            add(AxisValueText.Format({{"Name", AnimationBlendAxisTitle(*source_, axis)},
                                      {"Value", ShowNumber(axis == 0 ? value.x : value.y)}}));
        }
    };
    if (showsSample) {
        const uint32 index = *hovered_.sample;
        const ShownSample& sample = samples_[index];
        if (const Text issue = source_->SampleIssue(index); !issue.IsEmpty()) {
            add(issue);
        }

        Text name = source_->SampleName(index);
        add(SampleTitleText.Format(
            {{"Name", name.IsEmpty() ? Text(NoClipText) : Move(name)}, {"Index", index}}));
        addValue(Vec2d(sample.position));
        if (const Optional<int32> frame = source_->SampleFrame(index)) {
            add(FrameText.Format({{"Frame", *frame}}));
        }

        if (sample.selfWeight <= ZeroAnimationBlendWeight) {
            add(Text(ZeroSelfWeightText));
        } else if (sample.selfWeight <= AnimationBlendLowSelfWeight) {
            add(LowSelfWeightText.Format({{"Weight", sample.selfWeight}}));
        } else if (sample.selfWeight < 1.0f - FullSelfWeightTolerance) {
            add(SelfWeightText.Format({{"Weight", sample.selfWeight}}));
        }
    } else {
        add(Text(PreviewText));
        addValue(*preview_);
    }

    if (!added) {
        return Made::Failure(added.Error());
    }

    auto label =
        ui::MakePlainLabel(allocator_, shaper_, Text::FromValue(lines.View()), ui::ToolTipFontSize);
    auto tip = SharedPtr<ui::ToolTip>::TryMake(allocator_, allocator_);
    if (!label || !tip) {
        return Made::Failure(!label ? label.Error() : tip.Error());
    }

    if (auto built = tip.Value()->Construct({.text = label.Value()}); !built) {
        return Made::Failure(built.Error());
    }

    return Made::Success(tip.Value());
}

ui::AccessibleRole AnimationBlendGridView::GetAccessibleRole() const noexcept {
    return ui::AccessibleRole::Image;
}

Text AnimationBlendGridView::DefaultAccessibleText() const noexcept {
    return animation_blend_grid_view::SummaryText.Format({{"Samples", samples_.Size()}});
}

} // namespace rocks::editor
