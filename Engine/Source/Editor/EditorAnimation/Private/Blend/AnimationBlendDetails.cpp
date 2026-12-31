#include "AnimationBlendDetails.h"

#include "../EditorAnimationLog.h"
#include "AnimationBlendAnalyzer.h"
#include "../Details/AnimationCells.h"
#include "AnimationBlendEdits.h"
#include "AnimationBlendSampleCells.h"

#include <Animation/Blend/AnimationBlend.generated.h>
#include <Animation/Blend/AnimationBlendAnalysisFunction.generated.h>
#include <Animation/Blend/AnimationBlendAxis.generated.h>
#include <AnimationTools/AnimationBlendDraft.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <Object/EditorDisplayText.h>
#include <Object/NativeClass.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/StackPanel.h>

namespace rocks::editor {

namespace animation_blend_details {

using ElementResult = Result<SharedPtr<ui::Element>>;

constexpr StringView AxisCategory = "Axis Settings";
constexpr StringView AnalysisCategory = "Analysis";
constexpr StringView SamplesCategory = "Blend Samples";
constexpr StringView InterpolationCategory = "Input Interpolation";
constexpr StringView SmoothingCategory = "Sample Smoothing";

constexpr StringView AxisTags[AnimationBlendMaxAxes] = {"Horizontal Axis", "Vertical Axis"};
constexpr StringView FunctionTags[AnimationBlendMaxAxes] = {"HorizontalFunction",
                                                            "VerticalFunction"};
constexpr StringView SettingsTags[AnimationBlendMaxAxes] = {"HorizontalSettings",
                                                            "VerticalSettings"};
constexpr StringView SampleTags[AnimationBlendSampleRowCount] = {
    "Horizontal",          "Vertical", "Animation", "RateScale", "SingleFrame",
    "IncludeInAnalyzeAll", "Move",     "Duplicate"};

// 축의 묶음에서 필드를 바로 쓰는 행이다. 앞의 것은 초안을 거치는 행보다 먼저 온다.
constexpr StringView AxisNameField = "name";
constexpr StringView AxisTailFields[] = {"wrapInput", "smoothingTime", "smoothing", "dampingRatio",
                                         "maxSpeed"};
constexpr StringView AnalysisFields[] = {
    "axis",        "angle",         "bone",        "socket",      "space",     "spaceBone",
    "spaceSocket", "startFraction", "endFraction", "boneForward", "boneRight", "characterForward",
    "characterUp", "yawFrom"};

constexpr StringView SetFunctionTitle = "Set Axis Function";
constexpr StringView SetRateAxisTitle = "Set Scale Animation";
constexpr StringView SetProfileTitle = "Set Blend Profile";
constexpr StringView RemoveSampleTitle = "Delete Sample";
constexpr StringView RemoveSamplesTitle = "Remove All Samples";

constexpr double MaxDivisionsSlider = 100.0;
constexpr Vec2 IssueIconSize{14.0f, 14.0f};
constexpr float HeaderGap = 4.0f;
constexpr float NoticeGap = 2.0f;
constexpr Vec4 NoticePadding{0.0f, 4.0f, 0.0f, 4.0f};

constexpr TextLiteral HorizontalAxisText =
    Loc("AnimationBlendEditor.Details.HorizontalAxis", "Horizontal Axis");
constexpr TextLiteral VerticalAxisText =
    Loc("AnimationBlendEditor.Details.VerticalAxis", "Vertical Axis");
constexpr TextLiteral HorizontalFunctionText =
    Loc("AnimationBlendEditor.Details.HorizontalFunction", "Horizontal Axis Function");
constexpr TextLiteral VerticalFunctionText =
    Loc("AnimationBlendEditor.Details.VerticalFunction", "Vertical Axis Function");
constexpr TextLiteral HorizontalSettingsText =
    Loc("AnimationBlendEditor.Details.HorizontalSettings", "Horizontal Axis Analysis");
constexpr TextLiteral VerticalSettingsText =
    Loc("AnimationBlendEditor.Details.VerticalSettings", "Vertical Axis Analysis");
constexpr TextLiteral AnalyzeText =
    Loc("AnimationBlendEditor.Details.AnalyzeSamples",
        "Analyze {Count, plural, one {# Sample} other {# Samples}}");
constexpr TextLiteral AnalyzeToolTip =
    Loc("AnimationBlendEditor.Details.AnalyzeSamplesToolTip", "Analyze all samples");
constexpr TextLiteral SingleFrameNoticeText =
    Loc("AnimationBlendEditor.Details.SingleFrameNotice",
        "Analysis does not work with single frame samples.");
constexpr TextLiteral SingleFrameHelpText =
    Loc("AnimationBlendEditor.Details.SingleFrameHelp",
        "Turn off Single Frame in every sample to use analysis.");
constexpr TextLiteral AxisCategoryText =
    Loc("AnimationBlendEditor.Details.AxisSettings", "Axis Settings");
constexpr TextLiteral AnalysisCategoryText =
    Loc("AnimationBlendEditor.Details.Analysis", "Analysis");
constexpr TextLiteral SamplesCategoryText =
    Loc("AnimationBlendEditor.Details.BlendSamples", "Blend Samples");
constexpr TextLiteral SampleCountText = Loc("AnimationBlendEditor.Details.SampleCount",
                                            "{Count, plural, one {# Sample} other {# Samples}}");
constexpr TextLiteral RemoveSamplesToolTip =
    Loc("AnimationBlendEditor.Details.RemoveSamplesToolTip", "Remove all samples");
constexpr TextLiteral SampleTitleText =
    Loc("AnimationBlendEditor.Details.SampleTitle", "{Name} ({Index})",
        {.note = "Header of one blend sample: its animation and its number."});
constexpr TextLiteral NoAnimationText =
    Loc("AnimationBlendEditor.Details.NoAnimation", "No Animation");
constexpr TextLiteral SampleHeaderToolTip =
    Loc("AnimationBlendEditor.Details.SampleHeaderToolTip", "Select this sample in the blend grid");
constexpr TextLiteral DeleteSampleText =
    Loc("AnimationBlendEditor.Details.DeleteSample", "Delete Sample");
constexpr TextLiteral ScaleAnimationText =
    Loc("AnimationBlendEditor.Details.ScaleAnimation", "Scale Animation");
constexpr TextLiteral ScaleAnimationToolTip =
    Loc("AnimationBlendEditor.Details.ScaleAnimationToolTip",
        "Speeds the animation up or down when the input leaves the axis range or the smoothed "
        "input lags behind, so feet do not slide.");
constexpr TextLiteral NoneText = Loc("AnimationBlendEditor.Details.NoProfile", "None",
                                     {.note = "Choice that clears the blend profile of a blend."});
constexpr TextLiteral MissingProfileText = Loc("AnimationBlendEditor.Details.MissingProfile",
                                               "The skeleton has no blend profile named {Name}.");

const FieldSchema* FindField(const TypeSchema& schema, StringView name) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return &field;
        }
    }

    return nullptr;
}

