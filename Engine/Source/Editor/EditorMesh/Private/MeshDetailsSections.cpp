#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshDetailsCheck.h"
#include "MeshDetailsLayout.h"

#include "EditorMeshLog.h"

#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Inspector/InspectorObjectEntryBox.h>
#include <MeshTools/MeshSectionEditing.h>

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/Json.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <Material/MaterialBase.generated.h>
#include <Mesh/Common/MeshMaterialSlot.generated.h>
#include <Mesh/Common/MeshMaterialSlot.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <UiCore/ColorRef.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Layout/WrapStack.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// LOD 범주와 섹션 행이다(Docs/Design/MeshEditor 8.6절 — UE FSectionList·FPersonaMeshDetails·
// FMeshSectionSettingsLayout).
namespace rocks::editor {

namespace {

// 범주 머리다(UE P 150행·4640행, S 3993–4031행).
constexpr TextLiteral LodCategoryText = Loc("MeshEditor.Details.Lod.Category", "LOD {Lod}");
constexpr TextLiteral LodGeneratedText = Loc("MeshEditor.Details.Lod.Generated", "[generated]");
constexpr TextLiteral LodInlineReducedText =
    Loc("MeshEditor.Details.Lod.InlineReduced", "[inline reduced]");
// 섹션 목록·행이다(UE PCH FSectionList·FSectionItemView).
constexpr TextLiteral SectionsText = Loc("MeshEditor.Details.Sections.Name", "Sections");
constexpr TextLiteral NoSectionsText = Loc("MeshEditor.Details.Sections.None", "No Sections");
constexpr TextLiteral TooManySectionsText =
    Loc("MeshEditor.Details.Sections.TooMany", "Too many sections to show ({Count})");
constexpr TextLiteral SectionNameText =
    Loc("MeshEditor.Details.Sections.Element", "Section {Section}");
constexpr TextLiteral SectionEnableText = Loc("MeshEditor.Details.Sections.Enable", "Enable");
constexpr TextLiteral SectionDisableText = Loc("MeshEditor.Details.Sections.Disable", "Disable");
constexpr TextLiteral SectionDisabledText = Loc("MeshEditor.Details.Sections.Disabled", "Disabled");
constexpr TextLiteral SectionDisabledToolTipText =
    Loc("MeshEditor.Details.Sections.DisabledToolTip", "The section will not be rendered.");
constexpr TextLiteral GenerateUpToText =
    Loc("MeshEditor.Details.Sections.GenerateUpTo", "Generate Up To");
constexpr TextLiteral GenerateUpToToolTipText =
    Loc("MeshEditor.Details.Sections.GenerateUpToToolTip",
        "Generated LODs will use section {Section} up to the specified value, and ignore it for "
        "lower quality LODs");
// Material Slot 콤보다(UE FSectionItemView::CreateValueContent).
constexpr TextLiteral SectionSlotLabelText =
    Loc("MeshEditor.Details.Sections.MaterialSlot", "Material Slot");
constexpr TextLiteral SectionSlotNameText =
    Loc("MeshEditor.Details.Sections.SlotName", "[{Slot}] {Name}");
constexpr TextLiteral SectionSlotModifiedText =
    Loc("MeshEditor.Details.Sections.SlotModified", "[{Slot}] {Name} (Modified)");
constexpr TextLiteral SectionSlotDefaultText =
    Loc("MeshEditor.Details.Sections.SlotDefault", "[{Slot}] {Name} (Default)");
constexpr TextLiteral SectionSlotMissingText =
    Loc("MeshEditor.Details.Sections.SlotMissing", "[{Slot}]");
constexpr TextLiteral SectionSlotUnknownText =
    Loc("MeshEditor.Details.Sections.SlotUnknown", "Unknown");
constexpr TextLiteral SectionSlotEntryToolTipText = Loc(
    "MeshEditor.Details.Sections.SlotEntryToolTip", "Set the material slot name for this section");
constexpr TextLiteral SectionSlotModifiedToolTipText =
    Loc("MeshEditor.Details.Sections.SlotModifiedToolTip",
        "This section material slot was change from the default value [{Slot}].");
constexpr TextLiteral SectionSlotClothToolTipText =
    Loc("MeshEditor.Details.Sections.SlotClothToolTip",
        "Cannot change the material slot when the mesh section use the cloth system.");
constexpr TextLiteral SectionSlotUnreadableToolTipText =
    Loc("MeshEditor.Details.Sections.SlotUnreadableToolTip",
        "Cannot change the material slot because the source mesh of this LOD could not be read.");
constexpr TextLiteral SlotNoneNameText = Loc("MeshEditor.Details.Sections.SlotNone", "None");
// 정적 메시 체크다(UE S 2331행).
constexpr TextLiteral CastShadowText = Loc("MeshEditor.Details.Sections.CastShadow", "Cast Shadow");
constexpr TextLiteral EnableCollisionText =
    Loc("MeshEditor.Details.Sections.EnableCollision", "Enable Collision");
constexpr TextLiteral CollisionOnToolTipText =
    Loc("MeshEditor.Details.Sections.CollisionOnToolTip",
        "Controls whether this section ever has per-poly collision. Disabling this where possible "
        "will lower memory usage for this mesh.");
constexpr TextLiteral CollisionOffToolTipText =
    Loc("MeshEditor.Details.Sections.CollisionOffToolTip",
        "This LOD is not used for collision, see the LODForCollision setting.");
constexpr TextLiteral StaticRayTracingText =
    Loc("MeshEditor.Details.Sections.StaticRayTracing", "Visible In Ray Tracing");
constexpr TextLiteral DistanceFieldText =
    Loc("MeshEditor.Details.Sections.DistanceField", "Affect Distance Field Lighting");
constexpr TextLiteral ForceOpaqueText =
    Loc("MeshEditor.Details.Sections.ForceOpaque", "Force Opaque");
// 스킨 메시 줄이다(UE P 5626행).
constexpr TextLiteral CastShadowsText =
    Loc("MeshEditor.Details.Sections.CastShadows", "Cast Shadows");
constexpr TextLiteral SkeletalRayTracingText =
    Loc("MeshEditor.Details.Sections.SkeletalRayTracing", "Visible In RayTracing");
constexpr TextLiteral ClothLabelText = Loc("MeshEditor.Details.Sections.Clothing", "Clothing");
constexpr TextLiteral RecomputeLabelText =
    Loc("MeshEditor.Details.Sections.RecomputeTangents", "Recompute Tangents");
constexpr TextLiteral RecomputeToolTipText =
    Loc("MeshEditor.Details.Sections.RecomputeTangentsToolTip",
        "Specifies how tangents are recomputed after skinning, at runtime. Requires skin cache to "
        "be enabled for this mesh.");

// Recompute Tangents 항목이다(UE RecomputeTangentsChannelLabels — P 6390행, SetRecomputeTangents
// 번호 차례).
struct RecomputeChoice {
    TextLiteral label;
    TextLiteral toolTip;
};

constexpr RecomputeChoice RecomputeChoices[] = {
    {Loc("MeshEditor.Details.Recompute.Disabled", "Disabled"),
     Loc("MeshEditor.Details.Recompute.DisabledToolTip",
         "Tangents will not be recomputed after skinning for this section.")},
    {Loc("MeshEditor.Details.Recompute.NoMask", "Enabled with no mask"),
     Loc("MeshEditor.Details.Recompute.NoMaskToolTip",
         "Tangents will be recomputed after skinning for this section.")},
    {Loc("MeshEditor.Details.Recompute.Red", "Enabled using red mask"),
     Loc("MeshEditor.Details.Recompute.RedToolTip",
         "Tangents will be recomputed after skinning, for this section, and blended with the base "
         "pose normal using the red vertex color channel as a mask to blend in the recomputed "
         "tangents.")},
    {Loc("MeshEditor.Details.Recompute.Green", "Enabled using green mask"),
     Loc("MeshEditor.Details.Recompute.GreenToolTip",
         "Tangents will be recomputed after skinning, for this section, and blended with the base "
         "pose normal using the green vertex color channel as a mask to blend in the recomputed "
         "tangents.")},
    {Loc("MeshEditor.Details.Recompute.Blue", "Enabled using blue mask"),
     Loc("MeshEditor.Details.Recompute.BlueToolTip",
         "Tangents will be recomputed after skinning, for this section, and blended with the base "
         "pose normal using the blue vertex color channel as a mask to blend in the recomputed "
         "tangents.")},
};
constexpr uint32 RecomputeChoiceCount = sizeof(RecomputeChoices) / sizeof(RecomputeChoices[0]);
// 채널 마스크 항목의 첫 번호다(그 앞은 끔·마스크 없음).
constexpr uint32 FirstMaskChoice = 2;

// UE 여백·폭이다(PCH FSectionItemView, P 5535–5700행, S 2331행).
constexpr float SectionLabelMinWidth = 65.0f;
constexpr float SectionLabelGap = 5.0f;
// 값 칸이 이보다 좁으면 콤보를 이름 아래 줄에 놓는다(가장 긴 이름 뒤에 콤보 글이 남는 폭).
constexpr float SectionLineMinWidth = 210.0f;
constexpr float SectionLineGap = 2.0f;
// 줄바꿈 묶음이 자리를 받기 전(첫 측정)에 쓰는 폭이다. 넓게 잡아 첫 프레임부터 한 줄로 잰다.
constexpr float SectionFirstMeasureExtent = 2000.0f;
constexpr float SectionNameGap = 4.0f;
constexpr float LodNotePadding = 4.0f;
constexpr float LodCountPadding = 5.0f;
constexpr float GenerateUpToMinWidth = 40.0f;
constexpr ui::PropertyGridValueWidth SectionValueWidth{250.0f, 250.0f};
// Generate Up To 값 범위다(UE int8, 슬라이더 최댓값은 max(8, LOD 수)).
constexpr int32 GenerateUpToNone = -1;
constexpr int32 GenerateUpToMax = 127;
constexpr uint32 GenerateUpToMinSlider = 8;
// 스킨 메시에서 Generate Up To를 보이는 LOD다(UE P 5581행).
constexpr uint32 GenerateUpToLod = 0;

// 복사 JSON 키다(필드 도구 이름 — 8.6절 7).
constexpr StringView MaterialIndexKey = "materialIndex";
constexpr StringView EnableCollisionKey = "enableCollision";
constexpr StringView CastShadowKey = "castShadow";
constexpr StringView RayTracingKey = "visibleInRayTracing";
constexpr StringView DistanceFieldKey = "affectDistanceFieldLighting";
constexpr StringView ForceOpaqueKey = "forceOpaque";
constexpr StringView DisabledKey = "disabled";
constexpr StringView RecomputeKey = "recomputeTangent";
constexpr StringView RecomputeChannelKey = "recomputeTangentsVertexMaskChannel";
constexpr StringView GenerateUpToKey = "generateUpToLodIndex";

struct ChannelName {
    SkinVertexColorChannel channel;
    StringView name;
};

constexpr ChannelName ChannelNames[] = {
    {SkinVertexColorChannel::Red, "Red"},
    {SkinVertexColorChannel::Green, "Green"},
    {SkinVertexColorChannel::Blue, "Blue"},
    {SkinVertexColorChannel::None, "None"},
};

StringView ChannelNameOf(SkinVertexColorChannel channel) noexcept {
    for (const ChannelName& one : ChannelNames) {
        if (one.channel == channel) {
            return one.name;
        }
    }

    return "None";
}

// 복사 JSON의 bool 키다(종류마다 보이는 값 — materialIndex·채널·Generate Up To는 따로 다룬다).
struct FlagKey {
    StringView key;
    bool MeshSectionInfo::* value;
};

constexpr FlagKey StaticFlagKeys[] = {
    {EnableCollisionKey, &MeshSectionInfo::enableCollision},
    {CastShadowKey, &MeshSectionInfo::castShadow},
    {RayTracingKey, &MeshSectionInfo::visibleInRayTracing},
    {DistanceFieldKey, &MeshSectionInfo::affectDistanceFieldLighting},
    {ForceOpaqueKey, &MeshSectionInfo::forceOpaque},
};

constexpr FlagKey SkeletalFlagKeys[] = {
    {DisabledKey, &MeshSectionInfo::disabled},
    {RecomputeKey, &MeshSectionInfo::recomputeTangent},
    {CastShadowKey, &MeshSectionInfo::castShadow},
    {RayTracingKey, &MeshSectionInfo::visibleInRayTracing},
};

Span<const FlagKey> FlagKeysOf(MeshEditorKind kind) noexcept {
    return kind == MeshEditorKind::Skeletal ? Span<const FlagKey>(SkeletalFlagKeys)
                                            : Span<const FlagKey>(StaticFlagKeys);
}

// 체크 하나의 필드와 UE 제목이다(SectionFlag 차례 — 스킨 메시에 없는 체크는 제목이 비었다).
struct FlagRow {
    bool MeshSectionInfo::* value;
    StringView staticSet;
    StringView staticClear;
    StringView skeletalSet;
    StringView skeletalClear;
};

constexpr FlagRow FlagRows[] = {
    {&MeshSectionInfo::castShadow, "Staticmesh editor: Set Shadow Casting For section",
     "Staticmesh editor: Clear Shadow Casting For section",
     "Persona editor: Set Shadow Casting For Section",
     "Persona editor: Clear Shadow Casting For Section"},
    {&MeshSectionInfo::enableCollision, "Staticmesh editor: Set Collision For section",
     "Staticmesh editor: Clear Collision For section", "", ""},
    {&MeshSectionInfo::visibleInRayTracing,
     "Staticmesh editor: Set VisibleInRayTracing For section, the section will be visible in ray "
     "tracing effects",
     "Staticmesh editor: Clear VisibleInRayTracing For section",
     "Persona editor: Set Visible In RayTracing For Section",
     "Persona editor: Clear Visible In RayTracing For Section"},
    {&MeshSectionInfo::affectDistanceFieldLighting,
     "Staticmesh editor: Set AffectDistanceFieldLighting For section, the section will be affect "
     "distance field lighting",
     "Staticmesh editor: Clear AffectDistanceFieldLighting For section", "", ""},
    {&MeshSectionInfo::forceOpaque,
     "Staticmesh editor: Set Force Opaque For section, the section will be considered opaque in "
     "ray tracing effects",
     "Staticmesh editor: Clear Force Opaque For section", "", ""},
};

// 지금 값의 Recompute Tangents 항목 번호다(UE GetCurrentRecomputeTangentsSetting).
uint32 RecomputeChoiceOf(const MeshSectionInfo& info) noexcept {
    if (!info.recomputeTangent) {
        return 0;
    }

    const uint32 choice =
        FirstMaskChoice + static_cast<uint32>(info.recomputeTangentsVertexMaskChannel);
    return choice < RecomputeChoiceCount ? choice : 1;
}

Result<SharedPtr<ui::StackPanel>> MakePanel(Allocator& allocator,
                                            ui::StackDirection direction) noexcept {
    return SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, direction);
}

// 콤보의 고른 값이다. 좁은 칸에서 글자가 화살표를 덮지 않게 끝을 줄인다.
Result<SharedPtr<ui::TextLabel>> MakeComboLabel(Allocator& allocator, const InspectorRowUi& ui,
                                                const Text& text) noexcept {
    auto label = ui::MakePlainLabel(allocator, ui.shaper, text, ui.fontSize);
    if (!label) {
        return label;
    }

    auto shortened = ui::EnableEllipsis(*label.Value(), allocator, ui.shaper, ui.fontSize);
    return shortened ? Move(label) : Result<SharedPtr<ui::TextLabel>>::Failure(shortened.Error());
}

// "이름 [칸]" 줄이다(이름 최소 폭 65, 칸은 채움 — UE 섹션 칸 줄). 값 칸이 좁거나 칸 글이 길면 칸을
// 이름 아래 줄로 넘긴다(UE는 넘친 글이 잘린다). named가 있으면 이름표를 준다.
Result<SharedPtr<ui::WrapStack>>
MakeLabelledLine(Allocator& allocator, const InspectorRowUi& ui, const Text& label,
                 const Text& toolTip, const SharedPtr<ui::Element>& field,
                 SharedPtr<ui::TextLabel>* named = nullptr) noexcept {
    using LineResult = Result<SharedPtr<ui::WrapStack>>;
    auto line = SharedPtr<ui::WrapStack>::TryMake(allocator, allocator);
    auto name = ui::MakePlainLabel(allocator, ui.shaper, label, ui.fontSize);
    auto nameBox = SharedPtr<ui::SizeBox>::TryMake(allocator, allocator);
    if (!line || !name || !nameBox) {
        return LineResult::Failure(!line ? line.Error() : !name ? name.Error() : nameBox.Error());
    }

    line.Value()->SetUseAllottedSize(true);
    auto made = line.Value()->SetPreferredExtent(SectionFirstMeasureExtent);
    if (made) {
        made = line.Value()->SetSpacing({SectionLabelGap, SectionLineGap});
    }

    if (made) {
        made = nameBox.Value()->SetSizeRange(
            {SectionLabelMinWidth, 0.0f},
            {NumericLimits<float>::Max(), NumericLimits<float>::Max()});
    }

    if (made) {
        made = nameBox.Value()->TryAddChild(name.Value());
    }

    if (made) {
        made = line.Value()->TryAddSlot(nameBox.Value(),
                                        {.placement = {.vertical = ui::StackAlignment::Center}});
    }

    if (made) {
        made = line.Value()->TryAddSlot(field,
                                        {.fillEmptySpace = true,
                                         .fillLineWhenSizeLessThan = SectionLineMinWidth,
                                         .placement = {.vertical = ui::StackAlignment::Center}});
    }

    if (made) {
        made = ui::SetTextToolTip(*name.Value(), allocator, ui.shaper, toolTip);
    }

    if (named != nullptr) {
        *named = name.Value();
    }

    return made ? LineResult::Success(line.Value()) : LineResult::Failure(made.Error());
}

} // namespace

