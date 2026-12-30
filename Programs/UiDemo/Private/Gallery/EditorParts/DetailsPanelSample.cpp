#include "DetailsPanelSample.h"

#include "../../DemoLog.h"

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <ToolElements/Colors/ColorPickerButton.h>
#include <ToolElements/Inputs/TransformRowValue.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui::gallery {

namespace {

// 값 부품 글자 크기다(UE IDetailLayoutBuilder::GetDetailFont = PropertyWindow.NormalFont — Small
// 8).
constexpr float DetailsFontSize = SmallFontSize;
// 범주 뿌리 순서다.
constexpr uint64 DetailsRoots[] = {DetailsTransformCategory, DetailsRenderingCategory,
                                   DetailsAppearanceCategory, DetailsArraysCategory,
                                   DetailsCollisionCategory};
constexpr uint64 TransformChildren[] = {DetailsLocationKey, DetailsRotationKey, DetailsScaleKey};
// 고급 항목(Cast Shadow·LOD Scale)은 일반 항목 뒤에 둔다(격자가 고급 펼침 행 아래로 모은다).
constexpr uint64 RenderingChildren[] = {DetailsVisibleKey,    DetailsMobilityKey,
                                        DetailsShadowBiasKey, DetailsObjectIdKey,
                                        DetailsCastShadowKey, DetailsLodScaleKey};
constexpr uint64 AppearanceChildren[] = {DetailsTintKey, DetailsLabelKey, DetailsGlowKey};
constexpr uint64 ArraysChildren[] = {DetailsTagsKey, DetailsNotesKey};
// 중첩 견본(깊이 1 구조체 → 깊이 2 구조체 → 깊이 3 배열 → 깊이 4 원소)이다.
constexpr uint64 CollisionChildren[] = {DetailsBodySetupKey, DetailsOverlapsKey};
constexpr uint64 BodySetupChildren[] = {DetailsMassKey, DetailsResponseKey};
constexpr uint64 ResponseChildren[] = {DetailsProfileKey, DetailsNotifyKey, DetailsChannelsKey};
// Mobility 선택지다(UE EComponentMobility).
constexpr StringView MobilityOptions[] = {"Static", "Stationary", "Movable"};
constexpr int32 DefaultMobility = 2;
constexpr double DefaultShadowBias = 0.5;
constexpr double DefaultLodScale = 1.0;
constexpr double DefaultGlow = 1.0;
constexpr double DefaultScale = 1.0;
constexpr LinearColor DefaultTint{1.0f, 1.0f, 1.0f, 1.0f};
constexpr StringView DefaultLabel = "Cube";
constexpr StringView DefaultTags[] = {"Prop", "Static", "Level"};
constexpr StringView NewTag = "Tag";
constexpr double DefaultMass = 10.0;
constexpr double MassMaximum = 1000.0;
constexpr StringView DefaultProfile = "BlockAll";
constexpr StringView DefaultChannels[] = {"Visibility", "Camera"};
// 글자 배열 머리(원소 키를 찾는 순서)다.
constexpr uint64 StringArrayHeaders[] = {DetailsTagsKey, DetailsChannelsKey};
// 읽기 전용 행의 견본 값이다(객체 id — 데이터라 번역하지 않는다, 검색 글자는 Source()).
constexpr TextLiteral ObjectIdText = Invariant("SM_Cube_C_0 (read only)");
// 두 줄 값 행(가변 높이 견본)이다. 속성 값(사용자가 적은 메모 흉내)이라 번역하지 않는다.
constexpr TextLiteral NotesFirstLine = Invariant("Placed by the level designer.");
constexpr TextLiteral NotesSecondLine = Invariant("Second line: rows measure their own height.");
constexpr double ShadowBiasMaximum = 1.0;
constexpr double LodScaleMaximum = 4.0;
constexpr double GlowMaximum = 10.0;

template <usize N>
uint64 ChildAt(const uint64 (&keys)[N], uint32 index) noexcept {
    return index < N ? keys[index] : 0;
}

template <usize N>
constexpr uint32 CountOf(const uint64 (&)[N]) noexcept {
    return static_cast<uint32>(N);
}

bool SameStrings(const Array<String>& values, Span<const StringView> defaults) noexcept {
    if (values.Size() != defaults.Size()) {
        return false;
    }

    for (usize i = 0; i < values.Size(); ++i) {
        if (values[i].View() != defaults[i]) {
            return false;
        }
    }

    return true;
}

} // namespace

DetailsPanelSample::DetailsPanelSample(Allocator& allocator, SharedPtr<TextShaper> shaper,
                                       Platform platform) noexcept
    : allocator_(allocator), shaper_(Move(shaper)), platform_(platform), data_(allocator) {
}