// 필드 행과 같은 이름과 도움말을 쓴다.
Text FieldText(const TypeSchema& schema, StringView name, bool isHelp) noexcept {
    const FieldSchema* const field = FindField(schema, name);
    if (field == nullptr) {
        return Text();
    }

    auto text = isHelp ? FieldHelp(schema, *field) : FieldDisplayName(schema, *field);
    return text ? Move(text.Value()) : Text();
}

ElementResult NotReady() noexcept {
    return ElementResult::Failure(ErrorCode::NotReady);
}

} // namespace animation_blend_details

bool AnimationBlendDetails::Shape::operator==(const Shape& other) const noexcept {
    bool isSame = axes == other.axes && samples == other.samples &&
                  hasSingleFrame == other.hasSingleFrame && isAdditive == other.isAdditive &&
                  profile == other.profile && profiles.Size() == other.profiles.Size();
    for (uint32 axis = 0; axis < AnimationBlendMaxAxes; ++axis) {
        isSame = isSame && axisNames[axis] == other.axisNames[axis] &&
                 functions[axis] == other.functions[axis];
    }

    for (usize index = 0; isSame && index < profiles.Size(); ++index) {
        isSame = profiles[index] == other.profiles[index];
    }

    return isSame;
}

AnimationBlendDetails::AnimationBlendDetails(Allocator& allocator) noexcept
    : allocator_(allocator), shape_(allocator) {
}

AnimationBlendDetails::~AnimationBlendDetails() noexcept = default;

void AnimationBlendDetails::Start(StartArgs&& args) noexcept {
    args_ = Move(args);
    layouts_[0] = {.type = ObjectTypeIdOf<AnimationBlend>(),
                   .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateRaw(
                       this, &AnimationBlendDetails::Customize)};
}

void AnimationBlendDetails::Release() noexcept {
    args_.selected.Unbind();
    args_.select.Unbind();
    args_.samples.Reset();
    args_.edits = nullptr;
    args_.analyzer = nullptr;
    args_.cells = nullptr;
    refresh_ = {};
}

bool AnimationBlendDetails::CanEdit() const noexcept {
    return args_.edits != nullptr && args_.edits->CanEdit();
}

// ---- 구성 ----