// ---- 읽기 ----

uint32 MeshDetailsLayout::LodCount() const noexcept {
    return static_cast<uint32>(shape_.lods.Size());
}

uint32 MeshDetailsLayout::SectionCount(uint32 lod) const noexcept {
    return lod < shape_.lods.Size() ? static_cast<uint32>(shape_.lods[lod].sections.Size()) : 0;
}

const MeshDetailsLayout::SectionState*
MeshDetailsLayout::FindSection(uint32 lod, uint32 section) const noexcept {
    return section < SectionCount(lod) ? &shape_.lods[lod].sections[section] : nullptr;
}

bool MeshDetailsLayout::CanChangeSectionSlot(uint32 lod, uint32 section) const noexcept {
    const SectionState* state = FindSection(lod, section);
    return state != nullptr && state->cloth == NoCloth && shape_.lods[lod].readable;
}

MeshDetailsLayout::SectionWidgets* MeshDetailsLayout::FindSectionWidgets(uint32 lod,
                                                                         uint32 section) noexcept {
    return lod < sectionWidgets_.Size() && section < sectionWidgets_[lod].Size()
               ? &sectionWidgets_[lod][section]
               : nullptr;
}

Text MeshDetailsLayout::SlotNameText(uint32 slot) const noexcept {
    const NamePool* pool = started_ ? document_->History().Registry().Names() : nullptr;
    Name name;
    (void)VisitMesh(false, MeshVisitor::CreateLambda([&](const MeshView& view) noexcept {
                        if (slot < view.slots->Size()) {
                            name = (*view.slots)[slot].slotName;
                        }

                        return Result<bool>::Success(false);
                    }));
    if (pool == nullptr || name.IsNone()) {
        return Text(SlotNoneNameText);
    }

    auto lease = document_->History().Registry().Names()->Acquire(name);
    return lease ? Text::FromValue(lease.Value().View()) : Text(SlotNoneNameText);
}

