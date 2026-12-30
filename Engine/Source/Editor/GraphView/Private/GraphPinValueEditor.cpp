#include "GraphPinValueEditor.h"

#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <ToolElements/Colors/ColorPickerButton.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/EditableTextBoxStyle.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Controls/VectorInputBox.h>
#include <UiFramework/Popups/TextToolTip.h>

namespace rocks::editor {

namespace {

// 테마의 편집 글자 상자 이름이다(UiCore StyleSet — 핀 값 칸은 이 모양에 여백만 좁힌다).
constexpr StringView PinValueTextBoxStyleName = "NormalEditableTextBox";
// 핀 값 칸 테두리 두께다(MEG5).
constexpr float PinValueBorderWidth = 1.0f;
// 편집기 초점을 셈하는 사용자다(에디터 화면은 사용자 하나 — LOD 숨김 전 확정).
constexpr uint32 PinValueFocusUser = 0;
// 성분 이름이다(도메인 이름이 없을 때 — 칸 툴팁 앞머리).
constexpr TextLiteral PinValueAxisNames[] = {
    Loc("GraphView.PinValue.AxisX", "X"), Loc("GraphView.PinValue.AxisY", "Y"),
    Loc("GraphView.PinValue.AxisZ", "Z"), Loc("GraphView.PinValue.AxisW", "W")};

// 핀 값 내용을 복사한다(Text는 복사 생성이 없어 Clone — 같은 노드 공유).
void CopyPinValue(GraphNodePinValue& to, const GraphNodePinValue& from) noexcept {
    to.info = from.info;
    to.value = from.value;
    to.text = from.text.Clone();
    to.stored = from.stored;
    to.corrupt = from.corrupt;
    to.editable = from.editable;
    to.error = from.error;
}

// 두 서술이 같은 부품을 쓰는지다(기본값은 보기 값이라 비교하지 않는다).
bool PinValueSameShape(const nodegraph::GraphPinValueInfo& left,
                       const nodegraph::GraphPinValueInfo& right) noexcept {
    if (left.kind != right.kind || left.useAlpha != right.useAlpha ||
        !(left.assetType == right.assetType) || !(left.minValue == right.minValue) ||
        !(left.maxValue == right.maxValue) || left.enumEntries.Size() != right.enumEntries.Size() ||
        left.componentNames.Size() != right.componentNames.Size()) {
        return false;
    }

    for (usize index = 0; index < left.enumEntries.Size(); ++index) {
        if (left.enumEntries[index].value != right.enumEntries[index].value ||
            left.enumEntries[index].name != right.enumEntries[index].name) {
            return false;
        }
    }

    for (usize index = 0; index < left.componentNames.Size(); ++index) {
        if (left.componentNames[index] != right.componentNames[index]) {
            return false;
        }
    }

    return true;
}

ui::Geometry PinValueChildGeometry(const ui::Geometry& parent, Vec2 size) noexcept {
    return parent.MakeChild(size, ui::AffineTransform2D{1, 0, 0, 1, 0, 0}, {}, {});
}

} // namespace

GraphPinValueEditor::GraphPinValueEditor(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                         ui::Platform platform) noexcept
    : Element(allocator), allocator_(allocator),
      shaper_(static_cast<SharedPtr<ui::TextShaper>&&>(shaper)), platform_(platform),
      enumNames_(allocator) {
}

GraphPinValueEditor::~GraphPinValueEditor() noexcept {
    Detach();
}

Result<void> GraphPinValueEditor::Initialize(Name pin, const GraphNodePinValue& value,
                                             const GraphNodeStyle& style) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (value.info.kind == nodegraph::GraphPinValueKind::None) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    pin_ = pin;
    CopyPinValue(value_, value);
    style_ = style;
    if (auto made = MakeControl(); !made) {
        return made;
    }

    // sink가 초점을 돌려받지 않는 화면(Details)에서는 Esc를 칸이 받아 친 글을 되돌린다.
    ForEachTextBox(Delegate<void(ui::EditableTextBox&)>::CreateLambda(
        [](ui::EditableTextBox& box) noexcept { box.Editor().SetRevertTextOnEscape(true); }));
    initialized_ = true;
    SyncEnabled();
    return ShowValue();
}

