#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ControlPatchCurveEditor.h"

#include "ControlParameterUnit.h"
#include "ControlPatchInputState.h"
#include "EditorAssetRead.h"
#include "EditorAudioLog.h"
#include "EditorClipboard.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AudioAssets/Modulation/ControlPatch.generated.h>
#include <AudioAssets/Modulation/ControlPatch.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ToolElements/Charts/XYChart.h>
#include <ToolElements/Curves/CurveKeyFields.h>
#include <ToolElements/Curves/CurveView.h>
#include <ToolElements/Curves/TangentCurveSource.h>
#include <ToolElements/Time/TimeFormat.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral HoverFormat =
    Loc("ControlPatchEditor.CurveToolTip", "{Name}\nInput: {Input}\nOutput: {Output}",
        {.note = "Tooltip of the patch curve under the cursor; Name is the curve title."});
constexpr TextLiteral InputLabel = Loc("ControlPatchEditor.CurveInput", "Input",
                                       {.note = "Label: input of the selected curve key."});
constexpr TextLiteral OutputLabel = Loc("ControlPatchEditor.CurveOutput", "Output",
                                        {.note = "Label: output of the selected curve key."});
constexpr StringView InputsField = "inputs";
// 버스 값의 범위다. 키도 이 안에 둔다.
constexpr Interval<double> InputRange{0.0, 1.0};
constexpr float BypassOpacity = 0.35f;
constexpr float TitleGap = 4.0f;
// 고치지 못하는 외부 곡선의 색을 흐리는 몫이다(UE FWaveTableCurveModel::GetColor).
constexpr float ExternalDesaturation = 0.35f;

// 밝기를 지킨 채 amount만큼 회색에 가깝게 한다(UE FLinearColor::Desaturate).
LinearColor Desaturate(const LinearColor& color, float amount) noexcept {
    const float gray = color.r * 0.3f + color.g * 0.59f + color.b * 0.11f;
    return {math::Lerp(color.r, gray, amount), math::Lerp(color.g, gray, amount),
            math::Lerp(color.b, gray, amount), color.a};
}

bool SameValue(float left, float right) noexcept {
    return left == right || (math::IsNaN(left) && math::IsNaN(right));
}

bool SameKey(const TangentCurveKey& left, const TangentCurveKey& right) noexcept {
    return left.time == right.time && SameValue(left.value, right.value) &&
           left.interp == right.interp && left.tangentMode == right.tangentMode &&
           left.tangentWeight == right.tangentWeight &&
           SameValue(left.arriveTangent, right.arriveTangent) &&
           SameValue(left.leaveTangent, right.leaveTangent) &&
           SameValue(left.arriveTangentWeight, right.arriveTangentWeight) &&
           SameValue(left.leaveTangentWeight, right.leaveTangentWeight);
}

bool SameCurve(const TangentCurve& left, const TangentCurve& right) noexcept {
    const Span<const TangentCurveKey> a = left.Keys();
    const Span<const TangentCurveKey> b = right.Keys();
    if (a.Size() != b.Size() || left.preExtrapolation != right.preExtrapolation ||
        left.postExtrapolation != right.postExtrapolation ||
        left.defaultValue.HasValue() != right.defaultValue.HasValue() ||
        (left.defaultValue && !SameValue(*left.defaultValue, *right.defaultValue))) {
        return false;
    }

    for (usize at = 0; at < a.Size(); ++at) {
        if (!SameKey(a[at], b[at])) {
            return false;
        }
    }

    return true;
}

} // namespace

// 작업 사본을 화면에 보이고, 바뀌면 편집기에 알린다.
class ControlPatchCurveEditor::PatchCurveSource final : public ui::TangentCurveSource {
public:
    PatchCurveSource(Allocator& allocator, ControlPatchCurveEditor& owner) noexcept
        : TangentCurveSource(allocator, owner.curve_, Text(),
                             ui::DefaultThemeColors().Get(ui::ThemeSlot::AccentBlue)),
          owner_(owner) {
    }