Text MeshDetailsLayout::SectionSlotText(const SectionState& state) const noexcept {
    if (state.slot == UnknownSlot) {
        return Text(SectionSlotUnknownText);
    }

    // 슬롯 수 밖 번호는 번호만 보인다(8.6절 9 — UE는 행을 만들지 않는다).
    if (state.slot >= shape_.slots) {
        return SectionSlotMissingText.Format({{"Slot", state.slot}});
    }

    const Text name = SlotNameText(state.slot);
    const bool modified = state.defaultSlot != UnknownSlot && state.defaultSlot != state.slot;
    return modified ? SectionSlotModifiedText.Format({{"Slot", state.slot}, {"Name", name}})
                    : SectionSlotNameText.Format({{"Slot", state.slot}, {"Name", name}});
}

Text MeshDetailsLayout::SectionSlotToolTip(uint32 lod, const SectionState& state) const noexcept {
    if (state.cloth != NoCloth) {
        return Text(SectionSlotClothToolTipText);
    }

    if (lod < shape_.lods.Size() && !shape_.lods[lod].readable) {
        return Text(SectionSlotUnreadableToolTipText);
    }

    return state.defaultSlot == state.slot
               ? Text()
               : SectionSlotModifiedToolTipText.Format({{"Slot", state.defaultSlot}});
}

// ---- 행 ----

Text MeshDetailsLayout::SectionFilterText(uint32 lod, uint32 section) const noexcept {
    const SectionState* state = FindSection(lod, section);
    String name(allocator_);
    if (state != nullptr && !state->material.IsNull() && AssetNameOf(state->material, name)) {
        return Text::FromValue(name.View());
    }

    return SectionNameText.Format({{"Section", section}});
}

Result<void> MeshDetailsLayout::AddLodCategory(InspectorLayoutBuilder& layout, uint32 lod,
                                               usize reserved, usize& rowsLeft) noexcept {
    // 섹션이 쓸 자리다. 알림 행 하나도 못 넣으면 이 LOD는 보이지 않는다.
    const usize settings = LodSettingRows(lod);
    const usize kept = reserved + settings;
    const usize room = rowsLeft > kept ? rowsLeft - kept : 0;
    const usize sections = SectionCount(lod);
    const bool tooMany = room == 0 || sections > room;
    if (tooMany) {
        Log::Warning(LogEditorMesh,
                     "The mesh details cannot show the {Count} sections of LOD {Lod}: the panel "
                     "has {Room} rows left",
                     sections, lod, room);
    }

    if (room == 0) {
        return Result<void>::Success();
    }

    rowsLeft -= settings + (tooMany || sections == 0 ? 1 : sections);

    StringBuilder<> category(allocator_);
    if (auto written = category.TryAppendFormat("LOD{}", lod); !written) {
        return written;
    }

    if (auto edited = layout.EditCategory(category.View(), InspectorCategoryPriority::Important,
                                          LodCategoryText.Format({{"Lod", lod}}));
        !edited) {
        return edited;
    }

    // 스킨 메시는 생성 LOD만, 정적 메시는 삼각형과 정점 수도 머리에 있다.
    const LodState& state = shape_.lods[lod];
    if (state.generated || kind_ == MeshEditorKind::Static) {
        auto header = InspectorRowFactory::CreateLambda(
            [weak = WeakFromThis(), lod](Allocator& allocator) noexcept {
                const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
                return layout ? layout->MakeLodHeader(allocator, lod)
                              : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
            });
        if (auto set = layout.SetCategoryHeader(category.View(), Move(header)); !set) {
            return set;
        }
    }

    if (auto added = AddSectionRows(layout, category.View(), lod, tooMany); !added) {
        return added;
    }

    return AddLodSettings(layout, category.View(), lod);
}

Result<void> MeshDetailsLayout::AddSectionRows(InspectorLayoutBuilder& layout, StringView category,
                                               uint32 lod, bool tooMany) noexcept {
    const WeakPtr<MeshDetailsLayout> weak = WeakFromThis();
    const bool skeletal = kind_ == MeshEditorKind::Skeletal;
    const uint32 count = tooMany ? 0 : SectionCount(lod);
    // 행이 이름·메뉴 항목을 빌리므로 세 배열은 자리를 미리 잡아 옮겨지지 않게 한다.
    constexpr usize MenuItemsPerRow = 2;
    Array<String> tags(allocator_);
    Array<InspectorRowMenuItem> items(allocator_);
    Array<InspectorCustomRow> rows(allocator_);
    if (!tags.TryReserve(count) || !rows.TryReserve(count + 1) ||
        !items.TryReserve(skeletal ? count * MenuItemsPerRow : 0)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 section = 0; section < count; ++section) {
        StringBuilder<> tagText(allocator_);
        String tag(allocator_);
        if (!tagText.TryAppendFormat("Section{}", section) || !tag.TryAssign(tagText.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        // 용량을 위에서 잡았으므로 실패하지 않는다.
        (void)tags.TryPushBack(Move(tag));
        InspectorCustomRow row;
        row.tag = tags[section].View();
        row.name = SectionNameText.Format({{"Section", section}});
        row.filterText = SectionFilterText(lod, section);
        row.valueWidth = SectionValueWidth;
        row.makeName =
            InspectorRowFactory::CreateLambda([weak, lod, section](Allocator& allocator) noexcept {
                const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
                return layout ? layout->MakeSectionName(allocator, lod, section)
                              : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
            });
        row.makeValue =
            InspectorRowFactory::CreateLambda([weak, lod, section](Allocator& allocator) noexcept {
                const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
                return layout ? layout->MakeSectionValue(allocator, lod, section)
                              : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
            });
        row.copy = Delegate<void()>::CreateLambda([weak, lod, section]() noexcept {
            if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                layout->CopySection(lod, section);
            }
        });
        row.paste = Delegate<void()>::CreateLambda([weak, lod, section]() noexcept {
            if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                layout->PasteSection(lod, section);
            }
        });
        if (skeletal) {
            const usize first = items.Size();
            for (const bool enable : {true, false}) {
                InspectorRowMenuItem item;
                item.label = enable ? Text(SectionEnableText) : Text(SectionDisableText);
                item.execute =
                    Delegate<void()>::CreateLambda([weak, lod, section, enable]() noexcept {
                        if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                            layout->SetSectionEnabled(lod, section, enable);
                        }
                    });
                (void)items.TryPushBack(Move(item));
            }

            row.menuItems = Span<InspectorRowMenuItem>(items.Data() + first, items.Size() - first);
        }

        (void)rows.TryPushBack(Move(row));
    }

    if (count == 0) {
        InspectorCustomRow note;
        note.tag = tooMany ? "TooManySections" : "NoSections";
        note.name = tooMany ? TooManySectionsText.Format({{"Count", SectionCount(lod)}})
                            : Text(NoSectionsText);
        note.makeWholeRow =
            InspectorRowFactory::CreateLambda([weak, lod, tooMany](Allocator& allocator) noexcept {
                const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
                if (!layout) {
                    return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
                }

                return layout->MakeSectionNote(
                    allocator,
                    tooMany ? TooManySectionsText.Format({{"Count", layout->SectionCount(lod)}})
                            : Text(NoSectionsText));
            });
        (void)rows.TryPushBack(Move(note));
    }

    InspectorCustomGroup group;
    group.tag = "Sections";
    group.name = Text(SectionsText);
    group.filterText = Text(SectionsText);
    // 정적 메시는 처음에 접혀 있다(UE S 2006행 — 스킨 메시는 펼침, P 3125행).
    group.initiallyCollapsed = !skeletal;
    group.copy = Delegate<void()>::CreateLambda([weak, lod]() noexcept {
        if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
            layout->CopySections(lod);
        }
    });
    group.canCopy = Delegate<bool()>::CreateLambda([weak, lod]() noexcept {
        const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
        return layout && layout->SectionCount(lod) > 0;
    });
    group.paste = Delegate<void()>::CreateLambda([weak, lod]() noexcept {
        if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
            layout->PasteSections(lod);
        }
    });
    group.rows = Span<InspectorCustomRow>(rows.Data(), rows.Size());
    return layout.AddCustomGroup(category, Move(group));
}