Result<void> GraphPinValueEditor::Refresh(const GraphNodePinValue& value) noexcept {
    if (!PinValueSameShape(value.info, value_.info)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    CopyPinValue(value_, value);
    SyncEnabled();
    if (Busy()) {
        return Result<void>::Success();
    }

    return ShowValue();
}

bool GraphPinValueEditor::Reusable(Name pin,
                                   const nodegraph::GraphPinValueInfo& info) const noexcept {
    return pin == pin_ && PinValueSameShape(info, value_.info);
}

void GraphPinValueEditor::SetSink(GraphPinValueSink* sink, Guid node) noexcept {
    sink_ = sink;
    node_ = node;
    SyncEnabled();
}

void GraphPinValueEditor::Detach() noexcept {
    if (bracket_ && sink_ != nullptr) {
        sink_->EndPinValueInteraction(false);
    }

    bracket_ = false;
    sink_ = nullptr;
    if (numeric_ != nullptr) {
        numeric_->SetOnValueCommitted({});
    }

    if (vector_ != nullptr) {
        vector_->SetOnComponentCommitted({});
    }

    if (color_ != nullptr) {
        color_->SetOnColorCommitted({});
        color_->SetOnCancelled({});
        color_->SetOnClosed({});
    }

    if (check_ != nullptr) {
        check_->SetOnChanged({});
    }

    if (text_ != nullptr) {
        text_->Editor().SetOnTextCommitted({});
    }

    if (assetOwner_) {
        assetOwner_->editor = nullptr;
    }

    // TextComboBox 처리기는 Initialize 인자로만 묶인다 — sink가 없으면 반영하지 않는다.
}

Result<void> GraphPinValueEditor::MakeControl() noexcept {
    switch (value_.info.kind) {
    case nodegraph::GraphPinValueKind::Float:
    case nodegraph::GraphPinValueKind::Integer:
        return MakeNumeric();
    case nodegraph::GraphPinValueKind::Vector2:
    case nodegraph::GraphPinValueKind::Vector3:
    case nodegraph::GraphPinValueKind::Vector4:
        return MakeVector();
    case nodegraph::GraphPinValueKind::Color:
        return MakeColor();
    case nodegraph::GraphPinValueKind::Bool:
        return MakeCheck();
    case nodegraph::GraphPinValueKind::Enum:
        return MakeCombo();
    case nodegraph::GraphPinValueKind::Text:
        return MakeText();
    case nodegraph::GraphPinValueKind::Asset:
        return MakeAsset();
    case nodegraph::GraphPinValueKind::None:
        break;
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> GraphPinValueEditor::MakeNumeric() noexcept {
    auto made = SharedPtr<ui::NumericEntryBox>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    ui::NumericEntryBox& box = *made.Value();
    // 끌기 없음(UE SGraphPinNum — SNumericEntryBox 기본 AllowSpin 거짓).
    if (auto ready = box.Initialize(style_.pinValueFont.size, false); !ready) {
        return ready;
    }

    const bool integer = value_.info.kind == nodegraph::GraphPinValueKind::Integer;
    if (auto kind = box.SetNumericKind(integer ? ui::NumericKind::Int64 : ui::NumericKind::Double);
        !kind) {
        return kind;
    }

    if (auto range = box.SetValueRange(value_.info.minValue, value_.info.maxValue); !range) {
        return range;
    }

    box.SetOnValueCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateLambda(
        [this](double entered, ui::SpinCommitReason) noexcept {
            if (filling_ || reverting_) {
                return;
            }

            nodegraph::GraphPinValue next = value_.value;
            if (value_.info.kind == nodegraph::GraphPinValueKind::Integer) {
                next.integer = static_cast<int64>(math::Round(entered));
            } else {
                next.components[0] = entered;
            }

            Commit(next);
        }));
    if (auto added = TryAddChild(made.Value()); !added) {
        return added;
    }

    numeric_ = made.Value().Get();
    control_ = made.Value();
    return Result<void>::Success();
}

Result<void> GraphPinValueEditor::MakeVector() noexcept {
    auto made = SharedPtr<ui::VectorInputBox>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    ui::VectorInputBox& box = *made.Value();
    const uint32 count = nodegraph::GraphPinValueComponentCount(value_.info.kind);
    ui::VectorInputOptions options;
    options.componentCount = count;
    // 성분 칸은 인스펙터 벡터 행과 같은 모양이다(칸 안 왼쪽 축 색 막대 — 11.4.10절 ME0b).
    options.colorAxisLabels = true;
    if (auto ready = box.Initialize(style_.pinValueFont.size, options); !ready) {
        return ready;
    }

    for (uint32 component = 0; component < count; ++component) {
        // 성분 이름은 칸 툴팁 앞머리다: 도메인 이름(영어 정적 — Text::FromValue) 또는 Loc
        // X·Y·Z·W.
        const Text name = component < value_.info.componentNames.Size()
                              ? Text::FromValue(value_.info.componentNames[component])
                              : Text(PinValueAxisNames[component]);
        if (auto named = box.SetComponentName(component, name); !named) {
            return named;
        }

        ui::NumericEntryBox* entry = box.Entry(component);
        if (entry == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto undetermined = entry->SetUndeterminedText(Text(ui::NumericUndeterminedText));
            !undetermined) {
            return undetermined;
        }

        if (auto range = box.SetValueRange(component, value_.info.minValue, value_.info.maxValue);
            !range) {
            return range;
        }
    }

    box.SetOnComponentCommitted(Delegate<void(uint32, double, ui::SpinCommitReason)>::CreateLambda(
        [this](uint32 component, double entered, ui::SpinCommitReason) noexcept {
            if (filling_ || reverting_ || component >= nodegraph::MaxGraphPinValueComponents) {
                return;
            }

            // 그 성분만 바꾼 값이다(UE SGraphPinVector 성분별 commit).
            nodegraph::GraphPinValue next = value_.value;
            next.components[component] = entered;
            Commit(next);
        }));
    if (auto added = TryAddChild(made.Value()); !added) {
        return added;
    }

    vector_ = made.Value().Get();
    control_ = made.Value();
    return Result<void>::Success();
}

Result<void> GraphPinValueEditor::MakeColor() noexcept {
    auto made =
        SharedPtr<ui::ColorPickerButton>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    ui::ColorPickerButton& button = *made.Value();
    if (auto ready = button.Initialize(style_.pinValueFont.size); !ready) {
        return ready;
    }

    button.SetUseAlpha(value_.info.useAlpha);
    // 실시간 반영(GD-V55 색 — UE modal 확인 한 번 대신 bracket 하나).
    button.SetRefreshPolicy(false, false);
    button.SetOnColorCommitted(Delegate<void(LinearColor)>::CreateLambda(
        [this](LinearColor color) noexcept { UpdateColor(color); }));
    button.SetOnCancelled(Delegate<void(LinearColor)>::CreateLambda(
        [this](LinearColor) noexcept { EndColor(false); }));
    button.SetOnClosed(Delegate<void()>::CreateLambda([this]() noexcept { EndColor(true); }));
    if (auto added = TryAddChild(made.Value()); !added) {
        return added;
    }

    color_ = made.Value().Get();
    control_ = made.Value();
    return Result<void>::Success();
}

Result<void> GraphPinValueEditor::MakeCheck() noexcept {
    auto made = SharedPtr<ui::CheckBox>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    made.Value()->SetOnChanged(
        Delegate<void(ui::CheckState)>::CreateLambda([this](ui::CheckState state) noexcept {
            if (filling_) {
                return;
            }

            nodegraph::GraphPinValue next = value_.value;
            next.boolean = state == ui::CheckState::Checked;
            Commit(next);
        }));
    if (auto added = TryAddChild(made.Value()); !added) {
        return added;
    }

    check_ = made.Value().Get();
    control_ = made.Value();
    return Result<void>::Success();
}

Result<void> GraphPinValueEditor::MakeCombo() noexcept {
    if (auto reserved = enumNames_.TryReserve(value_.info.enumEntries.Size()); !reserved) {
        return reserved;
    }

    for (const nodegraph::GraphPinEnumEntry& entry : value_.info.enumEntries) {
        (void)enumNames_.TryPushBack(entry.name);
    }

    auto made = SharedPtr<ui::TextComboBox>::TryMake(allocator_, allocator_, shaper_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    ui::TextComboBox::Args args;
    args.options = enumNames_.View();
    args.fontSize = style_.pinValueFont.size;
    args.onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
        [this](int32 index, StringView, ui::SelectionCause) noexcept {
            if (filling_ || sink_ == nullptr || index < 0 ||
                static_cast<usize>(index) >= value_.info.enumEntries.Size()) {
                return;
            }

            nodegraph::GraphPinValue next = value_.value;
            next.enumValue = value_.info.enumEntries[static_cast<usize>(index)].value;
            Commit(next);
        });
    if (auto ready = made.Value()->Initialize(static_cast<ui::TextComboBox::Args&&>(args));
        !ready) {
        return ready;
    }

    if (auto added = TryAddChild(made.Value()); !added) {
        return added;
    }

    combo_ = made.Value().Get();
    control_ = made.Value();
    return Result<void>::Success();
}

Result<void> GraphPinValueEditor::MakeText() noexcept {
    auto made =
        SharedPtr<ui::EditableTextBox>::TryMake(allocator_, allocator_, shaper_, platform_, false);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto ready = made.Value()->Initialize(StringView(), style_.pinValueFont.size); !ready) {
        return ready;
    }

    made.Value()->Editor().SetOnTextCommitted(
        Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
            [this](StringView entered, ui::TextCommitReason) noexcept {
                if (filling_ || reverting_) {
                    return;
                }

                nodegraph::GraphPinValue next = value_.value;
                next.text = entered;
                Commit(next);
            }));
    if (auto added = TryAddChild(made.Value()); !added) {
        return added;
    }

    text_ = made.Value().Get();
    control_ = made.Value();
    return Result<void>::Success();
}