    const Text& Name() const noexcept override {
        return title;
    }

    LinearColor Color() const noexcept override {
        LinearColor color = external ? Desaturate(TangentCurveSource::Color(), ExternalDesaturation)
                                     : TangentCurveSource::Color();
        color.a *= bypass ? BypassOpacity : 1.0f;
        return color;
    }

    Text title;
    bool bypass = false;
    bool external = false;

protected:
    void OnChanged(ui::EditChange) noexcept override {
        owner_.WriteCurve();
    }

private:
    ControlPatchCurveEditor& owner_;
};

ControlPatchCurveEditor::ControlPatchCurveEditor(Allocator& allocator,
                                                 const ControlPatchEditTarget& target,
                                                 usize input) noexcept
    : allocator_(allocator), target_(target), input_(input), curve_(allocator),
      caption_(allocator) {
}

ControlPatchCurveEditor::~ControlPatchCurveEditor() noexcept {
    if (view_) {
        // 창이 화면을 더 오래 쥘 수 있다. 끄는 중이면 화면이 취소하고 묶음을 닫는다.
        view_->RemoveCurve(curveId_);
        view_->SetHoverText({});
    }
}

Result<void> ControlPatchCurveEditor::Initialize(const SharedPtr<ui::TextShaper>& shaper) noexcept {
    if (view_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto source = UniquePtr<PatchCurveSource>::TryMake(allocator_, allocator_, *this);
    auto view = SharedPtr<ui::CurveView>::TryMake(allocator_, allocator_, shaper);
    auto fields = SharedPtr<ui::CurveKeyFields>::TryMake(allocator_, allocator_, shaper,
                                                         EditorClipboardPlatform());
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    auto row =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    if (!source || !view || !fields || !column || !row) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto title =
        ui::MakePlainLabel(allocator_, shaper, Text::FromValue(StringView()), ui::SmallFontSize);
    if (!title) {
        return Result<void>::Failure(title.Error());
    }

    auto built = ui::EnableEllipsis(*title.Value(), allocator_, shaper, ui::SmallFontSize);
    if (built) {
        built = view.Value()->Initialize(
            {.listener = this, .timeFormat = {.display = ui::TimeDisplay::Number}});
    }

    if (built) {
        built = view.Value()->SetKeyTimeLimit(InputRange);
    }

    if (built) {
        built = fields.Value()->Initialize(view.Value(), ui::SmallFontSize,
                                           {.time = Text(InputLabel), .value = Text(OutputLabel)});
    }

    if (built) {
        built = row.Value()->TryAddSlot(title.Value(), {.rule = ui::StackSizeRule::Fill,
                                                        .after = TitleGap,
                                                        .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = row.Value()->TryAddSlot(fields.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = column.Value()->TryAddSlot(row.Value(), {.after = TitleGap});
    }

    if (built) {
        built = column.Value()->TryAddSlot(view.Value(), {.rule = ui::StackSizeRule::Fill});
    }

    if (!built) {
        return built;
    }

    auto added = view.Value()->AddCurve(*source.Value());
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    view.Value()->SetHoverText(ui::CurveView::HoverTextHandler::CreateLambda(
        [this](const ui::CurveSource&, double time, double value) noexcept {
            return HoverText(time, value);
        }));
    shaper_ = shaper;
    source_ = Move(source.Value());
    curveId_ = added.Value();
    title_ = Move(title.Value());
    column_ = Move(column.Value());
    view_ = Move(view.Value());
    return Result<void>::Success();
}

SharedPtr<ui::Element> ControlPatchCurveEditor::Content() const noexcept {
    return column_;
}

ui::CurveSource* ControlPatchCurveEditor::Source() const noexcept {
    return source_.Get();
}

bool ControlPatchCurveEditor::IsDrawn() const noexcept {
    return view_ && view_->SampledPointCount(curveId_) > 0;
}

void ControlPatchCurveEditor::Show(const ControlPatchInputState& state) noexcept {
    if (!view_) {
        return;
    }

    if (auto updated = Update(state); updated) {
        failureNoted_ = false;
    } else if (!failureNoted_) {
        failureNoted_ = true;
        Log::Error(LogEditorAudio,
                   "The custom curve of a control patch input could not be shown "
                   "({Error})",
                   ErrorCodeName(updated.Error()));
    }
}

Result<void> ControlPatchCurveEditor::Update(const ControlPatchInputState& state) noexcept {
    // 묶음이 열려 있으면 작업 사본이 앞선다. 읽기 전용이 됐으면 쓰기가 거절되고, 닫을 때 취소한다.
    if (transaction_ == 0) {
        if (!SameCurve(curve_, state.custom)) {
            if (auto copied = curve_.TryCopyFrom(state.custom); !copied) {
                return copied;
            }
        }

        source_->SetReadOnly(state.externalCurve != ControlReferenceState::Unset ||
                             target_.document == nullptr || target_.commands == nullptr ||
                             target_.document->IsReadOnly());
        // 화면이 다음 타이머까지 앞 곡선의 키로 답하지 않게 한다. 바뀐 것이 없으면 하는 일이 없다.
        view_->Refresh();
    }

    const bool external = state.externalCurve != ControlReferenceState::Unset;
    if (source_->bypass != state.bypass || source_->external != external) {
        source_->bypass = state.bypass;
        source_->external = external;
        view_->InvalidatePaint();
    }

    view_->SetValueGuide(static_cast<double>(state.output.values.defaultNormalized));
    auto changed = caption_.Update(state);
    if (!changed) {
        return Result<void>::Failure(changed.Error());
    }

    if (changed.Value()) {
        Text title = ControlPatchTitle(state);
        if (auto bound = ui::BindPlainLabel(*title_, shaper_, title, ui::SmallFontSize); !bound) {
            caption_.Forget();
            return bound;
        }

        source_->title = Move(title);
    }

    return UpdateRange(state);
}

Result<void> ControlPatchCurveEditor::UpdateRange(const ControlPatchInputState& state) noexcept {
    const bool clamps = state.output.values.clampToNormalizedRange;
    if (ranged_ && clamps_ == clamps) {
        return Result<void>::Success();
    }

    Interval<double> shown{0.0, 1.0};
    if (!clamps) {
        shown = shown.ExpandedToInclude(static_cast<double>(state.output.values.defaultNormalized));
        if (const Optional<Interval<double>> values = source_->ValueRange()) {
            shown = shown.ExpandedToInclude(values->min).ExpandedToInclude(values->max);
        }
    }

    const double across = InputRange.Size() * ui::XYChartAutoPadding;
    const double margin = shown.Size() * ui::XYChartAutoPadding;
    if (auto set = view_->SetView({InputRange.min - across, InputRange.max + across},
                                  {shown.min - margin, shown.max + margin});
        !set) {
        return set;
    }

    ranged_ = true;
    clamps_ = clamps;
    return Result<void>::Success();
}

Result<Text> ControlPatchCurveEditor::HoverText(double time, double value) const noexcept {
    String input(allocator_);
    String output(allocator_);
    auto written = AppendControlValue(caption_.Input(), time, input);
    if (written) {
        written = AppendControlValue(caption_.Output(), value, output);
    }

    if (!written) {
        return Result<Text>::Failure(written.Error());
    }

    return Result<Text>::Success(
        Text::Format(HoverFormat, {{"Name", source_->title},
                                   {"Input", Text::FromValue(input.View())},
                                   {"Output", Text::FromValue(output.View())}}));
}

void ControlPatchCurveEditor::NoteRejected(StringView action,
                                           const CommandResult& result) noexcept {
    if (rejectionNoted_) {
        return;
    }

    rejectionNoted_ = true;
    Log::Warning(LogEditorAudio, "The patch curve edit could not {Action} ({Status}, {Issue})",
                 action, CommandStatusName(result.status), CommandIssueName(result.issue));
}

void ControlPatchCurveEditor::BeginEdit(const Text& label) noexcept {
    rejectionNoted_ = false;
    writeFailed_ = false;
    if (target_.commands == nullptr || target_.document == nullptr) {
        return;
    }

    String title(allocator_);
    if (auto resolved = view_->ResolveDisplayText(label, title); !resolved) {
        // 이름 없이도 편집은 기록한다.
        title.Clear();
    }

    CommandHeader header;
    header.document = target_.document->Id();
    const CommandResult begun = target_.commands->BeginTransaction(header, title.View());
    if (begun.IsSuccess()) {
        transaction_ = begun.transactionId;
    } else {
        NoteRejected("start", begun);
    }
}

void ControlPatchCurveEditor::EndEdit(bool applied) noexcept {
    if (transaction_ == 0) {
        return;
    }

    CommandHeader header;
    header.document = target_.document->Id();
    header.transactionId = transaction_;
    transaction_ = 0;
    if (!applied || writeFailed_) {
        const CommandResult canceled = target_.commands->CancelTransaction(header);
        if (canceled.IsSuccess()) {
            return;
        }

        NoteRejected("cancel", canceled);
    }

    // 취소가 거절됐어도 연 채로 두지 않는다. 남으면 뒤의 편집이 모두 그 안으로 들어간다.
    if (const CommandResult ended = target_.commands->EndTransaction(header); !ended.IsSuccess()) {
        NoteRejected("end", ended);
    }
}

void ControlPatchCurveEditor::WriteCurve() noexcept {
    if (transaction_ == 0) {
        return;
    }

    ObjectRegistry& registry = target_.packages->Registry();
    PropertyPathBuffer inputs;
    if (auto parsed = ParsePropertyPath(registry, target_.packages->Access(), target_.patch,
                                        InputsField, inputs);
        !parsed) {
        writeFailed_ = true;
        Log::Warning(LogEditorAudio, "The inputs of a control patch could not be found ({Error})",
                     ErrorCodeName(parsed.Error()));
        return;
    }

    // 명령 안에서 알면 바뀐 것 없는 되돌리기가 남는다. 그래서 먼저 본다.
    auto patch = ReadAs<ControlPatch>(registry, target_.packages->Access(), target_.patch);
    if (!patch || patch.Value() == nullptr || !OwnsInput(*patch.Value())) {
        if (!writeFailed_) {
            Log::Warning(LogEditorAudio,
                         "The patch curve edit was dropped: the input is no longer a custom curve");
        }

        writeFailed_ = true;
        return;
    }

    CommandHeader header;
    header.document = target_.document->Id();
    header.transactionId = transaction_;
    const Guid fields[] = {inputs.View().steps[0].fieldId};
    const CommandResult written = target_.commands->EditFields(
        header, Span<const ObjectHandle>(&target_.patch, 1), fields,
        Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
            [this](ObjectHandle object, uint32) noexcept { return WriteInput(object); }));
    writeFailed_ = !written.IsSuccess();
    if (writeFailed_) {
        NoteRejected("write", written);
    }
}

bool ControlPatchCurveEditor::OwnsInput(const ControlPatch& patch) const noexcept {
    return input_ < patch.inputs.Size() && patch.inputs[input_].curve == ControlCurveType::Custom &&
           !patch.inputs[input_].custom.HasAsset();
}

Result<bool> ControlPatchCurveEditor::WriteInput(ObjectHandle object) noexcept {
    using Written = Result<bool>;
    auto borrowed = target_.packages->Registry().ResolveForWrite<ControlPatch>(
        target_.packages->Access(), object);
    if (!borrowed) {
        return Written::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Written::Failure(value.Error());
    }

    ControlPatch& patch = *value.Value();
    if (!OwnsInput(patch)) {
        return Written::Failure(ErrorCode::NotFound);
    }

    TangentCurve& stored = patch.inputs[input_].custom.curve;
    if (SameCurve(stored, curve_)) {
        return Written::Success(false);
    }

    auto copied = stored.TryCopyFrom(curve_);
    return copied ? Written::Success(true) : Written::Failure(copied.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