Result<void> AnimationBlendDetails::ReadShape(Shape& out) const noexcept {
    if (args_.edits == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const Span<const AnimationBlendAxis> axes = args_.edits->Axes();
    out.axes = static_cast<uint32>(math::Min<usize>(axes.Size(), AnimationBlendMaxAxes));
    for (uint32 axis = 0; axis < out.axes; ++axis) {
        out.axisNames[axis] = axes[axis].name;
    }

    out.samples = static_cast<uint32>(args_.edits->Samples().Size());
    for (const AnimationBlendSample& sample : args_.edits->Samples()) {
        out.hasSingleFrame = out.hasSingleFrame || sample.useSingleFrame;
    }

    const Optional<AdditiveType> additive = args_.edits->FindAdditiveType({});
    out.isAdditive = additive && *additive != AdditiveType::None;
    (void)args_.edits->ReadBlend(Delegate<void(const AnimationBlend&)>::CreateLambda(
        [&out](const AnimationBlend& blend) noexcept {
            for (uint32 axis = 0; axis < out.axes && axis < blend.analysis.Size(); ++axis) {
                out.functions[axis] = blend.analysis[axis].function;
            }

            out.profile = blend.boneProfile;
        }));
    return args_.edits->ReadProfileNames(out.profiles);
}

void AnimationBlendDetails::Refresh() noexcept {
    Shape shape(allocator_);
    // 끄는 동안 표본의 수와 분석은 바뀌지 않는다. 읽지 못하면 다음에 다시 본다.
    if (ReadShape(shape) && !(shape == shape_)) {
        refresh_.Request();
    }
}

Result<void> AnimationBlendDetails::Customize(InspectorLayoutBuilder& layout) noexcept {
    using namespace animation_blend_details;
    if (args_.edits == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 문서 알림이 창의 프레임보다 먼저 온다. 옛 값으로 짓지 않게 다시 읽는다.
    (void)args_.edits->Revision();
    Shape shape(allocator_);
    if (auto read = ReadShape(shape); !read) {
        return read;
    }

    shape_ = Move(shape);
    rowUi_ = layout.RowUi();
    refresh_ = layout.RefreshRequest();
    const StringView order[] = {AxisCategory, AnalysisCategory, SamplesCategory,
                                InterpolationCategory, SmoothingCategory};
    auto done = layout.SortCategories(order);
    // 필드를 숨기고 만든 줄만 두는 묶음이라 이름을 준다.
    done = done ? layout.EditCategory(AxisCategory, InspectorCategoryPriority::TypeSpecific,
                                      Text(AxisCategoryText))
                : Move(done);
    done = done ? layout.EditCategory(AnalysisCategory, InspectorCategoryPriority::TypeSpecific,
                                      Text(AnalysisCategoryText))
                : Move(done);
    done = done ? AddAxes(layout) : Move(done);
    done = done ? AddAnalysis(layout) : Move(done);
    done = done ? AddSamples(layout) : Move(done);
    done = done ? AddInterpolation(layout) : Move(done);
    done = done ? AddBoneProfile(layout) : Move(done);
    if (done && !shape_.isAdditive) {
        done = layout.HideField("previewBaseClip");
    }

    return done;
}

// ---- 축 ----

Optional<double> AnimationBlendDetails::ReadAxis(uint32 axis, AxisValue value) const noexcept {
    const Span<const AnimationBlendAxis> axes =
        args_.edits != nullptr ? args_.edits->Axes() : Span<const AnimationBlendAxis>();
    if (axis >= axes.Size()) {
        return {};
    }

    switch (value) {
    case AxisValue::Min:
        return static_cast<double>(axes[axis].min);
    case AxisValue::Max:
        return static_cast<double>(axes[axis].max);
    case AxisValue::Divisions:
        return static_cast<double>(axes[axis].gridDivisions);
    case AxisValue::Snap:
        return axes[axis].snapToGrid ? 1.0 : 0.0;
    }

    return {};
}

void AnimationBlendDetails::WriteAxis(uint32 axis, AxisValue value, double number) noexcept {
    if (args_.edits == nullptr) {
        return;
    }

    StringView title = "Set Snap to Grid";
    title = value == AxisValue::Min         ? StringView("Set Minimum Axis Value")
            : value == AxisValue::Max       ? StringView("Set Maximum Axis Value")
            : value == AxisValue::Divisions ? StringView("Set Grid Divisions")
                                            : title;
    (void)args_.edits->Edit(
        title, AnimationBlendDraftEdit::CreateLambda([&](AnimationBlendDraft& draft) noexcept {
            if (axis >= draft.Axes().Size()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            AnimationBlendAxis next = draft.Axes()[axis];
            switch (value) {
            case AxisValue::Min:
                next.min = static_cast<float>(number);
                break;
            case AxisValue::Max:
                next.max = static_cast<float>(number);
                break;
            case AxisValue::Divisions:
                // 음수는 0칸처럼 초안이 거절한다.
                next.gridDivisions = static_cast<uint32>(math::Max(number, 0.0));
                break;
            case AxisValue::Snap:
                next.snapToGrid = number != 0.0;
                break;
            }

            return draft.SetAxis(axis, next);
        }));
    // 창의 프레임을 기다리지 않고 다른 칸도 맞춘다. 끝을 바꾸면 눈금의 수도 바뀐다.
    if (args_.cells != nullptr) {
        args_.cells->Refresh();
    }
}

Result<SharedPtr<ui::Element>> AnimationBlendDetails::MakeAxisCell(uint32 axis, AxisValue value,
                                                                   Allocator& allocator) noexcept {
    using namespace animation_blend_details;
    if (args_.cells == nullptr) {
        return NotReady();
    }

    const WeakPtr<AnimationBlendDetails> weak = WeakFromThis();
    auto enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
        const SharedPtr<AnimationBlendDetails> self = weak.Lock();
        return self && self->CanEdit();
    });
    if (value == AxisValue::Snap) {
        return args_.cells->MakeCheck(
            allocator, rowUi_,
            {.read = Delegate<Optional<bool>()>::CreateLambda(
                 [weak, axis]() noexcept -> Optional<bool> {
                     const SharedPtr<AnimationBlendDetails> self = weak.Lock();
                     const auto number =
                         self ? self->ReadAxis(axis, AxisValue::Snap) : Optional<double>();
                     return number ? Optional<bool>(*number != 0.0) : Optional<bool>();
                 }),
             .write = Delegate<void(bool)>::CreateLambda([weak, axis](bool snaps) noexcept {
                 if (const SharedPtr<AnimationBlendDetails> self = weak.Lock()) {
                     self->WriteAxis(axis, AxisValue::Snap, snaps ? 1.0 : 0.0);
                 }
             }),
             .enabled = Move(enabled)});
    }

    AnimationNumberCell cell{
        .read = Delegate<Optional<double>()>::CreateLambda(
            [weak, axis, value]() noexcept -> Optional<double> {
                const SharedPtr<AnimationBlendDetails> self = weak.Lock();
                return self ? self->ReadAxis(axis, value) : Optional<double>();
            }),
        .write = Delegate<void(double)>::CreateLambda([weak, axis, value](double number) noexcept {
            if (const SharedPtr<AnimationBlendDetails> self = weak.Lock()) {
                self->WriteAxis(axis, value, number);
            }
        }),
        .enabled = Move(enabled),
        .isInteger = value == AxisValue::Divisions};
    if (cell.isInteger) {
        cell.slider = Delegate<Optional<InspectorSliderRange>()>::CreateLambda([]() noexcept {
            return Optional<InspectorSliderRange>(InspectorSliderRange{1.0, MaxDivisionsSlider});
        });
    }

    return args_.cells->MakeNumber(allocator, rowUi_, Move(cell));
}

Result<InspectorCustomRow> AnimationBlendDetails::MakeAxisRow(uint32 axis,
                                                              AxisValue value) noexcept {
    using namespace animation_blend_details;
    const TypeSchema& schema = GeneratedType<AnimationBlendAxis>::Schema();
    const StringView field = value == AxisValue::Min         ? StringView("min")
                             : value == AxisValue::Max       ? StringView("max")
                             : value == AxisValue::Divisions ? StringView("gridDivisions")
                                                             : StringView("snapToGrid");
    const AnimationBlendAxis fallback;
    const double reset = value == AxisValue::Min   ? static_cast<double>(fallback.min)
                         : value == AxisValue::Max ? static_cast<double>(fallback.max)
                         : value == AxisValue::Divisions
                             ? static_cast<double>(fallback.gridDivisions)
                         : fallback.snapToGrid ? 1.0
                                               : 0.0;
    const WeakPtr<AnimationBlendDetails> weak = WeakFromThis();
    InspectorCustomRow row;
    row.tag = field;
    row.name = FieldText(schema, field, false);
    row.toolTip = FieldText(schema, field, true);
    row.makeValue =
        InspectorRowFactory::CreateLambda([weak, axis, value](Allocator& allocator) noexcept {
            const SharedPtr<AnimationBlendDetails> self = weak.Lock();
            return self ? self->MakeAxisCell(axis, value, allocator) : NotReady();
        });
    row.reset = Delegate<void()>::CreateLambda([weak, axis, value, reset]() noexcept {
        if (const SharedPtr<AnimationBlendDetails> self = weak.Lock()) {
            self->WriteAxis(axis, value, reset);
        }
    });
    row.resetVisible = Delegate<bool()>::CreateLambda([weak, axis, value, reset]() noexcept {
        const SharedPtr<AnimationBlendDetails> self = weak.Lock();
        const auto now = self ? self->ReadAxis(axis, value) : Optional<double>();
        return now && *now != reset;
    });
    row.enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
        const SharedPtr<AnimationBlendDetails> self = weak.Lock();
        return self && self->CanEdit();
    });
    // 이름을 만들지 못한 것은 할당 실패다.
    return row.name.IsEmpty() ? Result<InspectorCustomRow>::Failure(ErrorCode::OutOfMemory)
                              : Result<InspectorCustomRow>::Success(Move(row));
}