Result<SharedPtr<ui::Element>> MeshDetailsLayout::MakeLodHeader(Allocator& allocator,
                                                                uint32 lod) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!started_ || lod >= shape_.lods.Size()) {
        return ElementResult::Failure(!started_ ? ErrorCode::NotReady : ErrorCode::InvalidArgument);
    }

    auto line = MakePanel(allocator, ui::StackDirection::Horizontal);
    if (!line) {
        return ElementResult::Failure(line.Error());
    }

    const LodState& state = shape_.lods[lod];
    Result<void> made = Result<void>::Success();
    if (state.generated) {
        // 스킨 메시는 자기 원본을 줄인 LOD와 원본 없이 만드는 LOD를 나눠 적는다(UE P 4640행).
        const bool inlineReduced = kind_ == MeshEditorKind::Skeletal && state.hasSource;
        auto note = ui::MakeStyledLabel(
            allocator, rowUi_.shaper, Text(inlineReduced ? LodInlineReducedText : LodGeneratedText),
            {.typeface = ui::Typeface::Italic, .size = rowUi_.fontSize});
        if (!note) {
            return ElementResult::Failure(note.Error());
        }

        made = line.Value()->TryAddSlot(note.Value(), {.before = LodNotePadding,
                                                       .after = LodNotePadding,
                                                       .alignment = ui::StackAlignment::Center});
    }

    if (made && kind_ == MeshEditorKind::Static && lod < headerWidgets_.Size()) {
        // 수는 쿠킹이 끝나면 바뀌므로 글을 쥐고 고친다(SyncHeaders).
        auto triangles =
            ui::MakePlainLabel(allocator, rowUi_.shaper, HeaderTrianglesText(lod), rowUi_.fontSize);
        auto vertices =
            ui::MakePlainLabel(allocator, rowUi_.shaper, HeaderVerticesText(lod), rowUi_.fontSize);
        if (!triangles || !vertices) {
            return ElementResult::Failure(!triangles ? triangles.Error() : vertices.Error());
        }

        made =
            line.Value()->TryAddSlot(triangles.Value(), {.rule = ui::StackSizeRule::Fill,
                                                         .before = LodCountPadding,
                                                         .after = LodCountPadding,
                                                         .alignment = ui::StackAlignment::Center,
                                                         .mainAlignment = ui::StackAlignment::End});
        if (made) {
            made = line.Value()->TryAddSlot(vertices.Value(),
                                            {.before = LodCountPadding,
                                             .after = LodCountPadding,
                                             .alignment = ui::StackAlignment::Center});
        }

        headerWidgets_[lod] = {.triangles = triangles.Value(), .vertices = vertices.Value()};
    }

    return made ? ElementResult::Success(line.Value()) : ElementResult::Failure(made.Error());
}

Result<SharedPtr<ui::Element>> MeshDetailsLayout::MakeSectionNote(Allocator& allocator,
                                                                  const Text& text) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto line = MakePanel(allocator, ui::StackDirection::Horizontal);
    auto label = ui::MakePlainLabel(allocator, rowUi_.shaper, text, rowUi_.fontSize);
    if (!line || !label) {
        return ElementResult::Failure(!line ? line.Error() : label.Error());
    }

    auto made =
        line.Value()->TryAddSlot(label.Value(), {.rule = ui::StackSizeRule::Fill,
                                                 .alignment = ui::StackAlignment::Center,
                                                 .mainAlignment = ui::StackAlignment::Center});
    return made ? ElementResult::Success(line.Value()) : ElementResult::Failure(made.Error());
}

Result<SharedPtr<ui::Element>> MeshDetailsLayout::MakeSectionName(Allocator& allocator, uint32 lod,
                                                                  uint32 section) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    const SectionState* state = started_ ? FindSection(lod, section) : nullptr;
    SectionWidgets* widgets = FindSectionWidgets(lod, section);
    if (state == nullptr || widgets == nullptr) {
        return ElementResult::Failure(!started_ ? ErrorCode::NotReady : ErrorCode::InvalidArgument);
    }

    auto column = MakePanel(allocator, ui::StackDirection::Vertical);
    auto name = ui::MakePlainLabel(allocator, rowUi_.shaper,
                                   SectionNameText.Format({{"Section", section}}), rowUi_.fontSize);
    if (!column || !name) {
        return ElementResult::Failure(!column ? column.Error() : name.Error());
    }

    auto made = column.Value()->TryAddSlot(name.Value(), {});
    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    // 꺼진 섹션은 칸 대신 글만 있다(UE ShowDisabledSectionDetail — 스킨 메시).
    if (kind_ == MeshEditorKind::Skeletal && state->info.disabled) {
        auto disabled = ui::MakePlainLabel(allocator, rowUi_.shaper, Text(SectionDisabledText),
                                           rowUi_.fontSize);
        if (!disabled) {
            return ElementResult::Failure(disabled.Error());
        }

        disabled.Value()->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
        made = ui::SetTextToolTip(*disabled.Value(), allocator, rowUi_.shaper,
                                  Text(SectionDisabledToolTipText));
        if (made) {
            made = column.Value()->TryAddSlot(disabled.Value(), {.before = SectionNameGap});
        }

        return made ? ElementResult::Success(column.Value()) : ElementResult::Failure(made.Error());
    }

    if (made = AddMarkChecks(allocator, *column.Value(), {.lod = lod, .index = section},
                             widgets->marks);
        !made) {
        return ElementResult::Failure(made.Error());
    }

    if (kind_ != MeshEditorKind::Skeletal || lod != GenerateUpToLod) {
        return ElementResult::Success(column.Value());
    }

    // Generate Up To 체크와 숫자 칸이다(UE P 5575–5611행).
    const WeakPtr<MeshDetailsLayout> weak = WeakFromThis();
    const int32 current = state->info.generateUpToLodIndex;
    const bool limited = current != GenerateUpToNone;
    auto check = MakeMeshCheck(
        allocator, rowUi_, Text(GenerateUpToText), true, limited,
        Delegate<void(ui::CheckState)>::CreateLambda([weak, lod,
                                                      section](ui::CheckState checked) noexcept {
            if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                layout->SetGenerateUpTo(lod, section,
                                        checked == ui::CheckState::Checked ? static_cast<int32>(lod)
                                                                           : GenerateUpToNone);
            }
        }));
    auto line = MakePanel(allocator, ui::StackDirection::Horizontal);
    auto box = SharedPtr<ui::NumericEntryBox>::TryMake(allocator, allocator, rowUi_.shaper,
                                                       rowUi_.platform);
    if (!check || !line || !box) {
        return ElementResult::Failure(!check ? check.Error() : !line ? line.Error() : box.Error());
    }

    const uint32 lods = LodCount();
    ui::NumericEntryBox& entry = *box.Value();
    made = entry.Initialize(rowUi_.fontSize, true);
    if (made) {
        made = entry.SetNumericKind(ui::NumericKind::Int8);
    }

    if (made) {
        made = entry.SetValueRange(static_cast<double>(lod), static_cast<double>(GenerateUpToMax));
    }

    if (made) {
        // 슬라이더 최댓값은 max(8, LOD 수)다. 값 범위(127)는 넘지 않는다.
        const uint32 wanted = lods > GenerateUpToMinSlider ? lods : GenerateUpToMinSlider;
        const uint32 highest = static_cast<uint32>(GenerateUpToMax);
        made = entry.SetSliderRange(static_cast<double>(lod),
                                    static_cast<double>(wanted < highest ? wanted : highest));
    }

    if (made) {
        made = entry.Spin()->SetMinDesiredWidth(GenerateUpToMinWidth);
    }

    if (made) {
        made = entry.SetValue(static_cast<double>(limited ? current : static_cast<int32>(lod)));
    }

    if (made) {
        made = ui::SetTextToolTip(*check.Value(), allocator, rowUi_.shaper,
                                  GenerateUpToToolTipText.Format({{"Section", section}}));
    }

    if (made) {
        made = line.Value()->TryAddSlot(check.Value(), {.rule = ui::StackSizeRule::Fill,
                                                        .alignment = ui::StackAlignment::Center});
    }

    if (made) {
        made = line.Value()->TryAddSlot(box.Value(), {.before = SectionLabelGap,
                                                      .after = SectionLabelGap,
                                                      .alignment = ui::StackAlignment::Center});
    }

    if (made) {
        made = column.Value()->TryAddSlot(line.Value(), {.before = SectionNameGap});
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    // 끄는 동안은 칸 안의 값만 바뀌고 확정할 때 한 번 쓴다(실행 취소 하나).
    entry.SetOnValueCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateLambda(
        [weak, own = WeakPtr<ui::NumericEntryBox>(box.Value()), lod,
         section](double value, ui::SpinCommitReason) noexcept {
            if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                layout->CommitGenerateUpTo(lod, section, own, value);
            }
        }));
    entry.SetVisibility(limited ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    widgets->generate = check.Value();
    widgets->generateUpTo = box.Value();
    widgets->shownUpTo = current;
    return ElementResult::Success(column.Value());
}