Result<void> GraphPinValueEditor::MakeAsset() noexcept {
    auto owner = SharedPtr<AssetFieldOwner>::TryMake(allocator_);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    assetOwner_ = Move(owner.Value());
    assetOwner_->editor = this;
    if (sink_ != nullptr) {
        auto made = sink_->MakeAssetField(
            {.allocator = &allocator_,
             .shaper = shaper_,
             .fontSize = style_.pinValueFont.size,
             .assetType = value_.info.assetType,
             .current = Delegate<AssetId()>::CreateLambda([held = assetOwner_]() noexcept {
                 return held->editor != nullptr ? AssetId{held->editor->value_.value.asset}
                                                : AssetId{};
             }),
             .onChanged = Delegate<void(AssetId)>::CreateLambda(
                 [held = assetOwner_](AssetId asset) noexcept {
                     if (held->editor != nullptr) {
                         nodegraph::GraphPinValue next = held->editor->value_.value;
                         next.asset = asset.value;
                         held->editor->Commit(next);
                     }
                 }),
             .enabled = Delegate<bool()>::CreateLambda([held = assetOwner_]() noexcept {
                 return held->editor != nullptr && held->editor->value_.editable &&
                        held->editor->sink_ != nullptr;
             })});
        if (made) {
            asset_ = Move(made.Value());
        } else {
            // 이 노드의 다른 핀 칸은 그대로 만든다.
            Log::Warning(LogGraphView,
                         "An asset pin value has no asset field ({Error}); its id is shown instead",
                         ErrorCodeName(made.Error()));
        }
    }

    if (!asset_.element) {
        // 공장이 없거나 실패하면 id를 글로 보인다(고칠 수 없다).
        return MakeText();
    }

    control_ = asset_.element;
    return TryAddChild(asset_.element);
}