Result<void> AnimationBlendDetails::AddAxes(InspectorLayoutBuilder& layout) noexcept {
    using namespace animation_blend_details;
    if (auto hidden = layout.HideField("axes"); !hidden) {
        return hidden;
    }

    constexpr usize Heads = 1;
    constexpr usize Drafts = 4;
    constexpr usize Tails = sizeof(AxisTailFields) / sizeof(AxisTailFields[0]);
    for (uint32 axis = 0; axis < shape_.axes; ++axis) {
        InspectorCustomRow rows[Heads + Drafts + Tails];
        String paths[Heads + Tails] = {String(allocator_), String(allocator_), String(allocator_),
                                       String(allocator_), String(allocator_), String(allocator_)};
        const auto setPath = [&](usize path, usize row, StringView field) noexcept {
            StringBuilder text(allocator_);
            auto written = text.TryAppendFormat("axes[{}].{}", axis, field);
            written = written ? paths[path].TryAssign(text.View()) : Move(written);
            rows[row].tag = field;
            rows[row].field = paths[path].View();
            return written;
        };
        auto made = setPath(0, 0, AxisNameField);
        for (usize index = 0; made && index < Drafts; ++index) {
            auto row = MakeAxisRow(axis, static_cast<AxisValue>(index));
            if (!row) {
                return Result<void>::Failure(row.Error());
            }

            rows[Heads + index] = Move(row.Value());
        }

        for (usize index = 0; made && index < Tails; ++index) {
            made = setPath(Heads + index, Heads + Drafts + index, AxisTailFields[index]);
        }

        if (!made) {
            return made;
        }

        InspectorCustomGroup group;
        group.tag = AxisTags[axis];
        group.name = Text(axis == 0 ? HorizontalAxisText : VerticalAxisText);
        group.filterText = group.name.Clone();
        group.rows = rows;
        if (auto added = layout.AddCustomGroup(AxisCategory, Move(group)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// ---- 분석 ----

void AnimationBlendDetails::WriteFunction(uint32 axis, uint32 function) noexcept {
    using namespace animation_blend_details;
    if (args_.edits == nullptr || axis >= AnimationBlendMaxAxes ||
        function >= AnimationBlendAnalysisFunctionCount) {
        return;
    }

    const usize axes = args_.edits->Axes().Size();
    (void)args_.edits->EditAsset(
        SetFunctionTitle,
        AnimationBlendAssetEdit::CreateLambda([&](AnimationBlend& blend) noexcept {
            // 가져온 에셋은 분석이 축보다 짧을 수 있다.
            while (blend.analysis.Size() < math::Max<usize>(axes, axis + 1)) {
                if (auto added = blend.analysis.TryPushBack({}); !added) {
                    return added;
                }
            }

            blend.analysis[axis].function = static_cast<AnimationBlendAnalysisFunction>(function);
            return Result<void>::Success();
        }));
}

Result<SharedPtr<ui::Element>>
AnimationBlendDetails::MakeFunctionCell(uint32 axis, Allocator& allocator) noexcept {
    using namespace animation_blend_details;
    if (args_.cells == nullptr) {
        return NotReady();
    }

    const auto& schema = GeneratedType<AnimationBlendAnalysisFunction>::Schema();
    Array<Text> options(allocator_);
    for (uint32 function = 0; function < AnimationBlendAnalysisFunctionCount; ++function) {
        auto name = EnumeratorDisplayName(schema, function);
        if (!name) {
            return ElementResult::Failure(name.Error());
        }

        if (auto added = options.TryPushBack(Move(name.Value())); !added) {
            return ElementResult::Failure(added.Error());
        }
    }

    const WeakPtr<AnimationBlendDetails> weak = WeakFromThis();
    return args_.cells->MakeChoice(
        allocator, rowUi_,
        {.options = options.View(),
         .read = Delegate<Optional<uint32>()>::CreateLambda([weak,
                                                             axis]() noexcept -> Optional<uint32> {
             const SharedPtr<AnimationBlendDetails> self = weak.Lock();
             uint32 function = 0;
             const bool isRead =
                 self && self->args_.edits != nullptr &&
                 self->args_.edits->ReadBlend(Delegate<void(const AnimationBlend&)>::CreateLambda(
                     [&function, axis](const AnimationBlend& blend) noexcept {
                         function = axis < blend.analysis.Size()
                                        ? static_cast<uint32>(blend.analysis[axis].function)
                                        : 0;
                     }));
             return isRead ? Optional<uint32>(function) : Optional<uint32>();
         }),
         .write = Delegate<void(uint32)>::CreateLambda([weak, axis](uint32 function) noexcept {
             if (const SharedPtr<AnimationBlendDetails> self = weak.Lock()) {
                 self->WriteFunction(axis, function);
             }
         }),
         .enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
             const SharedPtr<AnimationBlendDetails> self = weak.Lock();
             return self && self->CanEdit();
         })});
}

Result<SharedPtr<ui::Element>>
AnimationBlendDetails::MakeAnalysisNotice(Allocator& allocator) noexcept {
    using namespace animation_blend_details;
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    auto lines =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Vertical);
    if (args_.cells == nullptr || !frame || !lines) {
        return args_.cells == nullptr ? NotReady() : ElementResult::Failure(ErrorCode::OutOfMemory);
    }

    // 여러 줄 글은 폭을 미리 알아야 해서 두 줄로 나눈다. 넘친 글은 툴팁에 보인다.
    for (const bool isHelp : {false, true}) {
        auto line = args_.cells->MakeText(
            allocator, rowUi_, Delegate<Text()>::CreateLambda([isHelp]() noexcept {
                return Text(isHelp ? SingleFrameHelpText : SingleFrameNoticeText);
            }));
        auto placed =
            line ? lines.Value()->TryAddSlot(line.Value(), {.before = isHelp ? NoticeGap : 0.0f})
                 : Result<void>::Failure(line.Error());
        if (!placed) {
            return ElementResult::Failure(placed.Error());
        }
    }

    auto made = frame.Value()->SetPadding(NoticePadding);
    made = made ? frame.Value()->TryAddChild(lines.Value()) : Move(made);
    return made ? ElementResult::Success(Move(frame.Value()))
                : ElementResult::Failure(made.Error());
}

Result<SharedPtr<ui::Element>>
AnimationBlendDetails::MakeAllSamplesButton(bool removes, Allocator& allocator) noexcept {
    using namespace animation_blend_details;
    if (args_.cells == nullptr) {
        return NotReady();
    }

    const WeakPtr<AnimationBlendDetails> weak = WeakFromThis();
    auto button = args_.cells->MakeButton(
        allocator, rowUi_,
        {.icon = removes ? ui::icons::Delete : ui::icons::Refresh,
         .toolTip = Delegate<Text()>::CreateLambda([removes]() noexcept {
             return Text(removes ? RemoveSamplesToolTip : AnalyzeToolTip);
         }),
         .enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
             const SharedPtr<AnimationBlendDetails> self = weak.Lock();
             return self && self->CanEdit() && !self->args_.edits->Samples().IsEmpty();
         }),
         .run = Delegate<void()>::CreateLambda([weak, removes]() noexcept {
             const SharedPtr<AnimationBlendDetails> self = weak.Lock();
             if (!self || self->args_.edits == nullptr) {
                 return;
             }

             if (!removes) {
                 (void)self->args_.analyzer->AnalyzeSamples();
                 return;
             }

             (void)self->args_.edits->Edit(
                 RemoveSamplesTitle, AnimationBlendDraftEdit::CreateLambda(
                                         [&self](AnimationBlendDraft& draft) noexcept {
                                             Array<uint32> all(self->allocator_);
                                             for (uint32 sample = 0;
                                                  sample < draft.Samples().Size(); ++sample) {
                                                 if (auto added = all.TryPushBack(sample); !added) {
                                                     return added;
                                                 }
                                             }

                                             return draft.RemoveSamples(all.View());
                                         }));
         })});
    auto line =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    if (!button || !line) {
        return ElementResult::Failure(!button ? button.Error() : line.Error());
    }

    // 단추가 칸의 폭을 다 쓰지 않게 한다.
    auto placed =
        line.Value()->TryAddSlot(button.Value(), {.alignment = ui::StackAlignment::Center});
    return placed ? ElementResult::Success(Move(line.Value()))
                  : ElementResult::Failure(placed.Error());
}