Result<SharedPtr<ui::CheckBox>> MeshDetailsLayout::MakeSectionFlag(Allocator& allocator, uint32 lod,
                                                                   uint32 section, SectionFlag flag,
                                                                   const Text& label) noexcept {
    const SectionState* state = FindSection(lod, section);
    SectionWidgets* widgets = FindSectionWidgets(lod, section);
    if (state == nullptr || widgets == nullptr) {
        return Result<SharedPtr<ui::CheckBox>>::Failure(ErrorCode::InvalidArgument);
    }

    const usize index = static_cast<usize>(flag);
    auto check = MakeMeshCheck(
        allocator, rowUi_, label, false, state->info.*FlagRows[index].value,
        Delegate<void(ui::CheckState)>::CreateLambda(
            [weak = WeakFromThis(), lod, section, flag](ui::CheckState checked) noexcept {
                if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                    layout->SetSectionFlag(lod, section, flag, checked == ui::CheckState::Checked);
                }
            }));
    if (check) {
        widgets->flags[index] = check.Value();
    }

    return check;
}

Result<SharedPtr<ui::Element>> MeshDetailsLayout::MakeSectionValue(Allocator& allocator, uint32 lod,
                                                                   uint32 section) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    const SectionState* state = started_ ? FindSection(lod, section) : nullptr;
    SectionWidgets* widgets = FindSectionWidgets(lod, section);
    if (state == nullptr || widgets == nullptr) {
        return ElementResult::Failure(!started_ ? ErrorCode::NotReady : ErrorCode::InvalidArgument);
    }

    const WeakPtr<MeshDetailsLayout> weak = WeakFromThis();
    auto content = MakePanel(allocator, ui::StackDirection::Vertical);
    auto slotLabel = MakeComboLabel(allocator, rowUi_, SectionSlotText(*state));
    auto slotCombo = SharedPtr<ui::ComboButton>::TryMake(allocator, allocator);
    if (!content || !slotLabel || !slotCombo) {
        return ElementResult::Failure(!content     ? content.Error()
                                      : !slotLabel ? slotLabel.Error()
                                                   : slotCombo.Error());
    }

    // 메뉴 함수는 콤보가 쥐므로 콤보 주소는 늘 살아 있다.
    ui::ComboButton* combo = slotCombo.Value().Get();
    const Text slotToolTip = SectionSlotToolTip(lod, *state);
    auto made = combo->Construct(
        {.content = slotLabel.Value(),
         .makeMenu =
             ui::MenuAnchor::MenuFactory::CreateLambda([weak, combo, lod, section]() noexcept {
                 const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
                 return layout ? layout->MakeSectionSlotMenu(*combo, lod, section)
                               : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
             })});
    if (made) {
        made = ui::SetTextToolTip(*combo, allocator, rowUi_.shaper, slotToolTip);
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    combo->SetEnabled(CanChangeSectionSlot(lod, section));
    SharedPtr<ui::TextLabel> slotNameLabel;
    auto slotLine = MakeLabelledLine(allocator, rowUi_, Text(SectionSlotLabelText), slotToolTip,
                                     slotCombo.Value(), &slotNameLabel);
    if (!slotLine) {
        return ElementResult::Failure(slotLine.Error());
    }

    made = content.Value()->TryAddSlot(slotLine.Value(), {});
    struct FlagLabel {
        SectionFlag flag;
        TextLiteral label;
    };

    if (made && kind_ == MeshEditorKind::Static) {
        // 체크는 이어 놓고(UE S 2331행), 칸이 좁으면 다음 줄로 넘긴다(UE는 넘친 체크가 잘린다).
        constexpr FlagLabel Labels[] = {
            {SectionFlag::CastShadow, CastShadowText},
            {SectionFlag::EnableCollision, EnableCollisionText},
            {SectionFlag::VisibleInRayTracing, StaticRayTracingText},
            {SectionFlag::AffectDistanceFieldLighting, DistanceFieldText},
            {SectionFlag::ForceOpaque, ForceOpaqueText},
        };
        auto flags = SharedPtr<ui::WrapStack>::TryMake(allocator, allocator);
        if (!flags) {
            return ElementResult::Failure(flags.Error());
        }

        flags.Value()->SetUseAllottedSize(true);
        made = flags.Value()->SetPreferredExtent(SectionFirstMeasureExtent);
        if (made) {
            made = flags.Value()->SetSpacing({SectionLineGap * 2, SectionLineGap});
        }

        if (!made) {
            return ElementResult::Failure(made.Error());
        }

        for (const FlagLabel& one : Labels) {
            auto check = MakeSectionFlag(allocator, lod, section, one.flag, Text(one.label));
            if (!check) {
                return ElementResult::Failure(check.Error());
            }

            if (one.flag == SectionFlag::EnableCollision) {
                const bool used = static_cast<int32>(lod) == shape_.collisionLod;
                check.Value()->SetEnabled(used);
                made = ui::SetTextToolTip(
                    *check.Value(), allocator, rowUi_.shaper,
                    Text(used ? CollisionOnToolTipText : CollisionOffToolTipText));
            }

            if (made) {
                // 칸보다 긴 이름은 말줄임한다(전체 이름은 MakeMeshCheck의 툴팁이 보인다).
                made = flags.Value()->TryAddSlot(check.Value(), {.shrinksToLine = true});
            }

            if (!made) {
                return ElementResult::Failure(made.Error());
            }
        }

        made = content.Value()->TryAddSlot(flags.Value(), {.before = SectionLineGap});
    } else if (made) {
        auto cloth = MakeSectionClothCombo(allocator, lod, section);
        if (!cloth) {
            return ElementResult::Failure(cloth.Error());
        }

        auto clothLine =
            MakeLabelledLine(allocator, rowUi_, Text(ClothLabelText), Text(), cloth.Value());
        if (!clothLine) {
            return ElementResult::Failure(clothLine.Error());
        }

        made = content.Value()->TryAddSlot(clothLine.Value(), {.before = SectionLineGap});
        if (!made) {
            return ElementResult::Failure(made.Error());
        }

        auto recomputeLabel = MakeComboLabel(
            allocator, rowUi_, Text(RecomputeChoices[RecomputeChoiceOf(state->info)].label));
        auto recompute = SharedPtr<ui::ComboButton>::TryMake(allocator, allocator);
        if (!recomputeLabel || !recompute) {
            return ElementResult::Failure(!recomputeLabel ? recomputeLabel.Error()
                                                          : recompute.Error());
        }

        ui::ComboButton* tangents = recompute.Value().Get();
        made = tangents->Construct(
            {.content = recomputeLabel.Value(),
             .makeMenu = ui::MenuAnchor::MenuFactory::CreateLambda(
                 [weak, tangents, lod, section]() noexcept {
                     const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
                     return layout ? layout->MakeRecomputeMenu(*tangents, lod, section)
                                   : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
                 })});
        if (made) {
            made =
                ui::SetTextToolTip(*tangents, allocator, rowUi_.shaper, Text(RecomputeToolTipText));
        }

        if (!made) {
            return ElementResult::Failure(made.Error());
        }

        auto line = MakeLabelledLine(allocator, rowUi_, Text(RecomputeLabelText), Text(),
                                     recompute.Value());
        if (!line) {
            return ElementResult::Failure(line.Error());
        }

        made = content.Value()->TryAddSlot(line.Value(), {.before = SectionLineGap});
        constexpr FlagLabel Labels[] = {
            {SectionFlag::CastShadow, CastShadowsText},
            {SectionFlag::VisibleInRayTracing, SkeletalRayTracingText},
        };
        for (const FlagLabel& one : Labels) {
            auto check = MakeSectionFlag(allocator, lod, section, one.flag, Text(one.label));
            if (!check) {
                return ElementResult::Failure(check.Error());
            }

            if (made) {
                made = content.Value()->TryAddSlot(check.Value(),
                                                   {.before = SectionLineGap,
                                                    .crossBefore = SectionLineGap,
                                                    .crossAfter = SectionLineGap,
                                                    .alignment = ui::StackAlignment::Start});
            }
        }

        widgets->recomputeText = recomputeLabel.Value();
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    // 머티리얼 칸은 지금 슬롯의 머티리얼을 보이기만 한다(UE EnableContentPicker·AllowClear·
    // DisplayUseSelected 끔 — 고르기는 Material Slots 범주 몫). enabled가 거짓이라 칸이 onChanged를
    // 부르지 않는다.
    auto material = InspectorObjectEntryBox::Make(
        allocator, rowUi_,
        {.allowedType = ObjectTypeIdOf<MaterialBase>(),
         .current = Delegate<ObjectHandle()>::CreateLambda([weak, lod, section]() noexcept {
             const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
             const SectionState* now = layout ? layout->FindSection(lod, section) : nullptr;
             return now != nullptr ? layout->SlotMaterials(now->slot).material : ObjectHandle{};
         }),
         .onChanged = Delegate<void(ObjectHandle)>::CreateLambda([](ObjectHandle) noexcept {}),
         .allowClear = false,
         .enabled = Delegate<bool()>::CreateLambda([]() noexcept { return false; }),
         .customContent = content.Value()});
    if (!material) {
        return ElementResult::Failure(material.Error());
    }

    widgets->material = material.Value();
    widgets->slot = slotCombo.Value();
    widgets->slotText = slotLabel.Value();
    widgets->slotLabel = slotNameLabel;
    return ElementResult::Success(material.Value());
}

Result<SharedPtr<ui::Element>> MeshDetailsLayout::MakeSectionSlotMenu(ui::ComboButton& combo,
                                                                      uint32 lod,
                                                                      uint32 section) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    const SectionState* state = started_ ? FindSection(lod, section) : nullptr;
    if (state == nullptr) {
        return ElementResult::Failure(!started_ ? ErrorCode::NotReady : ErrorCode::InvalidArgument);
    }

    auto context = ui::MenuContext::ForElement(allocator_, combo, rowUi_.shaper, combo);
    if (!context) {
        return ElementResult::Failure(context.Error());
    }

    // 지금 슬롯을 뺀 모든 슬롯이다. 기본 슬롯은 이름 끝에 표시한다(UE P 5195행).
    ui::MenuBuilder menu(context.Value(), &combo);
    for (uint32 slot = 0; slot < shape_.slots; ++slot) {
        if (slot == state->slot) {
            continue;
        }

        const Text name = SlotNameText(slot);
        const TextLiteral& format =
            slot == state->defaultSlot ? SectionSlotDefaultText : SectionSlotNameText;
        menu.AddEntry(format.Format({{"Slot", slot}, {"Name", name}}),
                      {.execute = Delegate<void()>::CreateLambda(
                           [weak = WeakFromThis(), lod, section, slot]() noexcept {
                               if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                                   layout->SetSectionSlot(lod, section, slot);
                               }
                           }),
                       .toolTip = Text(SectionSlotEntryToolTipText)});
    }

    auto panel = menu.MakePanel();
    return panel ? ElementResult::Success(panel.Value()) : ElementResult::Failure(panel.Error());
}