Result<void> DetailsPanelSample::Initialize() noexcept {
    if (auto named = data_.label.TryAssign(DefaultLabel); !named) {
        return named;
    }

    if (auto profile = data_.profile.TryAssign(DefaultProfile); !profile) {
        return profile;
    }

    if (auto tags = ResetStrings(data_.tags, DefaultTags); !tags) {
        return tags;
    }

    return ResetStrings(data_.channels, DefaultChannels);
}

Result<void> DetailsPanelSample::ResetStrings(Array<String>& target,
                                              Span<const StringView> values) noexcept {
    target.Clear();
    for (StringView value : values) {
        String copy(allocator_);
        if (auto assigned = copy.TryAssign(value); !assigned) {
            return assigned;
        }

        if (auto added = target.TryPushBack(Move(copy)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Array<String>* DetailsPanelSample::StringArray(uint64 header) noexcept {
    return header == DetailsTagsKey       ? &data_.tags
           : header == DetailsChannelsKey ? &data_.channels
                                          : nullptr;
}

const Array<String>* DetailsPanelSample::StringArray(uint64 header) const noexcept {
    return const_cast<DetailsPanelSample*>(this)->StringArray(header);
}

uint64 DetailsPanelSample::ElementBase(uint64 header) noexcept {
    return header == DetailsTagsKey       ? DetailsTagsElementBase
           : header == DetailsChannelsKey ? DetailsChannelsElementBase
                                          : 0;
}

bool DetailsPanelSample::FindElement(uint64 key, uint64& header, usize& index) const noexcept {
    for (uint64 candidate : StringArrayHeaders) {
        const uint64 base = ElementBase(candidate);
        const Array<String>* values = StringArray(candidate);
        if (key >= base && key < base + values->Size()) {
            header = candidate;
            index = static_cast<usize>(key - base);
            return true;
        }
    }

    return false;
}

void DetailsPanelSample::SetGrid(PropertyGrid* grid) noexcept {
    grid_ = grid;
}

DetailsSampleData& DetailsPanelSample::Data() noexcept {
    return data_;
}

Result<void> DetailsPanelSample::SetMultiple(bool multiple) noexcept {
    data_.multiple = multiple;
    return grid_ ? grid_->Refresh() : Result<void>::Success();
}

uint32 DetailsPanelSample::RootCount() const noexcept {
    return static_cast<uint32>(sizeof(DetailsRoots) / sizeof(DetailsRoots[0]));
}

uint64 DetailsPanelSample::RootKey(uint32 index) const noexcept {
    return ChildAt(DetailsRoots, index);
}

uint32 DetailsPanelSample::ChildCount(uint64 parent) const noexcept {
    switch (parent) {
    case DetailsTransformCategory:
        return static_cast<uint32>(sizeof(TransformChildren) / sizeof(uint64));
    case DetailsRenderingCategory:
        return static_cast<uint32>(sizeof(RenderingChildren) / sizeof(uint64));
    case DetailsAppearanceCategory:
        return static_cast<uint32>(sizeof(AppearanceChildren) / sizeof(uint64));
    case DetailsArraysCategory:
        return static_cast<uint32>(sizeof(ArraysChildren) / sizeof(uint64));
    case DetailsCollisionCategory:
        return CountOf(CollisionChildren);
    case DetailsBodySetupKey:
        return CountOf(BodySetupChildren);
    case DetailsResponseKey:
        return CountOf(ResponseChildren);
    case DetailsTagsKey:
        return data_.multiple ? 0 : static_cast<uint32>(data_.tags.Size());
    case DetailsChannelsKey:
        return static_cast<uint32>(data_.channels.Size());
    default:
        return 0;
    }
}

uint64 DetailsPanelSample::ChildKey(uint64 parent, uint32 index) const noexcept {
    switch (parent) {
    case DetailsTransformCategory:
        return ChildAt(TransformChildren, index);
    case DetailsRenderingCategory:
        return ChildAt(RenderingChildren, index);
    case DetailsAppearanceCategory:
        return ChildAt(AppearanceChildren, index);
    case DetailsArraysCategory:
        return ChildAt(ArraysChildren, index);
    case DetailsCollisionCategory:
        return ChildAt(CollisionChildren, index);
    case DetailsBodySetupKey:
        return ChildAt(BodySetupChildren, index);
    case DetailsResponseKey:
        return ChildAt(ResponseChildren, index);
    case DetailsTagsKey:
    case DetailsChannelsKey:
        return ElementBase(parent) + index;
    default:
        return 0;
    }
}

bool DetailsPanelSample::Differs(uint64 key) const noexcept {
    switch (key) {
    case DetailsLocationKey:
        return data_.location[0] != 0 || data_.location[1] != 0 || data_.location[2] != 0;
    case DetailsRotationKey:
        return data_.rotation[0] != 0 || data_.rotation[1] != 0 || data_.rotation[2] != 0;
    case DetailsScaleKey:
        return data_.scale[0] != DefaultScale || data_.scale[1] != DefaultScale ||
               data_.scale[2] != DefaultScale;
    case DetailsVisibleKey:
        return !data_.visible;
    case DetailsMobilityKey:
        return data_.mobility != DefaultMobility;
    case DetailsShadowBiasKey:
        return data_.shadowBias != DefaultShadowBias;
    case DetailsCastShadowKey:
        return !data_.castShadow;
    case DetailsLodScaleKey:
        return data_.lodScale != DefaultLodScale;
    case DetailsTintKey:
        return !(data_.tint == DefaultTint);
    case DetailsLabelKey:
        return data_.label.View() != DefaultLabel;
    case DetailsGlowKey:
        return data_.glow != DefaultGlow;
    case DetailsTagsKey:
        return !SameStrings(data_.tags, DefaultTags);
    case DetailsMassKey:
        return data_.mass != DefaultMass;
    case DetailsProfileKey:
        return data_.profile.View() != DefaultProfile;
    case DetailsNotifyKey:
        return data_.notify;
    case DetailsChannelsKey:
        return !SameStrings(data_.channels, DefaultChannels);
    case DetailsOverlapsKey:
        return !data_.overlaps;
    case DetailsResponseKey:
        return Differs(DetailsProfileKey) || Differs(DetailsNotifyKey) ||
               Differs(DetailsChannelsKey);
    case DetailsBodySetupKey:
        return Differs(DetailsMassKey) || Differs(DetailsResponseKey);
    default:
        return false;
    }
}

bool DetailsPanelSample::Describe(uint64 key, PropertyGridItem& out) const noexcept {
    out = {};
    out.key = key;
    out.differsFromDefault = Differs(key);
    // 값 칸 폭은 값 부품 종류대로다(UiToolkit 35.16절 — UE 값 위젯 폭).
    switch (key) {
    case DetailsTransformCategory:
        out.kind = PropertyGridItemKind::Category;
        out.persistId = "Transform";
        out.displayName = Loc("UiDemo.EditorParts.Details.Transform", "Transform");
        return true;
    case DetailsRenderingCategory:
        out.kind = PropertyGridItemKind::Category;
        out.persistId = "Rendering";
        out.displayName = Loc("UiDemo.EditorParts.Details.Rendering", "Rendering");
        return true;
    case DetailsAppearanceCategory:
        out.kind = PropertyGridItemKind::Category;
        out.persistId = "Appearance";
        out.displayName = Loc("UiDemo.EditorParts.Details.Appearance", "Appearance");
        out.categoryColor = ThemeSlot::AccentBlue;
        return true;
    case DetailsArraysCategory:
        out.kind = PropertyGridItemKind::Category;
        out.persistId = "Arrays";
        out.displayName = Loc("UiDemo.EditorParts.Details.Arrays", "Arrays");
        return true;
    case DetailsLocationKey:
        out.valueWidth = PropertyGridVectorValueWidth(3);
        out.persistId = "RelativeLocation";
        out.displayName = Loc("UiDemo.EditorParts.Details.Location", "Location");
        out.internalName = "RelativeLocation";
        out.toolTip = Loc("UiDemo.EditorParts.Details.LocationToolTip",
                          "Location of the component relative to its parent");
        out.undetermined = data_.multiple;
        return true;
    case DetailsRotationKey:
        out.valueWidth = PropertyGridVectorValueWidth(3);
        out.persistId = "RelativeRotation";
        out.displayName = Loc("UiDemo.EditorParts.Details.Rotation", "Rotation");
        out.internalName = "RelativeRotation";
        return true;
    case DetailsScaleKey:
        out.valueWidth = PropertyGridVectorValueWidth(3);
        out.persistId = "RelativeScale3D";
        out.displayName = Loc("UiDemo.EditorParts.Details.Scale", "Scale");
        out.internalName = "RelativeScale3D";
        return true;
    case DetailsVisibleKey:
        out.valueWidth = PropertyGridBoolValueWidth;
        out.persistId = "bVisible";
        out.displayName = Loc("UiDemo.EditorParts.Details.Visible", "Visible");
        out.internalName = "bVisible";
        out.valueText = data_.visible ? "true" : "false";
        return true;
    case DetailsMobilityKey:
        out.valueWidth = PropertyGridComboValueWidth;
        out.persistId = "Mobility";
        out.displayName = Loc("UiDemo.EditorParts.Details.Mobility", "Mobility");
        out.valueText = MobilityOptions[data_.mobility];
        return true;
    case DetailsShadowBiasKey:
        out.valueWidth = PropertyGridNumericValueWidth;
        out.persistId = "ShadowBias";
        out.displayName = Loc("UiDemo.EditorParts.Details.ShadowBias", "Shadow Bias");
        out.undetermined = data_.multiple;
        return true;
    case DetailsObjectIdKey:
        out.valueWidth = PropertyGridTextValueWidth;
        out.persistId = "ObjectId";
        out.displayName = Loc("UiDemo.EditorParts.Details.ObjectId", "Object Id");
        out.valueText = ObjectIdText.Source();
        out.readOnly = true;
        return true;
    case DetailsCastShadowKey:
        out.valueWidth = PropertyGridBoolValueWidth;
        out.persistId = "CastShadow";
        out.displayName = Loc("UiDemo.EditorParts.Details.CastShadow", "Cast Shadow");
        out.advanced = true;
        return true;
    case DetailsLodScaleKey:
        out.valueWidth = PropertyGridNumericValueWidth;
        out.persistId = "LodScale";
        out.displayName = Loc("UiDemo.EditorParts.Details.LodScale", "LOD Scale");
        out.filterText = "level of detail";
        out.advanced = true;
        return true;
    case DetailsTintKey:
        out.valueWidth = PropertyGridColorValueWidth;
        out.persistId = "Tint";
        out.displayName = Loc("UiDemo.EditorParts.Details.Tint", "Tint");
        return true;
    case DetailsLabelKey:
        out.valueWidth = PropertyGridTextValueWidth;
        out.persistId = "Label";
        out.displayName = Loc("UiDemo.EditorParts.Details.Label", "Label");
        out.valueText = data_.label.View();
        return true;
    case DetailsGlowKey:
        out.valueWidth = PropertyGridNumericValueWidth;
        out.persistId = "Glow";
        out.displayName = Loc("UiDemo.EditorParts.Details.GlowAmount", "Glow Amount");
        out.editConditionToggle = ToCheckState(data_.glowEnabled);
        return true;
    case DetailsTagsKey:
        out.kind = PropertyGridItemKind::ArrayHeader;
        out.containerKind = PropertyGridContainerKind::Array;
        out.persistId = "Tags";
        out.displayName = Loc("UiDemo.EditorParts.Details.Tags", "Tags");
        out.arrayCount = static_cast<uint32>(data_.tags.Size());
        out.undetermined = data_.multiple;
        return true;
    case DetailsNotesKey:
        out.valueWidth = PropertyGridMultiLineTextValueWidth;
        out.persistId = "Notes";
        out.displayName = Loc("UiDemo.EditorParts.Details.Notes", "Notes");
        out.valueText = NotesFirstLine.Source();
        return true;
    case DetailsCollisionCategory:
        out.kind = PropertyGridItemKind::Category;
        out.persistId = "Collision";
        out.displayName = Loc("UiDemo.EditorParts.Details.Collision", "Collision");
        return true;
    case DetailsBodySetupKey:
        out.valueWidth = PropertyGridStructHeaderValueWidth;
        out.persistId = "BodySetup";
        out.displayName = Loc("UiDemo.EditorParts.Details.BodySetup", "Body Setup");
        return true;
    case DetailsOverlapsKey:
        out.valueWidth = PropertyGridBoolValueWidth;
        out.persistId = "GenerateOverlaps";
        out.displayName = Loc("UiDemo.EditorParts.Details.GenerateOverlaps", "Generate Overlaps");
        return true;
    case DetailsMassKey:
        out.valueWidth = PropertyGridNumericValueWidth;
        out.persistId = "BodySetup/Mass";
        out.displayName = Loc("UiDemo.EditorParts.Details.MassInKg", "Mass in Kg");
        return true;
    case DetailsResponseKey:
        out.valueWidth = PropertyGridStructHeaderValueWidth;
        out.persistId = "BodySetup/Response";
        out.displayName = Loc("UiDemo.EditorParts.Details.Response", "Response");
        return true;
    case DetailsProfileKey:
        out.valueWidth = PropertyGridTextValueWidth;
        out.persistId = "BodySetup/Response/Profile";
        out.displayName = Loc("UiDemo.EditorParts.Details.ProfileName", "Profile Name");
        out.valueText = data_.profile.View();
        return true;
    case DetailsNotifyKey:
        out.valueWidth = PropertyGridBoolValueWidth;
        out.persistId = "BodySetup/Response/Notify";
        out.displayName = Loc("UiDemo.EditorParts.Details.NotifyHits", "Notify Hits");
        out.editConditionToggle = ToCheckState(data_.notifyEnabled);
        return true;
    case DetailsChannelsKey:
        out.kind = PropertyGridItemKind::ArrayHeader;
        out.containerKind = PropertyGridContainerKind::Array;
        out.persistId = "BodySetup/Response/Channels";
        out.displayName = Loc("UiDemo.EditorParts.Details.Channels", "Channels");
        out.arrayCount = static_cast<uint32>(data_.channels.Size());
        return true;
    default:
        break;
    }

    uint64 header = 0;
    usize index = 0;
    if (FindElement(key, header, index) && !(header == DetailsTagsKey && data_.multiple)) {
        const Array<String>& values = *StringArray(header);
        out.kind = PropertyGridItemKind::ArrayElement;
        out.valueWidth = PropertyGridTextValueWidth;
        out.persistId = header == DetailsTagsKey ? "Tags" : "BodySetup/Response/Channels";
        if (header == DetailsTagsKey) {
            out.displayName = Loc("UiDemo.EditorParts.Details.Tags", "Tags");
        } else {
            out.displayName = Loc("UiDemo.EditorParts.Details.Channels", "Channels");
        }

        out.arrayIndex = static_cast<uint32>(index);
        out.valueText = values[index].View();
        out.differsFromDefault = false;
        return true;
    }

    return false;
}

void DetailsPanelSample::ValueChanged() noexcept {
    if (!grid_) {
        return;
    }

    if (auto updated = grid_->UpdateItemStates(); !updated) {
        Log::Warning(LogUiDemo, "The details sample could not update its rows: {Error}",
                     ErrorCodeName(updated.Error()));
    }
}

void DetailsPanelSample::StructureChanged() noexcept {
    if (!grid_) {
        return;
    }

    if (auto refreshed = grid_->Refresh(); !refreshed) {
        Log::Warning(LogUiDemo, "The details sample could not refresh: {Error}",
                     ErrorCodeName(refreshed.Error()));
    }
}

Result<SharedPtr<Element>> DetailsPanelSample::MakeTransformValue(uint64 key,
                                                                  Allocator& allocator) noexcept {
    const TransformRow row = key == DetailsLocationKey   ? TransformRow::Location
                             : key == DetailsRotationKey ? TransformRow::Rotation
                                                         : TransformRow::Scale;
    double* values = row == TransformRow::Location   ? data_.location
                     : row == TransformRow::Rotation ? data_.rotation
                                                     : data_.scale;
    auto value = SharedPtr<TransformRowValue>::TryMake(allocator, allocator, shaper_, platform_);
    if (!value) {
        return Result<SharedPtr<Element>>::Failure(value.Error());
    }

    // 격자 안에서는 값 칸을 채우고(다른 행과 오른쪽 끝 맞춤) 배율 잠금은 이름 칸에 둔다(UE).
    auto made = value.Value()->Initialize(row, {.fontSize = DetailsFontSize,
                                                .allowSpin = !data_.multiple,
                                                .fillWidth = true,
                                                .embedScaleLock = false});
    const bool mixed = data_.multiple && row == TransformRow::Location;
    for (uint32 c = 0; made && c < 3; ++c) {
        made = value.Value()->SetComponent(c, mixed && c == 0 ? Optional<double>{}
                                                              : Optional<double>(values[c]));
    }

    if (!made) {
        return Result<SharedPtr<Element>>::Failure(made.Error());
    }

    // 이름 뒤 확장(MakeNameExtension)이 곧 가져간다 — 격자는 값 칸을 먼저 만든다.
    scaleLock_ = value.Value()->ScaleLock();
    DetailsPanelSample* self = this;
    value.Value()->SetOnComponentCommitted(
        Delegate<void(uint32, double, SpinCommitReason)>::CreateLambda(
            [self, values](uint32 component, double changed, SpinCommitReason) noexcept {
                if (component < 3) {
                    values[component] = changed;
                    self->ValueChanged();
                }
            }));
    return Result<SharedPtr<Element>>::Success(value.Value());
}

Result<SharedPtr<Element>> DetailsPanelSample::MakeSpinValue(double* value, double minimum,
                                                             double maximum, bool undetermined,
                                                             Allocator& allocator) noexcept {
    auto spin = SharedPtr<SpinBox>::TryMake(allocator, allocator, shaper_, platform_);
    if (!spin) {
        return Result<SharedPtr<Element>>::Failure(spin.Error());
    }

    auto made = spin.Value()->Initialize(DetailsFontSize);
    if (made) {
        made = spin.Value()->SetSliderRange(minimum, maximum);
    }

    if (made) {
        made = spin.Value()->SetValueRange(minimum, maximum);
    }

    if (made && !undetermined) {
        made = spin.Value()->SetValue(*value);
    }

    if (!made) {
        return Result<SharedPtr<Element>>::Failure(made.Error());
    }

    DetailsPanelSample* self = this;
    spin.Value()->SetOnCommitted(Delegate<void(double, SpinCommitReason)>::CreateLambda(
        [self, value](double changed, SpinCommitReason) noexcept {
            *value = changed;
            self->ValueChanged();
        }));
    return Result<SharedPtr<Element>>::Success(spin.Value());
}

Result<SharedPtr<Element>> DetailsPanelSample::MakeCheckValue(bool* value,
                                                              Allocator& allocator) noexcept {
    auto check = SharedPtr<CheckBox>::TryMake(allocator, allocator);
    if (!check) {
        return Result<SharedPtr<Element>>::Failure(check.Error());
    }

    if (auto state = check.Value()->SetState(*value ? CheckState::Checked : CheckState::Unchecked);
        !state) {
        return Result<SharedPtr<Element>>::Failure(state.Error());
    }

    DetailsPanelSample* self = this;
    check.Value()->SetOnChanged(
        Delegate<void(CheckState)>::CreateLambda([self, value](CheckState state) noexcept {
            *value = state == CheckState::Checked;
            self->ValueChanged();
        }));
    return Result<SharedPtr<Element>>::Success(check.Value());
}

Result<SharedPtr<Element>> DetailsPanelSample::MakeTextValue(String* value,
                                                             Allocator& allocator) noexcept {
    auto box = SharedPtr<EditableTextBox>::TryMake(allocator, allocator, shaper_, platform_, false);
    if (!box) {
        return Result<SharedPtr<Element>>::Failure(box.Error());
    }

    if (auto made = box.Value()->Initialize(value->View(), DetailsFontSize); !made) {
        return Result<SharedPtr<Element>>::Failure(made.Error());
    }

    DetailsPanelSample* self = this;
    box.Value()->Editor().SetOnTextCommitted(
        Delegate<void(StringView, TextCommitReason)>::CreateLambda(
            [self, value](StringView text, TextCommitReason) noexcept {
                if (auto assigned = value->TryAssign(text); !assigned) {
                    Log::Warning(LogUiDemo, "The details sample could not store a text: {Error}",
                                 ErrorCodeName(assigned.Error()));
                    return;
                }

                self->ValueChanged();
            }));
    return Result<SharedPtr<Element>>::Success(box.Value());
}

Result<SharedPtr<Element>> DetailsPanelSample::MakeNotesValue(Allocator& allocator) noexcept {
    auto column = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    auto first = MakePlainLabel(allocator, shaper_, NotesFirstLine, DetailsFontSize);
    auto second = MakePlainLabel(allocator, shaper_, NotesSecondLine, DetailsFontSize);
    if (!column || !first || !second) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
    }

    first.Value()->SetColor(ColorRef::FromTheme(ThemeSlot::Foreground));
    second.Value()->SetColor(ColorRef::FromTheme(ThemeSlot::Foreground));
    auto added = column.Value()->TryAddSlot(first.Value(), {});
    if (added) {
        added = column.Value()->TryAddSlot(second.Value(), {});
    }

    return added ? Result<SharedPtr<Element>>::Success(column.Value())
                 : Result<SharedPtr<Element>>::Failure(added.Error());
}

Result<SharedPtr<Element>> DetailsPanelSample::MakeValueElement(const PropertyGridItem& item,
                                                                Allocator& allocator) noexcept {
    switch (item.key) {
    case DetailsLocationKey:
    case DetailsRotationKey:
    case DetailsScaleKey:
        return MakeTransformValue(item.key, allocator);
    case DetailsVisibleKey:
        return MakeCheckValue(&data_.visible, allocator);
    case DetailsCastShadowKey:
        return MakeCheckValue(&data_.castShadow, allocator);
    case DetailsMobilityKey: {
        auto combo = SharedPtr<TextComboBox>::TryMake(allocator, allocator, shaper_);
        if (!combo) {
            return Result<SharedPtr<Element>>::Failure(combo.Error());
        }

        DetailsPanelSample* self = this;
        auto made = combo.Value()->Initialize(
            {.options = MobilityOptions,
             .selected = data_.mobility,
             .fontSize = DetailsFontSize,
             .onSelectionChanged = TextComboBox::SelectionHandler::CreateLambda(
                 [self](int32 index, StringView, SelectionCause) noexcept {
                     if (index >= 0) {
                         self->data_.mobility = index;
                         self->ValueChanged();
                     }
                 })});
        return made ? Result<SharedPtr<Element>>::Success(combo.Value())
                    : Result<SharedPtr<Element>>::Failure(made.Error());
    }
    case DetailsShadowBiasKey:
        return MakeSpinValue(&data_.shadowBias, 0.0, ShadowBiasMaximum, data_.multiple, allocator);
    case DetailsLodScaleKey:
        return MakeSpinValue(&data_.lodScale, 0.0, LodScaleMaximum, false, allocator);
    case DetailsGlowKey:
        return MakeSpinValue(&data_.glow, 0.0, GlowMaximum, false, allocator);
    case DetailsObjectIdKey: {
        auto label = MakePlainLabel(allocator, shaper_, ObjectIdText, DetailsFontSize);
        if (!label) {
            return Result<SharedPtr<Element>>::Failure(label.Error());
        }

        label.Value()->SetColor(ColorRef::FromTheme(ThemeSlot::Foreground));
        return Result<SharedPtr<Element>>::Success(label.Value());
    }
    case DetailsTintKey: {
        auto color =
            SharedPtr<ColorPickerButton>::TryMake(allocator, allocator, shaper_, platform_);
        auto made = color ? color.Value()->Initialize(DetailsFontSize)
                          : Result<void>::Failure(color.Error());
        if (made) {
            made = color.Value()->SetColor(data_.tint);
        }

        if (!made) {
            return Result<SharedPtr<Element>>::Failure(made.Error());
        }

        DetailsPanelSample* self = this;
        color.Value()->SetOnColorCommitted(
            Delegate<void(LinearColor)>::CreateLambda([self](LinearColor committed) noexcept {
                self->data_.tint = committed;
                self->ValueChanged();
            }));
        return Result<SharedPtr<Element>>::Success(color.Value());
    }
    case DetailsLabelKey:
        return MakeTextValue(&data_.label, allocator);
    case DetailsNotesKey:
        return MakeNotesValue(allocator);
    case DetailsTagsKey:
    case DetailsChannelsKey:
        // 배열 머리 값 칸은 격자가 만든다(원소 수·더하기·비우기).
        return Result<SharedPtr<Element>>::Success(SharedPtr<Element>{});
    case DetailsMassKey:
        return MakeSpinValue(&data_.mass, 0.0, MassMaximum, false, allocator);
    case DetailsProfileKey:
        return MakeTextValue(&data_.profile, allocator);
    case DetailsNotifyKey:
        return MakeCheckValue(&data_.notify, allocator);
    case DetailsOverlapsKey:
        return MakeCheckValue(&data_.overlaps, allocator);
    case DetailsBodySetupKey:
    case DetailsResponseKey: {
        // 구조체 행은 값 칸이 비어 있다(UE 구조체 머리 — 자식 행이 값이다).
        auto empty = SharedPtr<Frame>::TryMake(allocator, allocator);
        if (!empty) {
            return Result<SharedPtr<Element>>::Failure(empty.Error());
        }

        Brush none;
        none.mode = BrushMode::None;
        if (auto cleared = empty.Value()->SetBrush(none); !cleared) {
            return Result<SharedPtr<Element>>::Failure(cleared.Error());
        }

        return Result<SharedPtr<Element>>::Success(empty.Value());
    }
    default:
        break;
    }

    uint64 header = 0;
    usize index = 0;
    if (FindElement(item.key, header, index)) {
        return MakeTextValue(&(*StringArray(header))[index], allocator);
    }

    return Result<SharedPtr<Element>>::Failure(ErrorCode::NotFound);
}

Result<SharedPtr<Element>> DetailsPanelSample::MakeNameExtension(const PropertyGridItem& item,
                                                                 Allocator&) noexcept {
    if (item.key != DetailsScaleKey) {
        return Result<SharedPtr<Element>>::Success(SharedPtr<Element>{});
    }

    // 방금 만든 배율 값 칸의 잠금이다(그 행이 함께 놓는다).
    SharedPtr<Element> lock = scaleLock_;
    scaleLock_.Reset();
    return Result<SharedPtr<Element>>::Success(lock);
}

void DetailsPanelSample::OnResetToDefault(uint64 key) noexcept {
    switch (key) {
    case DetailsLocationKey:
        data_.location[0] = data_.location[1] = data_.location[2] = 0;
        break;
    case DetailsRotationKey:
        data_.rotation[0] = data_.rotation[1] = data_.rotation[2] = 0;
        break;
    case DetailsScaleKey:
        data_.scale[0] = data_.scale[1] = data_.scale[2] = DefaultScale;
        break;
    case DetailsVisibleKey:
        data_.visible = true;
        break;
    case DetailsMobilityKey:
        data_.mobility = DefaultMobility;
        break;
    case DetailsShadowBiasKey:
        data_.shadowBias = DefaultShadowBias;
        break;
    case DetailsCastShadowKey:
        data_.castShadow = true;
        break;
    case DetailsLodScaleKey:
        data_.lodScale = DefaultLodScale;
        break;
    case DetailsTintKey:
        data_.tint = DefaultTint;
        break;
    case DetailsLabelKey:
        if (auto named = data_.label.TryAssign(DefaultLabel); !named) {
            Log::Warning(LogUiDemo, "The details sample could not reset the label: {Error}",
                         ErrorCodeName(named.Error()));
        }

        break;
    case DetailsGlowKey:
        data_.glow = DefaultGlow;
        break;
    case DetailsTagsKey:
        if (auto reset = ResetStrings(data_.tags, DefaultTags); !reset) {
            Log::Warning(LogUiDemo, "The details sample could not reset the tags: {Error}",
                         ErrorCodeName(reset.Error()));
        }

        break;
    case DetailsMassKey:
        data_.mass = DefaultMass;
        break;
    case DetailsNotifyKey:
        data_.notify = false;
        break;
    case DetailsOverlapsKey:
        data_.overlaps = true;
        break;
    case DetailsProfileKey:
    case DetailsChannelsKey:
    case DetailsResponseKey:
    case DetailsBodySetupKey: {
        // 구조체 되돌리기는 자손을 모두 되돌린다(UE 구조체 Reset to Default).
        auto reset = key == DetailsChannelsKey ? Result<void>::Success()
                                               : data_.profile.TryAssign(DefaultProfile);
        if (reset && key != DetailsProfileKey) {
            reset = ResetStrings(data_.channels, DefaultChannels);
        }

        if (key == DetailsResponseKey || key == DetailsBodySetupKey) {
            data_.notify = false;
        }

        if (key == DetailsBodySetupKey) {
            data_.mass = DefaultMass;
        }

        if (!reset) {
            Log::Warning(LogUiDemo, "The details sample could not reset the collision: {Error}",
                         ErrorCodeName(reset.Error()));
        }

        break;
    }
    default:
        return;
    }

    // 값 칸이 옛 값을 보이므로 다시 만든다(행은 다음 배치에서 다시 묶인다).
    StructureChanged();
}

void DetailsPanelSample::OnEditConditionChanged(uint64 key, bool enabled) noexcept {
    if (key == DetailsGlowKey) {
        data_.glowEnabled = enabled;
        ValueChanged();
    } else if (key == DetailsNotifyKey) {
        data_.notifyEnabled = enabled;
        ValueChanged();
    }
}

void DetailsPanelSample::OnArrayAdd(uint64 key) noexcept {
    Array<String>* values = StringArray(key);
    if (!values || values->Size() >= DetailsMaximumTags) {
        return;
    }

    String value(allocator_);
    if (!value.TryAssign(NewTag) || !values->TryPushBack(Move(value))) {
        Log::Warning(LogUiDemo, "The details sample could not add an element");
    }
}

void DetailsPanelSample::OnArrayClear(uint64 key) noexcept {
    if (Array<String>* values = StringArray(key)) {
        values->Clear();
    }
}

void DetailsPanelSample::OnArrayInsert(uint64 key) noexcept {
    uint64 header = 0;
    usize index = 0;
    if (!FindElement(key, header, index) || StringArray(header)->Size() >= DetailsMaximumTags) {
        return;
    }

    String value(allocator_);
    if (!value.TryAssign(NewTag) || !StringArray(header)->TryInsert(Move(value), index)) {
        Log::Warning(LogUiDemo, "The details sample could not insert an element");
    }
}

void DetailsPanelSample::OnArrayDelete(uint64 key) noexcept {
    uint64 header = 0;
    usize index = 0;
    if (FindElement(key, header, index) && !StringArray(header)->TryRemoveAt(index)) {
        Log::Warning(LogUiDemo, "The details sample could not delete an element");
    }
}

void DetailsPanelSample::OnArrayDuplicate(uint64 key) noexcept {
    uint64 header = 0;
    usize index = 0;
    if (!CanArrayDuplicate(key) || !FindElement(key, header, index)) {
        return;
    }

    Array<String>& values = *StringArray(header);
    String value(allocator_);
    if (!value.TryAssign(values[index].View()) || !values.TryInsert(Move(value), index + 1)) {
        Log::Warning(LogUiDemo, "The details sample could not duplicate an element");
    }
}

bool DetailsPanelSample::CanArrayDuplicate(uint64 key) const noexcept {
    uint64 header = 0;
    usize index = 0;
    return FindElement(key, header, index) && StringArray(header)->Size() < DetailsMaximumTags;
}

bool DetailsPanelSample::InitialExpansion(const PropertyGridItem& item, bool advanced,
                                          bool defaultExpanded) const noexcept {
    if (!advanced && (item.key == DetailsBodySetupKey || item.key == DetailsResponseKey ||
                      item.key == DetailsChannelsKey)) {
        return true;
    }

    return defaultExpanded;
}

} // namespace rocks::ui::gallery