void GraphPinValueEditor::SyncEnabled() noexcept {
    const bool asset = value_.info.kind == nodegraph::GraphPinValueKind::Asset;
    SetEnabled(asset ? HasAssetField() : value_.editable && sink_ != nullptr);
}

Result<void> GraphPinValueEditor::ShowAssetId() noexcept {
    const AssetId asset{value_.value.asset};
    if (asset.IsNull()) {
        return text_->Editor().SetText(StringView());
    }

    auto text = TryFormat(allocator_, "{}", asset);
    return text ? text_->Editor().SetText(text.Value().View())
                : Result<void>::Failure(text.Error());
}

Result<void> GraphPinValueEditor::ShowValue() noexcept {
    filling_ = true;
    const nodegraph::GraphPinValue& value = value_.value;
    const bool corrupt = value_.corrupt;
    Result<void> shown = Result<void>::Success();
    if (numeric_ != nullptr) {
        // 망가진 값은 미정("---")으로 보인다(GD-V51).
        Optional<double> number;
        if (!corrupt) {
            number = value_.info.kind == nodegraph::GraphPinValueKind::Integer
                         ? static_cast<double>(value.integer)
                         : value.components[0];
        }

        shown = numeric_->SetValue(number);
    } else if (vector_ != nullptr) {
        const uint32 count = nodegraph::GraphPinValueComponentCount(value_.info.kind);
        for (uint32 component = 0; component < count && shown; ++component) {
            shown = vector_->SetComponent(component,
                                          corrupt ? Optional<double>()
                                                  : Optional<double>(value.components[component]));
        }
    } else if (color_ != nullptr) {
        shown = color_->SetColor(LinearColor{
            static_cast<float>(value.components[0]), static_cast<float>(value.components[1]),
            static_cast<float>(value.components[2]), static_cast<float>(value.components[3])});
    } else if (check_ != nullptr) {
        shown = check_->SetState(corrupt         ? ui::CheckState::Indeterminate
                                 : value.boolean ? ui::CheckState::Checked
                                                 : ui::CheckState::Unchecked);
    } else if (combo_ != nullptr) {
        int32 selected = -1;
        for (usize index = 0; !corrupt && index < value_.info.enumEntries.Size(); ++index) {
            if (value_.info.enumEntries[index].value == value.enumValue) {
                selected = static_cast<int32>(index);
                break;
            }
        }

        shown = combo_->Select(selected, ui::SelectionCause::Direct);
    } else if (HasAssetField()) {
        shown = asset_.refresh.IsBound() ? asset_.refresh.Execute() : Result<void>::Success();
    } else if (text_ != nullptr && value_.info.kind == nodegraph::GraphPinValueKind::Asset) {
        shown = ShowAssetId();
    } else if (text_ != nullptr) {
        // 값 글자는 번역하지 않는 원문이다(Text::FromValue).
        shown = text_->Editor().SetText(value_.text.SourcePattern());
    }

    filling_ = false;
    return shown;
}