Result<void> AnimationBlendDetails::AddAnalysis(InspectorLayoutBuilder& layout) noexcept {
    using namespace animation_blend_details;
    if (auto hidden = layout.HideField("analysis"); !hidden) {
        return hidden;
    }

    const WeakPtr<AnimationBlendDetails> weak = WeakFromThis();
    if (shape_.hasSingleFrame) {
        InspectorCustomRow row;
        row.tag = "SingleFrame";
        row.name = Text(SingleFrameNoticeText);
        row.filterText = Text(SingleFrameNoticeText);
        row.makeWholeRow = InspectorRowFactory::CreateLambda([weak](Allocator& allocator) noexcept {
            const SharedPtr<AnimationBlendDetails> self = weak.Lock();
            return self ? self->MakeAnalysisNotice(allocator) : NotReady();
        });
        return layout.AddCustomRow(AnalysisCategory, Move(row));
    }

    bool hasFunction = false;
    for (uint32 axis = 0; axis < shape_.axes; ++axis) {
        hasFunction = hasFunction || shape_.functions[axis] != AnimationBlendAnalysisFunction::None;
    }

    if (hasFunction && shape_.samples > 0) {
        InspectorCustomRow row;
        row.tag = "Analyze";
        row.name = AnalyzeText.Format({{"Count", shape_.samples}});
        row.filterText = Text(AnalyzeToolTip);
        row.makeValue = InspectorRowFactory::CreateLambda([weak](Allocator& allocator) noexcept {
            const SharedPtr<AnimationBlendDetails> self = weak.Lock();
            return self ? self->MakeAllSamplesButton(false, allocator) : NotReady();
        });
        if (auto added = layout.AddCustomRow(AnalysisCategory, Move(row)); !added) {
            return added;
        }
    }

    for (uint32 axis = 0; axis < shape_.axes; ++axis) {
        InspectorCustomRow row;
        row.tag = FunctionTags[axis];
        row.name = Text(axis == 0 ? HorizontalFunctionText : VerticalFunctionText);
        row.filterText = row.name.Clone();
        row.makeValue =
            InspectorRowFactory::CreateLambda([weak, axis](Allocator& allocator) noexcept {
                const SharedPtr<AnimationBlendDetails> self = weak.Lock();
                return self ? self->MakeFunctionCell(axis, allocator) : NotReady();
            });
        row.reset = Delegate<void()>::CreateLambda([weak, axis]() noexcept {
            if (const SharedPtr<AnimationBlendDetails> self = weak.Lock()) {
                self->WriteFunction(axis, 0);
            }
        });
        // 함수가 바뀌면 다시 짓는다.
        const bool isSet = shape_.functions[axis] != AnimationBlendAnalysisFunction::None;
        row.resetVisible = Delegate<bool()>::CreateLambda([isSet]() noexcept { return isSet; });
        if (auto added = layout.AddCustomRow(AnalysisCategory, Move(row)); !added) {
            return added;
        }

        if (!isSet) {
            continue;
        }

        constexpr usize Fields = sizeof(AnalysisFields) / sizeof(AnalysisFields[0]);
        InspectorCustomRow rows[Fields];
        Array<String> paths(allocator_);
        if (auto reserved = paths.TryReserve(Fields); !reserved) {
            return reserved;
        }

        for (usize index = 0; index < Fields; ++index) {
            StringBuilder text(allocator_);
            String path(allocator_);
            auto written = text.TryAppendFormat("analysis[{}].{}", axis, AnalysisFields[index]);
            written = written ? path.TryAssign(text.View()) : Move(written);
            written = written ? paths.TryPushBack(Move(path)) : Move(written);
            if (!written) {
                return written;
            }

            rows[index].tag = AnalysisFields[index];
            rows[index].field = paths[index].View();
        }

        InspectorCustomGroup group;
        group.tag = SettingsTags[axis];
        group.name = Text(axis == 0 ? HorizontalSettingsText : VerticalSettingsText);
        group.filterText = group.name.Clone();
        group.rows = rows;
        if (auto added = layout.AddCustomGroup(AnalysisCategory, Move(group)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// ---- 표본 ----

Text AnimationBlendDetails::SampleTitle(uint32 sample) const noexcept {
    using namespace animation_blend_details;
    if (args_.edits == nullptr || sample >= args_.edits->Samples().Size()) {
        return Text();
    }

    Text name = args_.edits->SampleName(sample);
    return SampleTitleText.Format(
        {{"Name", name.IsEmpty() ? Text(NoAnimationText) : Move(name)}, {"Index", sample}});
}

Result<SharedPtr<ui::Element>>
AnimationBlendDetails::MakeSampleHeader(uint32 sample, Allocator& allocator) noexcept {
    using namespace animation_blend_details;
    if (args_.cells == nullptr) {
        return NotReady();
    }

    const WeakPtr<AnimationBlendDetails> weak = WeakFromThis();
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    auto line =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    auto button = SharedPtr<ui::Button>::TryMake(allocator, allocator);
    auto title = args_.cells->MakeText(
        allocator, rowUi_, Delegate<Text()>::CreateLambda([weak, sample]() noexcept {
            const SharedPtr<AnimationBlendDetails> self = weak.Lock();
            return self ? self->SampleTitle(sample) : Text();
        }));
    if (!frame || !line || !icon || !button || !title) {
        return ElementResult::Failure(!title ? title.Error() : ErrorCode::OutOfMemory);
    }

    icon.Value()->SetDesiredSize(IssueIconSize);
    auto made = icon.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(ui::icons::Error, IssueIconSize, ui::ThemeSlot::Error));
    if (made) {
        made = button.Value()->Construct(
            {.content = title.Value(),
             .horizontalAlignment = ui::StackAlignment::Start,
             .verticalAlignment = ui::StackAlignment::Center,
             .onClicked = Delegate<void()>::CreateLambda([weak, sample]() noexcept {
                 if (const SharedPtr<AnimationBlendDetails> self = weak.Lock()) {
                     self->args_.select.ExecuteIfBound(sample);
                 }
             })});
    }

    if (made) {
        made = button.Value()->SetThemeStyle(ui::SimpleButtonStyleName, ui::SimpleButtonStyle,
                                             ui::ButtonThemePadding::Zero);
    }

    if (made) {
        made = AnimationCells::SetToolTip(
            *button.Value(), allocator, rowUi_,
            Delegate<Text()>::CreateLambda([weak, sample]() noexcept {
                const SharedPtr<AnimationBlendDetails> self = weak.Lock();
                Text issue = self && self->args_.edits != nullptr
                                 ? self->args_.edits->SampleIssue(sample)
                                 : Text();
                return issue.IsEmpty() ? Text(SampleHeaderToolTip) : Move(issue);
            }));
    }

    if (made) {
        made = line.Value()->TryAddSlot(
            icon.Value(), {.after = HeaderGap, .alignment = ui::StackAlignment::Center});
    }

    if (made) {
        made = line.Value()->TryAddSlot(button.Value(), {.rule = ui::StackSizeRule::Fill,
                                                         .alignment = ui::StackAlignment::Center});
    }

    if (made) {
        made = frame.Value()->TryAddChild(line.Value());
    }

    if (made) {
        made = args_.cells->Follow(
            frame.Value(),
            Delegate<void()>::CreateLambda([weak, sample, frame = frame.Value().Get(),
                                            icon = icon.Value().Get()]() noexcept {
                const SharedPtr<AnimationBlendDetails> self = weak.Lock();
                const bool isOpen = self && self->args_.edits != nullptr;
                const bool isSelected = isOpen && self->args_.selected.IsBound() &&
                                        self->args_.selected.Execute() == Optional<uint32>(sample);
                icon->SetVisibility(isOpen && !self->args_.edits->SampleIssue(sample).IsEmpty()
                                        ? ui::Visibility::HitTestInvisible
                                        : ui::Visibility::Collapsed);
                (void)frame->SetStyleBrush(isSelected ? ui::StyleBrush::Color(ui::ThemeSlot::Select)
                                                      : ui::StyleBrush::None());
            }));
    }

    return made ? ElementResult::Success(Move(frame.Value()))
                : ElementResult::Failure(made.Error());
}

Result<void> AnimationBlendDetails::AddSamples(InspectorLayoutBuilder& layout) noexcept {
    using namespace animation_blend_details;
    // 리플렉션 필드가 없는 묶음이라 이름을 준다.
    if (auto named = layout.EditCategory(SamplesCategory, InspectorCategoryPriority::TypeSpecific,
                                         Text(SamplesCategoryText));
        !named || shape_.samples == 0) {
        return named;
    }

    const WeakPtr<AnimationBlendDetails> weak = WeakFromThis();
    InspectorCustomRow count;
    count.tag = "Count";
    count.name = SampleCountText.Format({{"Count", shape_.samples}});
    count.filterText = Text(RemoveSamplesToolTip);
    count.makeValue = InspectorRowFactory::CreateLambda([weak](Allocator& allocator) noexcept {
        const SharedPtr<AnimationBlendDetails> self = weak.Lock();
        return self ? self->MakeAllSamplesButton(true, allocator) : NotReady();
    });
    if (auto added = layout.AddCustomRow(SamplesCategory, Move(count)); !added) {
        return added;
    }

    for (uint32 sample = 0; sample < shape_.samples; ++sample) {
        InspectorCustomRow rows[AnimationBlendSampleRowCount];
        usize rowCount = 0;
        for (uint32 index = 0; index < AnimationBlendSampleRowCount; ++index) {
            const auto kind = static_cast<AnimationBlendSampleRow>(index);
            if (!args_.samples->HasRow(kind)) {
                continue;
            }

            InspectorCustomRow& row = rows[rowCount++];
            row.tag = SampleTags[index];
            row.name = args_.samples->RowName(kind);
            row.filterText = row.name.Clone();
            row.toolTip = args_.samples->RowToolTip(kind);
            row.makeValue = InspectorRowFactory::CreateLambda([weak, kind, sample](
                                                                  Allocator& allocator) noexcept {
                const SharedPtr<AnimationBlendDetails> self = weak.Lock();
                return self && self->args_.samples
                           ? self->args_.samples->MakeValue(kind, sample, allocator, self->rowUi_)
                           : NotReady();
            });
            if (AnimationBlendSampleCells::HasNameButton(kind)) {
                row.makeName = InspectorRowFactory::CreateLambda(
                    [weak, kind, sample](Allocator& allocator) noexcept {
                        const SharedPtr<AnimationBlendDetails> self = weak.Lock();
                        return self && self->args_.samples
                                   ? self->args_.samples->MakeName(kind, sample, allocator,
                                                                   self->rowUi_)
                                   : NotReady();
                    });
            }
        }

        InspectorRowMenuItem items[1];
        items[0].label = Text(DeleteSampleText);
        items[0].enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
            const SharedPtr<AnimationBlendDetails> self = weak.Lock();
            return self && self->CanEdit();
        });
        items[0].execute = Delegate<void()>::CreateLambda([weak, sample]() noexcept {
            if (const SharedPtr<AnimationBlendDetails> self = weak.Lock();
                self && self->args_.edits != nullptr) {
                (void)self->args_.edits->RemoveSample(RemoveSampleTitle, sample);
            }
        });
        StringBuilder tag(allocator_);
        if (auto written = tag.TryAppendFormat("Sample{}", sample); !written) {
            return written;
        }

        InspectorCustomGroup group;
        group.tag = tag.View();
        group.name = SampleTitle(sample);
        group.filterText = group.name.Clone();
        // 256개를 모두 펼친 채로 열면 다른 묶음을 찾을 수 없다.
        group.initiallyCollapsed = true;
        group.makeWholeRow =
            InspectorRowFactory::CreateLambda([weak, sample](Allocator& allocator) noexcept {
                const SharedPtr<AnimationBlendDetails> self = weak.Lock();
                return self ? self->MakeSampleHeader(sample, allocator) : NotReady();
            });
        group.menuItems = items;
        group.rows = Span<InspectorCustomRow>(rows, rowCount);
        if (auto added = layout.AddCustomGroup(SamplesCategory, Move(group)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// ---- 보간과 완화 ----

Result<SharedPtr<ui::Element>> AnimationBlendDetails::MakeRateCell(Allocator& allocator) noexcept {
    using namespace animation_blend_details;
    if (args_.cells == nullptr) {
        return NotReady();
    }

    const WeakPtr<AnimationBlendDetails> weak = WeakFromThis();
    return args_.cells->MakeCheck(
        allocator, rowUi_,
        {.read = Delegate<Optional<bool>()>::CreateLambda([weak]() noexcept -> Optional<bool> {
             const SharedPtr<AnimationBlendDetails> self = weak.Lock();
             bool scales = false;
             const bool isRead =
                 self && self->args_.edits != nullptr &&
                 self->args_.edits->ReadBlend(Delegate<void(const AnimationBlend&)>::CreateLambda(
                     [&scales](const AnimationBlend& blend) noexcept {
                         scales = blend.rateAxis == AnimationBlendRateAxis::First;
                     }));
             return isRead ? Optional<bool>(scales) : Optional<bool>();
         }),
         .write = Delegate<void(bool)>::CreateLambda([weak](bool scales) noexcept {
             const SharedPtr<AnimationBlendDetails> self = weak.Lock();
             if (self && self->args_.edits != nullptr) {
                 (void)self->args_.edits->EditAsset(
                     SetRateAxisTitle, AnimationBlendAssetEdit::CreateLambda(
                                           [scales](AnimationBlend& blend) noexcept {
                                               blend.rateAxis = scales
                                                                    ? AnimationBlendRateAxis::First
                                                                    : AnimationBlendRateAxis::None;
                                               return Result<void>::Success();
                                           }));
             }
         }),
         .enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
             const SharedPtr<AnimationBlendDetails> self = weak.Lock();
             return self && self->CanEdit();
         })});
}

Result<void> AnimationBlendDetails::AddInterpolation(InspectorLayoutBuilder& layout) noexcept {
    using namespace animation_blend_details;
    if (shape_.axes != 1) {
        return Result<void>::Success();
    }

    auto hidden = layout.HideField("diagonal");
    hidden = hidden ? layout.HideField("rateAxis") : Move(hidden);
    if (!hidden) {
        return hidden;
    }

    InspectorCustomRow row;
    row.tag = "ScaleAnimation";
    row.name = Text(ScaleAnimationText);
    row.filterText = Text(ScaleAnimationText);
    row.toolTip = Text(ScaleAnimationToolTip);
    row.makeValue =
        InspectorRowFactory::CreateLambda([weak = WeakFromThis()](Allocator& allocator) noexcept {
            const SharedPtr<AnimationBlendDetails> self = weak.Lock();
            return self ? self->MakeRateCell(allocator) : NotReady();
        });
    row.afterFields = true;
    return layout.AddCustomRow(InterpolationCategory, Move(row));
}

Text AnimationBlendDetails::NameText(Name name) const noexcept {
    return args_.edits != nullptr ? args_.edits->NameText(name) : Text();
}

void AnimationBlendDetails::WriteProfile(uint32 choice) noexcept {
    using namespace animation_blend_details;
    // 끝의 하나는 없는 이름이고 이미 그 값일 때만 있다.
    if (args_.edits == nullptr || choice > shape_.profiles.Size()) {
        return;
    }

    const Name next = choice == 0 ? Name() : shape_.profiles[choice - 1];
    (void)args_.edits->EditAsset(SetProfileTitle, AnimationBlendAssetEdit::CreateLambda(
                                                      [next](AnimationBlend& blend) noexcept {
                                                          blend.boneProfile = next;
                                                          return Result<void>::Success();
                                                      }));
}

Result<SharedPtr<ui::Element>>
AnimationBlendDetails::MakeProfileCell(Allocator& allocator) noexcept {
    using namespace animation_blend_details;
    if (args_.cells == nullptr) {
        return NotReady();
    }

    Array<Text> options(allocator_);
    bool isKnown = shape_.profile.IsNone();
    auto added = options.TryPushBack(Text(NoneText));
    for (const Name& profile : shape_.profiles) {
        isKnown = isKnown || profile == shape_.profile;
        added = added ? options.TryPushBack(NameText(profile)) : Move(added);
    }

    if (added && !isKnown) {
        added = options.TryPushBack(NameText(shape_.profile));
    }

    if (!added) {
        return ElementResult::Failure(added.Error());
    }

    const WeakPtr<AnimationBlendDetails> weak = WeakFromThis();
    return args_.cells->MakeChoice(
        allocator, rowUi_,
        {.options = options.View(),
         .read = Delegate<Optional<uint32>()>::CreateLambda([weak]() noexcept -> Optional<uint32> {
             const SharedPtr<AnimationBlendDetails> self = weak.Lock();
             if (!self || self->shape_.profile.IsNone()) {
                 return self ? Optional<uint32>(0) : Optional<uint32>();
             }

             // 값이 바뀌면 다시 짓는다. 없는 이름은 끝에 있다.
             uint32 choice = 1;
             for (const Name& profile : self->shape_.profiles) {
                 if (profile == self->shape_.profile) {
                     return Optional<uint32>(choice);
                 }

                 ++choice;
             }

             return Optional<uint32>(choice);
         }),
         .write = Delegate<void(uint32)>::CreateLambda([weak](uint32 choice) noexcept {
             if (const SharedPtr<AnimationBlendDetails> self = weak.Lock()) {
                 self->WriteProfile(choice);
             }
         }),
         .enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
             const SharedPtr<AnimationBlendDetails> self = weak.Lock();
             return self && self->CanEdit();
         })});
}

Result<void> AnimationBlendDetails::AddBoneProfile(InspectorLayoutBuilder& layout) noexcept {
    using namespace animation_blend_details;
    // 콤보가 다른 필드보다 앞에 오지 않게 뒤의 두 필드도 함께 다시 놓는다.
    constexpr StringView Fields[] = {"boneProfile", "boneProfileSpeed", "meshSpaceBoneBlend"};
    const TypeSchema& schema = GeneratedType<AnimationBlend>::Schema();
    const WeakPtr<AnimationBlendDetails> weak = WeakFromThis();
    for (const StringView field : Fields) {
        if (auto hidden = layout.HideField(field); !hidden) {
            return hidden;
        }

        InspectorCustomRow row;
        row.tag = field;
        row.afterFields = true;
        if (field != Fields[0]) {
            row.field = field;
        } else {
            row.name = FieldText(schema, field, false);
            row.filterText = row.name.Clone();
            row.toolTip = FieldText(schema, field, true);
            row.makeValue =
                InspectorRowFactory::CreateLambda([weak](Allocator& allocator) noexcept {
                    const SharedPtr<AnimationBlendDetails> self = weak.Lock();
                    return self ? self->MakeProfileCell(allocator) : NotReady();
                });
            row.reset = Delegate<void()>::CreateLambda([weak]() noexcept {
                if (const SharedPtr<AnimationBlendDetails> self = weak.Lock()) {
                    self->WriteProfile(0);
                }
            });
            row.resetVisible = Delegate<bool()>::CreateLambda([weak]() noexcept {
                const SharedPtr<AnimationBlendDetails> self = weak.Lock();
                return self && !self->shape_.profile.IsNone();
            });
            bool isKnown = shape_.profile.IsNone();
            for (const Name& profile : shape_.profiles) {
                isKnown = isKnown || profile == shape_.profile;
            }

            if (!isKnown) {
                row.nameWarning = MissingProfileText.Format({{"Name", NameText(shape_.profile)}});
                row.nameWarningIsError = true;
                row.toolTip = row.nameWarning.Clone();
            }
        }

        if (auto added = layout.AddCustomRow(SmoothingCategory, Move(row)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