Result<SharedPtr<ui::Element>>
MeshDetailsLayout::MakeRecomputeMenu(ui::ComboButton& combo, uint32 lod, uint32 section) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!started_) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    auto context = ui::MenuContext::ForElement(allocator_, combo, rowUi_.shaper, combo);
    if (!context) {
        return ElementResult::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), &combo);
    for (uint32 choice = 0; choice < RecomputeChoiceCount; ++choice) {
        menu.AddEntry(Text(RecomputeChoices[choice].label),
                      {.execute = Delegate<void()>::CreateLambda(
                           [weak = WeakFromThis(), lod, section, choice]() noexcept {
                               if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                                   layout->SetRecomputeTangents(lod, section, choice);
                               }
                           }),
                       .toolTip = Text(RecomputeChoices[choice].toolTip)});
    }

    auto panel = menu.MakePanel();
    return panel ? ElementResult::Success(panel.Value()) : ElementResult::Failure(panel.Error());
}

void MeshDetailsLayout::SyncSection(uint32 lod, uint32 section) noexcept {
    const SectionState* state = started_ ? FindSection(lod, section) : nullptr;
    SectionWidgets* widgets = FindSectionWidgets(lod, section);
    if (state == nullptr || widgets == nullptr) {
        return;
    }

    Result<void> made = Result<void>::Success();
    const auto keep = [&made](Result<void> next) noexcept {
        if (made && !next) {
            made = Move(next);
        }
    };
    if (const SharedPtr<InspectorObjectEntryBox> material = widgets->material.Lock()) {
        keep(material->Refresh());
    }

    if (const SharedPtr<ui::TextLabel> label = widgets->slotText.Lock()) {
        keep(ui::BindPlainLabel(*label, rowUi_.shaper, SectionSlotText(*state), rowUi_.fontSize));
    }

    if (const SharedPtr<ui::ComboButton> combo = widgets->slot.Lock()) {
        combo->SetEnabled(CanChangeSectionSlot(lod, section));
        keep(
            ui::SetTextToolTip(*combo, allocator_, rowUi_.shaper, SectionSlotToolTip(lod, *state)));
    }

    if (const SharedPtr<ui::TextLabel> label = widgets->slotLabel.Lock()) {
        keep(
            ui::SetTextToolTip(*label, allocator_, rowUi_.shaper, SectionSlotToolTip(lod, *state)));
    }

    if (const SharedPtr<ui::TextLabel> label = widgets->clothText.Lock()) {
        keep(ui::BindPlainLabel(*label, rowUi_.shaper, ClothText(state->cloth, state->clothLod),
                                rowUi_.fontSize));
    }

    if (const SharedPtr<ui::ComboButton> combo = widgets->cloth.Lock()) {
        combo->SetEnabled(CanChangeSectionCloth(lod, section));
    }

    if (const SharedPtr<ui::TextLabel> label = widgets->recomputeText.Lock()) {
        keep(ui::BindPlainLabel(*label, rowUi_.shaper,
                                Text(RecomputeChoices[RecomputeChoiceOf(state->info)].label),
                                rowUi_.fontSize));
    }

    for (usize index = 0; index < SectionFlagCount; ++index) {
        const SharedPtr<ui::CheckBox> check = widgets->flags[index].Lock();
        if (!check) {
            continue;
        }

        keep(check->SetState(MeshCheckState(state->info.*FlagRows[index].value)));
        if (index == static_cast<usize>(SectionFlag::EnableCollision)) {
            const bool used = static_cast<int32>(lod) == shape_.collisionLod;
            if (check->IsEnabled() != used) {
                check->SetEnabled(used);
                keep(ui::SetTextToolTip(
                    *check, allocator_, rowUi_.shaper,
                    Text(used ? CollisionOnToolTipText : CollisionOffToolTipText)));
            }
        }
    }

    const int32 upTo = state->info.generateUpToLodIndex;
    const bool limited = upTo != GenerateUpToNone;
    if (const SharedPtr<ui::CheckBox> check = widgets->generate.Lock()) {
        keep(check->SetState(MeshCheckState(limited)));
    }

    // 글자 모드인 칸은 값만 받고 글자는 그대로 둔다(SpinBox::SetValue). 아직 편집하지 않은 글이면
    // 새 값으로 바꾼다 — 초점을 잃을 때 옛 글을 확정해 다른 편집·실행 취소를 되무르지 않게 한다.
    if (const SharedPtr<ui::NumericEntryBox> box = widgets->generateUpTo.Lock()) {
        if (limited) {
            keep(box->SetValue(static_cast<double>(upTo)));
            const ui::SpinBox* spin = box->Spin();
            if (upTo != widgets->shownUpTo && spin != nullptr && spin->IsEditing()) {
                StringBuilder<> shown(allocator_);
                StringBuilder<> next(allocator_);
                keep(shown.TryAppendFormat("{}", widgets->shownUpTo));
                keep(next.TryAppendFormat("{}", upTo));
                if (spin->Editor()->GetText() == shown.View()) {
                    keep(spin->Editor()->SetText(next.View()));
                }
            }
        }

        widgets->shownUpTo = upTo;

        box->SetVisibility(limited ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    }

    if (!made) {
        Warn("refresh a section row", made.Error());
    }
}

// ---- 쓰기 ----

bool MeshDetailsLayout::HasSectionLod(const MeshView& view, uint32 lod) noexcept {
    return lod < (view.staticMesh != nullptr ? view.staticMesh->sourceLods.Size()
                                             : view.skeletalMesh->sourceLods.Size());
}

MeshSectionInfo MeshDetailsLayout::ReadSectionInfo(const MeshView& view, uint32 lod,
                                                   uint32 section) noexcept {
    return view.staticMesh != nullptr
               ? StaticMeshSectionInfoForEdit(*view.staticMesh, lod, section)
               : SkeletalMeshSectionInfoForEdit(*view.skeletalMesh, lod, section);
}

Result<bool> MeshDetailsLayout::WriteSectionInfo(const MeshView& view, uint32 lod, uint32 section,
                                                 const MeshSectionInfo& info) const noexcept {
    if (view.staticMesh != nullptr) {
        return SetStaticMeshSectionInfo(*view.staticMesh, lod, section, info);
    }

    SkeletalMesh& mesh = *view.skeletalMesh;
    if (lod != 0) {
        return SetSkeletalMeshSectionInfo(mesh, lod, section, info);
    }

    // 쓰기 전 값을 기억했다가 되쓴다(자기 항목이 있거나 값이 같으면 아무 일도 없다). 앞 LOD에서
    // 이어받는 LOD는 기준 LOD를 따라간다.
    Array<Optional<MeshSectionInfo>> kept(allocator_);
    for (uint32 other = 1; other < mesh.sourceLods.Size(); ++other) {
        Optional<MeshSectionInfo> own;
        if (section < SectionCount(other) && SkeletalMeshSectionLod(mesh, other) == other) {
            own = SkeletalMeshSectionInfoForEdit(mesh, other, section);
        }

        if (auto added = kept.TryPushBack(own); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    auto written = SetSkeletalMeshSectionInfo(mesh, lod, section, info);
    for (uint32 other = 1; written && other <= kept.Size(); ++other) {
        const Optional<MeshSectionInfo>& own = kept[other - 1];
        if (!own.HasValue()) {
            continue;
        }

        if (auto restored = SetSkeletalMeshSectionInfo(mesh, other, section, own.Value());
            !restored) {
            return restored;
        }
    }

    return written;
}

Result<bool> MeshDetailsLayout::WriteSectionSlot(const MeshView& view, uint32 lod, uint32 section,
                                                 uint32 slot, uint32 defaultSlot) noexcept {
    if (view.staticMesh != nullptr) {
        if (lod >= view.staticMesh->sourceLods.Size()) {
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        MeshSectionInfo info = StaticMeshSectionInfoForEdit(*view.staticMesh, lod, section);
        info.materialIndex = static_cast<int32>(slot);
        return SetStaticMeshSectionInfo(*view.staticMesh, lod, section, info);
    }

    if (lod >= view.skeletalMesh->sourceLods.Size()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    // 기본 슬롯이면 덮어쓰기를 지운다(UE P 6615행 — INDEX_NONE).
    Array<int32>& map = view.skeletalMesh->sourceLods[lod].lodMaterialMap;
    const int32 value =
        slot == defaultSlot ? SkeletalMeshNoMaterialRemap : static_cast<int32>(slot);
    if (section >= map.Size()) {
        if (value == SkeletalMeshNoMaterialRemap) {
            return Result<bool>::Success(false);
        }

        if (auto reserved = map.TryReserve(section + 1); !reserved) {
            return Result<bool>::Failure(reserved.Error());
        }

        while (map.Size() <= section) {
            (void)map.TryPushBack(SkeletalMeshNoMaterialRemap);
        }
    }

    if (map[section] == value) {
        return Result<bool>::Success(false);
    }

    map[section] = value;
    return Result<bool>::Success(true);
}

void MeshDetailsLayout::EditSection(uint32 lod, uint32 section, StringView title,
                                    const SectionChange& change) noexcept {
    if (!started_ || FindSection(lod, section) == nullptr) {
        Warn(title, started_ ? ErrorCode::InvalidArgument : ErrorCode::NotReady);
        return;
    }

    const StringView fields[] = {"sectionInfo"};
    Edit(fields, title,
         MeshVisitor::CreateLambda([&](const MeshView& view) noexcept -> Result<bool> {
             if (!HasSectionLod(view, lod)) {
                 return Result<bool>::Failure(ErrorCode::InvalidArgument);
             }

             MeshSectionInfo info = ReadSectionInfo(view, lod, section);
             change.Execute(info);
             return WriteSectionInfo(view, lod, section, info);
         }));
    // 쓰지 못했으면 누른 체크를 문서 값으로 돌려놓는다(썼으면 이미 맞췄다).
    SyncSection(lod, section);
}

void MeshDetailsLayout::SetSectionSlot(uint32 lod, uint32 section, uint32 slot) noexcept {
    if (!started_ || !CanChangeSectionSlot(lod, section) || slot >= shape_.slots) {
        Warn("change the section material slot",
             started_ ? ErrorCode::InvalidArgument : ErrorCode::NotReady);
        return;
    }

    const SectionState state = *FindSection(lod, section);
    if (state.slot == slot) {
        return;
    }

    const StringView field =
        kind_ == MeshEditorKind::Skeletal ? StringView("sourceLods") : StringView("sectionInfo");
    Edit(Span<const StringView>(&field, 1),
         Title("Persona editor: Section material slot changed",
               "Staticmesh editor: Section material slot changed"),
         MeshVisitor::CreateLambda([&](const MeshView& view) noexcept {
             return WriteSectionSlot(view, lod, section, slot, state.defaultSlot);
         }));
}

void MeshDetailsLayout::SetSectionFlag(uint32 lod, uint32 section, SectionFlag flag,
                                       bool on) noexcept {
    const FlagRow& row = FlagRows[static_cast<usize>(flag)];
    const StringView title =
        Title(on ? row.skeletalSet : row.skeletalClear, on ? row.staticSet : row.staticClear);
    if (title.IsEmpty()) {
        Warn("change a section flag that skeletal meshes do not have", ErrorCode::Unsupported);
        return;
    }

    EditSection(lod, section, title,
                SectionChange::CreateLambda(
                    [&row, on](MeshSectionInfo& info) noexcept { info.*row.value = on; }));
}

void MeshDetailsLayout::SetGenerateUpTo(uint32 lod, uint32 section, int32 value) noexcept {
    const bool allowed =
        value == GenerateUpToNone || (value >= static_cast<int32>(lod) && value <= GenerateUpToMax);
    if (kind_ != MeshEditorKind::Skeletal || !allowed) {
        Warn("change the last LOD that uses the section", ErrorCode::InvalidArgument);
        return;
    }

    EditSection(lod, section, "Set Generate Up To",
                SectionChange::CreateLambda([value](MeshSectionInfo& info) noexcept {
                    info.generateUpToLodIndex = value;
                }));
}

void MeshDetailsLayout::CommitGenerateUpTo(uint32 lod, uint32 section,
                                           const WeakPtr<ui::NumericEntryBox>& box,
                                           double value) noexcept {
    // 다시 짓기 전의 칸이나, 꺼져서 숨은 칸이 초점을 잃으며 확정한 값은 쓰지 않는다.
    const SectionState* state = started_ ? FindSection(lod, section) : nullptr;
    const SectionWidgets* widgets = FindSectionWidgets(lod, section);
    if (state == nullptr || widgets == nullptr ||
        state->info.generateUpToLodIndex == GenerateUpToNone) {
        return;
    }

    const SharedPtr<ui::NumericEntryBox> live = widgets->generateUpTo.Lock();
    if (!live || !(live == box.Lock())) {
        return;
    }

    SetGenerateUpTo(lod, section, static_cast<int32>(value));
}

void MeshDetailsLayout::SetRecomputeTangents(uint32 lod, uint32 section, uint32 choice) noexcept {
    if (kind_ != MeshEditorKind::Skeletal || choice >= RecomputeChoiceCount) {
        Warn("change how the section tangents are recomputed", ErrorCode::InvalidArgument);
        return;
    }

    EditSection(lod, section, "Persona editor: Set Recompute Tangent Vertex Color Mask For Section",
                SectionChange::CreateLambda([choice](MeshSectionInfo& info) noexcept {
                    info.recomputeTangent = choice != 0;
                    info.recomputeTangentsVertexMaskChannel =
                        choice >= FirstMaskChoice
                            ? static_cast<SkinVertexColorChannel>(choice - FirstMaskChoice)
                            : SkinVertexColorChannel::None;
                }));
}

void MeshDetailsLayout::SetSectionEnabled(uint32 lod, uint32 section, bool enabled) noexcept {
    if (kind_ != MeshEditorKind::Skeletal) {
        Warn("enable or disable a static mesh section", ErrorCode::Unsupported);
        return;
    }

    EditSection(lod, section, "Set section disabled flag.",
                SectionChange::CreateLambda(
                    [enabled](MeshSectionInfo& info) noexcept { info.disabled = !enabled; }));
}

// ---- 복사·붙여넣기 ----

Result<void> MeshDetailsLayout::WriteSectionJson(JsonWriter& writer,
                                                 const SectionState& state) const noexcept {
    auto made = writer.BeginObject();
    // 모르는 슬롯은 적지 않는다(붙여넣기는 없는 키를 건너뛴다).
    if (made && state.slot != UnknownSlot) {
        made = writer.Key(MaterialIndexKey);
        if (made) {
            made = writer.UInt64(state.slot);
        }
    }

    for (const FlagKey& flag : FlagKeysOf(kind_)) {
        if (made) {
            made = writer.Key(flag.key);
        }

        if (made) {
            made = writer.Bool(state.info.*flag.value);
        }
    }

    if (made && kind_ == MeshEditorKind::Skeletal) {
        made = writer.Key(RecomputeChannelKey);
        if (made) {
            made = writer.String(ChannelNameOf(state.info.recomputeTangentsVertexMaskChannel));
        }

        if (made) {
            made = writer.Key(GenerateUpToKey);
        }

        if (made) {
            made = writer.Int64(state.info.generateUpToLodIndex);
        }
    }

    if (!made) {
        return made;
    }

    return writer.EndObject();
}

Result<void> MeshDetailsLayout::ReadPastedSection(JsonValue value, uint32 lod,
                                                  PastedSection& out) noexcept {
    const SectionState* state = FindSection(lod, out.section);
    if (state == nullptr || !value.IsObject()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out.info = state->info;
    for (const FlagKey& flag : FlagKeysOf(kind_)) {
        const JsonValue found = value.Find(flag.key);
        if (!found.IsValid()) {
            continue;
        }

        if (!found.IsBool()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        out.info.*flag.value = found.GetBool();
        out.known = true;
    }

    if (const JsonValue found = value.Find(MaterialIndexKey); found.IsValid()) {
        out.known = true;
        auto slot = found.TryGetInt64();
        if (!slot) {
            return Result<void>::Failure(slot.Error());
        }

        // 바꿀 수 없는 슬롯(천에 묶임·읽지 못한 원본)과 없는 슬롯은 그 키만 건너뛴다.
        const bool inRange = slot.Value() >= 0 && slot.Value() < static_cast<int64>(shape_.slots);
        const uint32 wanted = inRange ? static_cast<uint32>(slot.Value()) : UnknownSlot;
        if (inRange && CanChangeSectionSlot(lod, out.section)) {
            out.slot = wanted;
        } else if (!inRange || wanted != state->slot) {
            Log::Warning(LogEditorMesh,
                         "The pasted material slot {Slot} was not applied to section {Section} of "
                         "LOD {Lod}: the mesh does not have the slot or the slot cannot change",
                         slot.Value(), out.section, lod);
        }
    }

    if (kind_ != MeshEditorKind::Skeletal) {
        return Result<void>::Success();
    }

    if (const JsonValue found = value.Find(RecomputeChannelKey); found.IsValid()) {
        const ChannelName* channel = nullptr;
        for (const ChannelName& one : ChannelNames) {
            if (found.IsString() && found.GetString() == one.name) {
                channel = &one;
            }
        }

        if (channel == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        out.info.recomputeTangentsVertexMaskChannel = channel->channel;
        out.known = true;
    }

    if (const JsonValue found = value.Find(GenerateUpToKey); found.IsValid()) {
        out.known = true;
        auto upTo = found.TryGetInt64();
        if (!upTo) {
            return Result<void>::Failure(upTo.Error());
        }

        // 그 LOD보다 작은 번호는 뜻이 없다(UE check — 다른 LOD에서 복사한 값).
        if (upTo.Value() == GenerateUpToNone ||
            (upTo.Value() >= static_cast<int64>(lod) && upTo.Value() <= GenerateUpToMax)) {
            out.info.generateUpToLodIndex = static_cast<int32>(upTo.Value());
        } else {
            Log::Warning(LogEditorMesh,
                         "The pasted last LOD {Value} was not applied to section {Section} of LOD "
                         "{Lod}: it is out of range",
                         upTo.Value(), out.section, lod);
        }
    }

    return Result<void>::Success();
}

void MeshDetailsLayout::ApplyPastedSections(uint32 lod, Span<const PastedSection> pasted,
                                            StringView title) noexcept {
    const StringView fields[] = {"sectionInfo", "sourceLods"};
    // 정적 메시는 슬롯도 섹션 정보에 있다.
    const usize count = kind_ == MeshEditorKind::Skeletal ? 2 : 1;
    Edit(Span<const StringView>(fields, count), title,
         MeshVisitor::CreateLambda([&](const MeshView& view) noexcept -> Result<bool> {
             if (!HasSectionLod(view, lod)) {
                 return Result<bool>::Failure(ErrorCode::InvalidArgument);
             }

             bool changed = false;
             for (const PastedSection& one : pasted) {
                 MeshSectionInfo info = one.info;
                 info.materialIndex = ReadSectionInfo(view, lod, one.section).materialIndex;
                 auto written = WriteSectionInfo(view, lod, one.section, info);
                 if (!written) {
                     return written;
                 }

                 changed = changed || written.Value();
                 // 지금 쓰는 슬롯이면 명시 번호로 굳히지 않는다.
                 const SectionState* state = FindSection(lod, one.section);
                 if (one.slot == UnknownSlot || state == nullptr || state->slot == one.slot) {
                     continue;
                 }

                 auto moved =
                     WriteSectionSlot(view, lod, one.section, one.slot, state->defaultSlot);
                 if (!moved) {
                     return moved;
                 }

                 changed = changed || moved.Value();
             }

             return Result<bool>::Success(changed);
         }));
}

void MeshDetailsLayout::CopySection(uint32 lod, uint32 section) noexcept {
    constexpr StringView Action = "copy the section";
    const SectionState* state = FindSection(lod, section);
    if (!started_ || state == nullptr || rowUi_.platform.writeClipboardText == nullptr) {
        Warn(Action, !started_          ? ErrorCode::NotReady
                     : state == nullptr ? ErrorCode::InvalidArgument
                                        : ErrorCode::Unsupported);
        return;
    }

    StringBuilder<> text(allocator_);
    JsonWriter writer(text);
    auto made = WriteSectionJson(writer, *state);
    if (made) {
        made = writer.Finish();
    }

    if (made) {
        made = rowUi_.platform.writeClipboardText(text.View());
    }

    if (!made) {
        Warn(Action, made.Error());
    }
}

void MeshDetailsLayout::CopySections(uint32 lod) noexcept {
    constexpr StringView Action = "copy the sections";
    if (!started_ || SectionCount(lod) == 0 || rowUi_.platform.writeClipboardText == nullptr) {
        Warn(Action, !started_                ? ErrorCode::NotReady
                     : SectionCount(lod) == 0 ? ErrorCode::InvalidArgument
                                              : ErrorCode::Unsupported);
        return;
    }

    StringBuilder<> text(allocator_);
    JsonWriter writer(text);
    auto made = writer.BeginObject();
    for (uint32 section = 0; made && section < SectionCount(lod); ++section) {
        StringBuilder<> key(allocator_);
        made = key.TryAppendFormat("Section_{}", section);
        if (made) {
            made = writer.Key(key.View());
        }

        if (made) {
            made = WriteSectionJson(writer, *FindSection(lod, section));
        }
    }

    if (made) {
        made = writer.EndObject();
    }

    if (made) {
        made = writer.Finish();
    }

    if (made) {
        made = rowUi_.platform.writeClipboardText(text.View());
    }

    if (!made) {
        Warn(Action, made.Error());
    }
}

void MeshDetailsLayout::PasteJson(StringView action,
                                  const Delegate<Result<void>(JsonValue root)>& parse) noexcept {
    if (!started_ || rowUi_.platform.readClipboardText == nullptr) {
        Warn(action, started_ ? ErrorCode::Unsupported : ErrorCode::NotReady);
        return;
    }

    String text(allocator_);
    if (auto read = rowUi_.platform.readClipboardText(text); !read) {
        Warn(action, read.Error());
        return;
    }

    JsonDocument document(allocator_);
    if (!document.Parse(text.View()).Succeeded() || !document.Root().IsObject()) {
        Warn(action, ErrorCode::InvalidArgument);
        return;
    }

    if (auto parsed = parse.Execute(document.Root()); !parsed) {
        Warn(action, parsed.Error());
    }
}

void MeshDetailsLayout::PasteSection(uint32 lod, uint32 section) noexcept {
    PasteJson("paste the section",
              Delegate<Result<void>(JsonValue)>::CreateLambda(
                  [&](JsonValue root) noexcept -> Result<void> {
                      PastedSection pasted{.section = section};
                      if (auto read = ReadPastedSection(root, lod, pasted); !read) {
                          return read;
                      }

                      // 아는 키가 없으면 섹션 값이 아니다(목록·머티리얼 슬롯을 복사한 글).
                      if (!pasted.known) {
                          return Result<void>::Failure(ErrorCode::NotFound);
                      }

                      ApplyPastedSections(lod, Span<const PastedSection>(&pasted, 1),
                                          Title("Persona editor: Pasted section item",
                                                "Staticmesh editor: Pasted section item"));
                      return Result<void>::Success();
                  }));
}

void MeshDetailsLayout::PasteSections(uint32 lod) noexcept {
    PasteJson("paste the sections",
              Delegate<Result<void>(JsonValue)>::CreateLambda(
                  [&](JsonValue root) noexcept -> Result<void> {
                      Array<PastedSection> pasted(allocator_);
                      // 지금 LOD에 없는 섹션 번호는 무시한다(UE와 같다).
                      for (uint32 section = 0; section < SectionCount(lod); ++section) {
                          StringBuilder<> key(allocator_);
                          if (auto made = key.TryAppendFormat("Section_{}", section); !made) {
                              return made;
                          }

                          const JsonValue found = root.Find(key.View());
                          if (!found.IsValid()) {
                              continue;
                          }

                          PastedSection one{.section = section};
                          if (auto read = ReadPastedSection(found, lod, one); !read) {
                              return read;
                          }

                          if (!one.known) {
                              continue;
                          }

                          if (auto added = pasted.TryPushBack(one); !added) {
                              return Result<void>::Failure(added.Error());
                          }
                      }

                      // 맞는 섹션 값이 하나도 없으면 섹션 목록이 아니다.
                      if (pasted.IsEmpty()) {
                          return Result<void>::Failure(ErrorCode::NotFound);
                      }

                      ApplyPastedSections(lod, pasted.View(),
                                          Title("Persona editor: Pasted section list",
                                                "Staticmesh editor: Pasted section list"));
                      return Result<void>::Success();
                  }));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