void GraphPinValueEditor::Commit(const nodegraph::GraphPinValue& value) noexcept {
    if (sink_ == nullptr) {
        (void)ShowValue();
        return;
    }

    ApplyCommit(sink_->CommitPinValue(node_, pin_, value));
}

void GraphPinValueEditor::ApplyCommit(const GraphPinValueCommit& result) noexcept {
    if (result.accepted) {
        ShowReason(Text());
        return;
    }

    // 거부: 칸을 모델 값으로 되돌린다(GD-V55 — 사유는 다음 반영까지).
    if (auto shown = ShowValue(); !shown) {
        Log::Warning(LogGraphView, "A pin value editor could not show the model value ({Error})",
                     ErrorCodeName(shown.Error()));
    }

    ShowReason(result.reason);
}

void GraphPinValueEditor::ShowReason(const Text& reason) noexcept {
    if (reason.IsEmpty() && reason_.IsEmpty()) {
        return;
    }

    reason_ = reason.Clone();
    Result<void> shown = Result<void>::Success();
    bool boxed = false;
    ForEachTextBox(
        Delegate<void(ui::EditableTextBox&)>::CreateLambda([&](ui::EditableTextBox& box) noexcept {
            boxed = true;
            if (shown) {
                shown = box.SetError(reason_);
            }
        }));
    if (!boxed) {
        // 글 칸이 없는 부품(체크·고르기·색)은 편집기 tooltip이다.
        shown = reason_.IsEmpty() ? SetToolTipFactory({})
                                  : ui::SetTextToolTip(*this, allocator_, shaper_, reason_);
    }

    if (!shown) {
        Log::Warning(LogGraphView, "A pin value editor could not show its reject reason ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

void GraphPinValueEditor::UpdateColor(LinearColor color) noexcept {
    if (filling_ || sink_ == nullptr) {
        return;
    }

    if (!bracket_) {
        bracket_ = sink_->BeginPinValueInteraction(node_, pin_, value_.info.kind);
        if (!bracket_) {
            return;
        }
    }

    nodegraph::GraphPinValue next = value_.value;
    next.components[0] = color.r;
    next.components[1] = color.g;
    next.components[2] = color.b;
    next.components[3] = color.a;
    // 받아들인 변경은 앞 거부 사유를 지운다(GD-V55).
    const GraphPinValueCommit result = sink_->UpdatePinValueInteraction(node_, pin_, next);
    if (result.accepted) {
        ShowReason(Text());
    } else {
        ShowReason(result.reason);
    }
}

void GraphPinValueEditor::EndColor(bool commit) noexcept {
    if (!bracket_) {
        return;
    }

    bracket_ = false;
    if (sink_ != nullptr) {
        sink_->EndPinValueInteraction(commit);
    }

    // 닫힌 뒤에는 모델 값이 앞선다(취소면 원래 색, 확정이면 다음 다시 채우기와 같다).
    if (auto shown = ShowValue(); !shown) {
        Log::Warning(LogGraphView, "A pin value editor could not show the model value ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

void GraphPinValueEditor::ForEachTextBox(
    Delegate<void(ui::EditableTextBox&)>&& visit) const noexcept {
    if (numeric_ != nullptr && numeric_->TextBox() != nullptr) {
        visit.Execute(*numeric_->TextBox());
    }

    if (vector_ != nullptr) {
        for (uint32 component = 0; component < vector_->ComponentCount(); ++component) {
            ui::NumericEntryBox* entry = vector_->Entry(component);
            if (entry != nullptr && entry->TextBox() != nullptr) {
                visit.Execute(*entry->TextBox());
            }
        }
    }

    if (text_ != nullptr) {
        visit.Execute(*text_);
    }
}

bool GraphPinValueEditor::Editing() const noexcept {
    bool focused = false;
    ForEachTextBox(Delegate<void(ui::EditableTextBox&)>::CreateLambda(
        [&](ui::EditableTextBox& box) noexcept { focused = focused || box.Editor().IsFocused(); }));
    return focused;
}

bool GraphPinValueEditor::Busy() const noexcept {
    if (bracket_ || Editing()) {
        return true;
    }

    if (color_ != nullptr && color_->IsOpen()) {
        return true;
    }

    return combo_ != nullptr && combo_->Combo() != nullptr && combo_->Combo()->IsOpen();
}

bool GraphPinValueEditor::FocusWithin(uint32 user) const noexcept {
    const ui::Application* app = ui::Application::Find(*this);
    if (app == nullptr) {
        return false;
    }

    const SharedPtr<ui::Element> focus = app->GetFocus(user);
    return focus.Get() != nullptr && focus->IsWithin(*this);
}

void GraphPinValueEditor::FlushEdit() noexcept {
    if (sink_ != nullptr && Editing() && FocusWithin(PinValueFocusUser)) {
        // 초점을 캔버스로 돌리면 칸이 초점 잃음으로 확정한다(UE OnValueCommitted).
        static_cast<void>(sink_->ReturnPinValueFocus(PinValueFocusUser));
    }
}

bool GraphPinValueEditor::OnPreviewKeyChord(uint32 user, const input::InputEvent& event,
                                            ui::KeyChord chord) noexcept {
    if (event.type != input::InputEventType::KeyDown || event.key != input::Key::Escape ||
        sink_ == nullptr || !FocusWithin(user)) {
        return Element::OnPreviewKeyChord(user, event, chord);
    }

    // 초점을 캔버스로 돌려준 뒤 편집 중 글을 모델 값으로 되돌린다(GD-V56 — 초점 잃음 확정은 무시).
    // 칸은 초점이 있는 동안 글을 바꾸지 않고 초점을 잃을 때 친 글을 제 값으로 삼으므로 되돌림은
    // 초점을 돌린 뒤다. 돌려주지 못하면(sink가 Warning) Esc를 칸에 맡긴다(칸이 글을 되돌린다).
    reverting_ = true;
    if (!sink_->ReturnPinValueFocus(user)) {
        reverting_ = false;
        return Element::OnPreviewKeyChord(user, event, chord);
    }

    if (auto shown = ShowValue(); !shown) {
        Log::Warning(LogGraphView, "A pin value editor could not show the model value ({Error})",
                     ErrorCodeName(shown.Error()));
    }

    reverting_ = false;
    return true;
}

void GraphPinValueEditor::ApplyStyles(const ui::UiHostServices& host) noexcept {
    Element::ApplyStyles(host);
    if (themeLook_) {
        return;
    }

    // 핀 칸은 테마 편집 상자 모양에 여백을 좁히고(GD-V53 — 노드 안 좁은 칸) 보통·올림·읽기 전용
    // 바탕을 그래프 값 칸 brush로, 모든 상태의 반경을 값 칸 반경으로 바꾼다(MEG5 — 초점 외곽선 색은
    // 테마 그대로).
    const ui::EditableTextBoxStyle* theme =
        host.FindStyle<ui::EditableTextBoxStyle>(PinValueTextBoxStyleName);
    ui::EditableTextBoxStyle narrow = theme != nullptr ? *theme : ui::DefaultEditableTextBoxStyle();
    // 벡터 성분 칸 글자는 VectorInputBox가 테마로 계산한 시작 위치(축 색 막대 뒤 — 11.4.10절
    // ME0b, UiToolkit 52.4절)에서 시작한다. 글 상자는 여백 왼쪽과 그 값 중 큰 쪽을 쓰므로 모든
    // 칸이 같은 여백이다.
    narrow.padding = style_.pinValueTextPadding;
    const ui::StyleBrush cell =
        ui::StyleBrush::RoundedBox(style_.pinValueBackgroundColor, style_.pinValueCornerRadius,
                                   style_.pinValueBorderColor, PinValueBorderWidth);
    narrow.normal = cell;
    narrow.hovered = cell;
    narrow.readOnly = cell;
    narrow.focused.fill = cell.fill;
    narrow.focused.cornerRadii = cell.cornerRadii;
    narrow.focused.rounding = cell.rounding;
    Result<void> styled = Result<void>::Success();
    ForEachTextBox(
        Delegate<void(ui::EditableTextBox&)>::CreateLambda([&](ui::EditableTextBox& box) noexcept {
            if (styled) {
                styled = box.SetStyle(narrow);
            }
        }));
    if (!styled) {
        Log::Warning(LogGraphView, "A pin value editor could not style its text boxes ({Error})",
                     ErrorCodeName(styled.Error()));
    }
}

Vec2 GraphPinValueEditor::ComputeDesiredSize(float) const noexcept {
    if (!control_) {
        return {};
    }

    const Vec2 desired = control_->GetDesiredSize();
    if (themeLook_) {
        return desired;
    }

    switch (value_.info.kind) {
    case nodegraph::GraphPinValueKind::Float:
    case nodegraph::GraphPinValueKind::Integer:
        return {math::Clamp(desired.x, style_.pinValueMinWidth, style_.pinValueMaxWidth),
                desired.y};
    case nodegraph::GraphPinValueKind::Vector2:
    case nodegraph::GraphPinValueKind::Vector3:
    case nodegraph::GraphPinValueKind::Vector4: {
        const float count =
            static_cast<float>(nodegraph::GraphPinValueComponentCount(value_.info.kind));
        return {math::Clamp(desired.x, style_.pinValueMinWidth * count, style_.pinValueMaxWidth),
                desired.y};
    }
    case nodegraph::GraphPinValueKind::Text:
        return {math::Clamp(desired.x, style_.pinValueDesiredWidth, style_.pinValueMaxWidth),
                desired.y};
    case nodegraph::GraphPinValueKind::Enum:
        return {style_.pinValueEnumWidth, desired.y};
    case nodegraph::GraphPinValueKind::Asset:
        return {style_.pinValueAssetWidth, desired.y};
    case nodegraph::GraphPinValueKind::Color:
        return style_.pinValueSwatchSize;
    case nodegraph::GraphPinValueKind::Bool:
    case nodegraph::GraphPinValueKind::None:
        break;
    }

    return desired;
}

Result<void> GraphPinValueEditor::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!control_) {
        return Result<void>::Success();
    }

    return control_->Arrange(PinValueChildGeometry(GetGeometry(), geometry.size));
}

} // namespace rocks::editor
