#include "BrowserDetailsSource.h"

#include "BrowserAssetType.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/NumberText.h>
#include <Core/Text/StringBuilder.h>
#include <ToolElements/Colors/ColorPickerButton.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui::gallery {

namespace {

constexpr LogCategory LogDetailsSource{"UiDemo.BrowserDetails"};
// 값 부품 글자 크기다(UE IDetailLayoutBuilder::GetDetailFont — Small 8).
constexpr float DetailsSourceFontSize = SmallFontSize;
// 견본 색 속성의 처음 값이다.
constexpr LinearColor SampleColorValue{0.32f, 0.55f, 0.8f, 1.0f};
// 참조 값의 형식 아이콘 크기·간격이다(UE 자산 선택기 썸네일 — 견본).
constexpr Vec2 ReferenceIconSize{36, 36};
constexpr float ReferenceIconGap = 5.0f;
// 배열 새 원소 글자·원소 수 상한(원소 키 간격 안)이다.
constexpr StringView NewDetailsElement = "None";
constexpr usize MaxDetailsElements = 32;
// 키다: Asset 범주 1·Type 11·Path 12, 형식별 범주(bit 62 | 이름 번호)·안 묶음(bit 61 | 이름 번호),
// 속성(자산 id << 32 | 100 + 번호), 배열 원소(자산 id << 32 | 1000 + 속성 번호 × 64 + 원소 번호).
// 속성·원소 키는 자산마다 다르다(키는 항목의 정체 — 다른 자산의 같은 자리 속성과 펼침을 나누지
// 않는다). 범주·안 묶음은 이름이 같으면 같은 키다(UE 범주 이름 펼침 기억).
constexpr uint64 AssetCategoryKey = 1;
constexpr uint64 TypeKey = 11;
constexpr uint64 PathKey = 12;
constexpr uint64 AssetKeys[] = {TypeKey, PathKey};
constexpr uint64 CategoryKeyFlag = uint64{1} << 62;
constexpr uint64 GroupKeyFlag = uint64{1} << 61;
constexpr uint64 PropertyKeyBase = 100;
constexpr uint64 ElementKeyBase = 1000;
constexpr uint64 ElementKeyStride = 64;
constexpr uint32 ItemKeyShift = 32;
constexpr uint64 LocalKeyMask = NumericLimits<uint32>::Max();
static_assert(MaxDetailsElements <= ElementKeyStride, "Array elements must fit the key stride");
static_assert(ElementKeyBase + BrowserDetailsSource::PropertyCount * ElementKeyStride <
                  LocalKeyMask,
              "Element keys must fit the local key bits");
// 범주 칸(General·둘째·셋째·넷째)과 각 범주·안 묶음이 보이는 속성 구간이다.
constexpr usize GeneralSlot = 0;
constexpr usize SecondSlot = 1;
constexpr usize ThirdSlot = 2;
constexpr usize FourthSlot = 3;
constexpr BrowserPropertyRange GeneralRange{0, 4};
constexpr BrowserPropertyRange SecondRange{4, 8};
constexpr BrowserPropertyRange ThirdRange{8, 12};
constexpr BrowserPropertyRange NestedRange{8, 10};
constexpr BrowserPropertyRange DeeperRange{10, 12};
constexpr BrowserPropertyRange FourthRange{12, 16};
static_assert(FourthRange.last == BrowserDetailsSource::PropertyCount,
              "Ranges must cover every property");
static_assert(GeneralRange.last == BrowserDetailsSource::GeneralPropertyCount,
              "General holds the base properties");
// 표시 글자다.
constexpr StringView AssetCategoryName = "Asset";
constexpr StringView GeneralCategoryName = "General";
constexpr StringView EmptyValueText = "-";
constexpr StringView ColorValueText = "Color";
constexpr StringView TrueValueText = "True";
constexpr StringView FalseValueText = "False";
constexpr StringView NoneValueText = "None";

struct SampleProperty {
    StringView name;
    StringView value;
};

struct SampleProperties {
    SampleProperty fields[BrowserDetailsSource::GeneralPropertyCount];
};

struct AdditionalProperties {
    SampleProperty fields[BrowserDetailsSource::AdditionalPropertyCount];
};

AdditionalProperties AdditionalFor(const BrowserAssetType& type) noexcept {
    namespace t = browser_types;
    if (&type == &t::DataAsset) {
        return {{{"Allow Movement", "True"},
                 {"Ragdoll on Death", "True"},
                 {"Character Death Lifespan", "10.0"},
                 {"Enter Ragdoll Sound", "A_Player_Death_Cue"},
                 {"Collision Enabled", "True"},
                 {"Collision Preset", "CharacterMesh"},
                 {"Object Type", "Pawn"},
                 {"Generate Overlap Events", "True"},
                 {"Possessed Pickups", "2"},
                 {"Can Pick Up Items", "True"},
                 {"Pickup Radius", "150.0"},
                 {"Display Color", "Color"}}};
    }

    if (&type == &t::StaticMesh || &type == &t::SkeletalMesh) {
        return {{{"LOD Group", "None"},
                 {"Minimum LOD", "0"},
                 {"Auto Compute LOD Distance", "True"},
                 {"Support Ray Tracing", "True"},
                 {"Generate Mesh Distance Fields", "True"},
                 {"Distance Field Resolution Scale", "1.0"},
                 {"Cast Shadow", "True"},
                 {"Allow CPU Access", "False"},
                 {"Default Material", "M_Stone"},
                 {"Collision Complexity", "Default"},
                 {"Generate Overlap Events", "True"},
                 {"Navigation Relevant", "True"}}};
    }

    if (&type == &t::Texture || &type == &t::TextureCube || &type == &t::RenderTarget) {
        return {{{"sRGB", "True"},
                 {"Compression Settings", "Default"},
                 {"Maximum Texture Size", "0"},
                 {"Compression Quality", "Default"},
                 {"Mip Gen Settings", "From Texture Group"},
                 {"LOD Bias", "0"},
                 {"Never Stream", "False"},
                 {"Filter", "Default"},
                 {"Brightness", "1.0"},
                 {"Saturation", "1.0"},
                 {"Vibrance", "0.0"},
                 {"Flip Green Channel", "False"}}};
    }

    if (&type == &t::Material || &type == &t::MaterialInstance) {
        return {{{"Material Domain", "Surface"},
                 {"Blend Mode", "Opaque"},
                 {"Shading Model", "Default Lit"},
                 {"Two Sided", "False"},
                 {"Opacity Mask Clip Value", "0.333"},
                 {"Cast Dynamic Shadow", "True"},
                 {"Used with Static Lighting", "True"},
                 {"Dithered LOD Transition", "False"},
                 {"Default Texture", "T_Stone_BaseColor"},
                 {"Tangent Space Normal", "True"},
                 {"Use Material Attributes", "False"},
                 {"Base Color", "Color"}}};
    }

    if (&type == &t::Sound || &type == &t::SoundEvent || &type == &t::AttenuationSettings) {
        return {{{"Volume", "1.0"},
                 {"Pitch", "1.0"},
                 {"Looping", "False"},
                 {"Streaming", "True"},
                 {"Attenuation", "AT_Ambience"},
                 {"Spatialization", "True"},
                 {"Priority", "1.0"},
                 {"Virtualize", "False"}}};
    }

    if (&type == &t::AnimationClip || &type == &t::AnimationSlotClip ||
        &type == &t::AnimationBlend || &type == &t::AnimationGraph) {
        return {{{"Rate Scale", "1.0"},
                 {"Enable Root Motion", "False"},
                 {"Looping", "True"},
                 {"Additive Anim Type", "None"},
                 {"Interpolation", "Linear"},
                 {"Allow Frame Stripping", "True"},
                 {"Preview Mesh", "SK_Hero"},
                 {"Skeleton", "SKEL_Hero"}}};
    }

    if (&type == &t::Skeleton) {
        return {{{"Preview Mesh", "SK_Hero"},
                 {"Bones", "72"},
                 {"Sockets", "4"},
                 {"Retargeting", "Enabled"},
                 {"Virtual Bones", "2"},
                 {"Curves", "8"},
                 {"Blend Profiles", "1"},
                 {"Slot Groups", "2"}}};
    }

    if (&type == &t::PhysicsAsset) {
        return {{{"Preview Mesh", "SK_Hero"},
                 {"Bodies", "18"},
                 {"Constraints", "17"},
                 {"Enable Physics", "True"},
                 {"Solver Iterations", "8"},
                 {"Collision Enabled", "True"},
                 {"Mass Scale", "1.0"},
                 {"Gravity", "True"}}};
    }

    if (&type == &t::Effect) {
        return {{{"Auto Activate", "True"},
                 {"Looping", "True"},
                 {"Warmup Time", "0.0"},
                 {"Max Particles", "1000"},
                 {"Simulation Target", "GPU"},
                 {"Fixed Bounds", "False"},
                 {"Cast Shadow", "False"},
                 {"Scalability", "Default"}}};
    }

    if (&type == &t::PostProcess) {
        return {{{"Bloom Intensity", "0.675"},
                 {"Exposure Compensation", "1.0"},
                 {"Vignette Intensity", "0.4"},
                 {"Motion Blur Amount", "0.5"},
                 {"Ambient Occlusion", "True"},
                 {"Color Grading", "Default"},
                 {"Depth of Field", "False"},
                 {"Blend Weight", "1.0"}}};
    }

    if (&type == &t::Sequence || &type == &t::Timeline || &type == &t::Curve) {
        return {{{"Playback Rate", "1.0"},
                 {"Looping", "False"},
                 {"Auto Play", "False"},
                 {"Frame Rate", "30"},
                 {"Interpolation", "Linear"},
                 {"Start Time", "0.0"},
                 {"End Time", "5.0"},
                 {"Snap to Frames", "True"}}};
    }

    return {};
}

// UiDemo의 예제 속성에만 적용하는 참조 유형이다. 실제 애셋 로더나 에디터 데이터와 연결하지 않는다.
const BrowserAssetType* ReferenceType(StringView name) noexcept {
    namespace t = browser_types;
    if (name == "Skeleton" || name == "Character Skeleton") {
        return &t::Skeleton;
    }

    if (name == "Preview Mesh" || name == "Skeletal Mesh" || name == "Character Mesh") {
        return &t::SkeletalMesh;
    }

    if (name == "Physics Asset") {
        return &t::PhysicsAsset;
    }

    if (name == "Parent" || name == "Material" || name == "Default Material") {
        return &t::Material;
    }

    if (name == "Default Texture") {
        return &t::Texture;
    }

    if (name == "Attenuation") {
        return &t::AttenuationSettings;
    }

    if (name == "Enter Ragdoll Sound") {
        return &t::SoundEvent;
    }

    return name == "Character Identity" ? &t::DataAsset : nullptr;
}

bool IsArrayProperty(StringView name) noexcept {
    return name == "Material Slots" || name == "Possessed Pickups" || name == "Scalar Parameters" ||
           name == "Texture Parameters";
}

StringView ArraySampleValue(StringView name, usize index) noexcept {
    static constexpr StringView materials[] = {"M_Stone", "MI_Stone_Wet", "None"};
    static constexpr StringView pickups[] = {"PF_HealthPickup", "PF_AmmoPickup", "None"};
    static constexpr StringView scalars[] = {"Roughness = 0.5", "Metallic = 0.0", "Opacity = 1.0"};
    static constexpr StringView textures[] = {"T_Stone_BaseColor", "T_Stone_Normal", "None"};
    if (name == "Material Slots") {
        return materials[index];
    }

    if (name == "Possessed Pickups") {
        return pickups[index];
    }

    if (name == "Scalar Parameters") {
        return scalars[index];
    }

    return name == "Texture Parameters" ? textures[index] : StringView("None");
}

Span<const StringView> OptionsFor(StringView name) noexcept {
    static constexpr StringView blend[] = {"Opaque", "Masked", "Translucent", "Additive",
                                           "Modulate"};
    static constexpr StringView domain[] = {"Surface", "Deferred Decal", "Light Function",
                                            "Post Process", "User Interface"};
    static constexpr StringView shading[] = {"Default Lit", "Unlit", "Subsurface", "Clear Coat",
                                             "Two Sided Foliage"};
    static constexpr StringView compression[] = {"Default", "Normalmap", "Masks", "Grayscale",
                                                 "HDR"};
    static constexpr StringView filter[] = {"Default", "Nearest", "Bilinear", "Trilinear"};
    static constexpr StringView interpolation[] = {"Linear", "Step", "Cubic"};
    static constexpr StringView collision[] = {"Default", "Simple And Complex", "Simple As Complex",
                                               "Complex As Simple"};
    static constexpr StringView presets[] = {"CharacterMesh", "BlockAll", "OverlapAll", "Custom"};
    static constexpr StringView objectTypes[] = {"Pawn", "WorldStatic", "WorldDynamic",
                                                 "PhysicsBody"};
    if (name == "Collision Complexity") {
        return collision;
    }

    if (name == "Collision Preset") {
        return presets;
    }

    if (name == "Object Type") {
        return objectTypes;
    }

    if (name == "Blend Mode") {
        return blend;
    }

    if (name == "Material Domain" || name == "Domain") {
        return domain;
    }

    if (name == "Shading Model" || name == "Shading") {
        return shading;
    }

    if (name == "Compression" || name == "Compression Settings") {
        return compression;
    }

    if (name == "Filter") {
        return filter;
    }

    if (name == "Interpolation") {
        return interpolation;
    }

    return {};
}

SampleProperties PropertiesFor(const BrowserAssetType& type) noexcept {
    namespace t = browser_types;
    if (&type == &t::RenderTarget) {
        return {{{"Dimensions", "1024 x 1024"},
                 {"Format", "RGBA16F"},
                 {"Clear Color", "Color"},
                 {"Mipmaps", "Disabled"}}};
    }

    if (&type == &t::TextureCube) {
        return {{{"Face Size", "1024 x 1024"},
                 {"Format", "HDR"},
                 {"Mipmaps", "Enabled"},
                 {"Source", "Cubemap"}}};
    }

    if (&type == &t::SkeletalMesh) {
        return {{{"Skeleton", "SKEL_Hero"},
                 {"LOD Count", "3"},
                 {"Material Slots", "2"},
                 {"Physics Asset", "PA_Hero"}}};
    }

    if (&type == &t::Prefab) {
        return {{{"Objects", "4"}, {"Root", "Scene"}, {"Mobility", "Static"}, {"Overrides", "0"}}};
    }

    if (&type == &t::Skeleton) {
        return {{{"Bones", "72"},
                 {"Sockets", "4"},
                 {"Preview Mesh", "SK_Hero"},
                 {"Retargeting", "Enabled"}}};
    }

    if (&type == &t::AnimationBlend) {
        return {{{"Skeleton", "SKEL_Hero"},
                 {"Horizontal Axis", "Speed"},
                 {"Vertical Axis", "Direction"},
                 {"Samples", "8"}}};
    }

    if (&type == &t::AnimationGraph) {
        return {{{"Skeleton", "SKEL_Hero"},
                 {"Preview Mesh", "SK_Hero"},
                 {"States", "5"},
                 {"Transitions", "8"}}};
    }

    if (&type == &t::MaterialInstance) {
        return {{{"Parent", "M_Stone"},
                 {"Scalar Parameters", "3"},
                 {"Texture Parameters", "2"},
                 {"Overrides", "Enabled"}}};
    }

    if (&type == &t::PostProcess) {
        return {{{"Exposure", "Auto"},
                 {"Bloom", "Enabled"},
                 {"Color Grading", "Default"},
                 {"Vignette", "0.4"}}};
    }

    if (&type == &t::SoundEvent) {
        return {{{"Sound Nodes", "3"},
                 {"Volume", "1.0"},
                 {"Pitch", "1.0"},
                 {"Attenuation", "AT_Ambience"}}};
    }

    if (&type == &t::AttenuationSettings) {
        return {{{"Shape", "Sphere"},
                 {"Inner Radius", "400"},
                 {"Falloff", "3600"},
                 {"Spatialization", "Enabled"}}};
    }

    if (&type == &t::PhysicsAsset) {
        return {{{"Skeletal Mesh", "SK_Hero"},
                 {"Bodies", "18"},
                 {"Constraints", "17"},
                 {"Simulation", "Enabled"}}};
    }

    if (&type == &t::Font) {
        return {{{"Typeface", "Regular"},
                 {"Default Size", "16"},
                 {"Font Cache", "Runtime"},
                 {"Fallback", "Default"}}};
    }

    if (&type == &t::DataTable) {
        return {
            {{"Row Type", "ItemData"}, {"Rows", "24"}, {"Import Format", "CSV"}, {"Version", "1"}}};
    }

    if (&type == &t::DataAsset) {
        return {{{"Character Identity", "DA_CharacterIdentity"},
                 {"Character Mesh", "SK_Hero"},
                 {"Character Skeleton", "SKEL_Hero"},
                 {"Display Name", "Player"}}};
    }

    if (&type == &t::WidgetAsset) {
        return {{{"Root Widget", "Canvas"},
                 {"Widgets", "12"},
                 {"Size", "1920 x 1080"},
                 {"Visibility", "Visible"}}};
    }

    if (&type == &t::Landscape) {
        return {{{"Components", "64"},
                 {"Section Size", "63 x 63"},
                 {"Material", "M_Landscape"},
                 {"Collision", "Enabled"}}};
    }

    if (&type == &t::Texture) {
        return {{{"Dimensions", "2048 x 2048"},
                 {"Format", "RGBA8"},
                 {"Mipmaps", "Enabled"},
                 {"Compression", "Default"}}};
    }

    if (&type == &t::StaticMesh) {
        return {{{"LOD Count", "3"},
                 {"Material Slots", "2"},
                 {"Collision", "Enabled"},
                 {"Bounds", "100 x 100 x 100"}}};
    }

    if (&type == &t::AnimationClip || &type == &t::AnimationSlotClip) {
        return {{{"Skeleton", "SKEL_Hero"},
                 {"Duration", "2.50 s"},
                 {"Frame Rate", "30 fps"},
                 {"Preview Mesh", "SK_Hero"}}};
    }

    if (&type == &t::Material) {
        return {{{"Domain", "Surface"},
                 {"Blend Mode", "Opaque"},
                 {"Shading", "Default Lit"},
                 {"Two Sided", "False"}}};
    }

    if (&type == &t::Sound) {
        return {{{"Duration", "2.50 s"},
                 {"Sample Rate", "48 kHz"},
                 {"Channels", "Stereo"},
                 {"Streaming", "Enabled"}}};
    }

    if (&type == &t::Effect) {
        return {{{"Emitters", "3"},
                 {"Simulation", "GPU"},
                 {"Looping", "True"},
                 {"Preview", "Enabled"}}};
    }

    if (&type == &t::Level) {
        return {{{"World Type", "Game"},
                 {"Streaming", "Enabled"},
                 {"Lighting", "Baked"},
                 {"Bounds", "1000 x 1000"}}};
    }

    if (&type == &t::Sequence || &type == &t::Timeline || &type == &t::Curve) {
        return {{{"Duration", "5.00 s"},
                 {"Frame Rate", "30 fps"},
                 {"Tracks", "3"},
                 {"Interpolation", "Linear"}}};
    }

    if (&type == &t::Folder) {
        return {{{"Kind", "Folder"},
                 {"Location", "Content"},
                 {"Access", "Read / Write"},
                 {"Status", "Ready"}}};
    }

    return {
        {{"Asset Class", type.name}, {"Version", "1"}, {"Status", "Ready"}, {"Source", "UiDemo"}}};
}

// 형식별 범주·안 묶음 이름이다(둘째·셋째·넷째 범주, 셋째 안 묶음 두 단계).
struct CategoryNames {
    StringView second = "Settings";
    StringView third = "Advanced";
    StringView fourth = "Additional Settings";
    StringView nested = "Settings";
    StringView deeper = "Advanced";
};

CategoryNames NamesFor(const BrowserAssetType& type) noexcept {
    namespace t = browser_types;
    if (&type == &t::StaticMesh || &type == &t::SkeletalMesh) {
        return {"Static Mesh Settings", "Rendering", "Materials and Collision", "Distance Fields",
                "Rendering Options"};
    }

    if (&type == &t::Texture || &type == &t::TextureCube || &type == &t::RenderTarget) {
        return {"Compression", "Level of Detail", "Adjustments", "Mipmaps", "Streaming"};
    }

    if (&type == &t::Material || &type == &t::MaterialInstance) {
        return {"Material", "Usage", "Material Properties", "Rendering", "Usage Flags"};
    }

    if (&type == &t::Sound || &type == &t::SoundEvent || &type == &t::AttenuationSettings) {
        return {.second = "Sound", .third = "Attenuation"};
    }

    if (&type == &t::AnimationClip || &type == &t::AnimationSlotClip ||
        &type == &t::AnimationBlend || &type == &t::AnimationGraph) {
        return {.second = "Animation", .third = "Preview"};
    }

    if (&type == &t::DataAsset) {
        return {"Character Base", "Collision", "Gameplay", "Collision Settings",
                "Collision Responses"};
    }

    return {};
}

bool IsTrueText(StringView value) noexcept {
    return value == "True" || value == "Enabled";
}

bool IsBooleanText(StringView value) noexcept {
    return IsTrueText(value) || value == "False" || value == "Disabled";
}

void WarnDetailsSource(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogDetailsSource, "The details panel could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

// names에서 name의 키를 찾거나 새로 정한다(이름이 같으면 같은 키 — UE 범주 이름 펼침 기억).
Result<uint64> RegisterName(Array<StringView>& names, StringView name, uint64 flag) noexcept {
    for (usize i = 0; i < names.Size(); ++i) {
        if (names[i] == name) {
            return Result<uint64>::Success(flag | (static_cast<uint64>(i) + 1));
        }
    }

    if (auto added = names.TryPushBack(name); !added) {
        return Result<uint64>::Failure(added.Error());
    }

    return Result<uint64>::Success(flag | static_cast<uint64>(names.Size()));
}

} // namespace

BrowserDetailsSource::BrowserDetailsSource(Allocator& allocator, SharedPtr<TextShaper> shaper,
                                           Platform platform, ColorThemeStore* colorThemes) noexcept
    : allocator_(allocator), shaper_(Move(shaper)), platform_(platform), colorThemes_(colorThemes),
      type_(allocator), path_(allocator), properties_(allocator), categoryRegistry_(allocator),
      groupRegistry_(allocator) {
}

void BrowserDetailsSource::SetGrid(PropertyGrid* grid) noexcept {
    grid_ = grid;
}

Result<void> BrowserDetailsSource::SetItem(const BrowserItem* item, StringView path) noexcept {
    // 고른 것이 없으면 Asset 범주만 "-"로 보인다(옛 보기와 같다).
    if (auto assigned = path_.TryAssign(item ? path : EmptyValueText); !assigned) {
        return assigned;
    }

    // 같은 자산이면 편집한 값을 그대로 둔다(보기 전환·다시 고름).
    if (item && item_ && item->id == itemId_) {
        item_ = item;
        return Result<void>::Success();
    }

    item_ = item;
    itemId_ = item ? item->id : 0;
    properties_.Clear();
    if (!item) {
        return type_.TryAssign(EmptyValueText);
    }

    if (auto typed = type_.TryAssign(item->type->name); !typed) {
        return typed;
    }

    const CategoryNames names = NamesFor(*item->type);
    const StringView categoryNames[CategoryCount] = {GeneralCategoryName, names.second, names.third,
                                                     names.fourth};
    for (usize c = 0; c < CategoryCount; ++c) {
        auto key = RegisterName(categoryRegistry_, categoryNames[c], CategoryKeyFlag);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        categoryNames_[c] = categoryNames[c];
        categoryKeys_[c] = key.Value();
    }

    const StringView nestedNames[NestedGroupCount] = {names.nested, names.deeper};
    for (usize n = 0; n < NestedGroupCount; ++n) {
        auto key = RegisterName(groupRegistry_, nestedNames[n], GroupKeyFlag);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        nestedNames_[n] = nestedNames[n];
        nestedKeys_[n] = key.Value();
    }

    const SampleProperties fields = PropertiesFor(*item->type);
    const AdditionalProperties additional = AdditionalFor(*item->type);
    for (usize i = 0; i < PropertyCount; ++i) {
        const SampleProperty field = i < GeneralPropertyCount
                                         ? fields.fields[i]
                                         : additional.fields[i - GeneralPropertyCount];
        PropertyState state(allocator_);
        state.name = field.name;
        state.initial = field.value;
        const StringView value = field.value;
        state.options = OptionsFor(field.name);
        if (IsArrayProperty(field.name)) {
            state.kind = ValueKind::Array;
        } else if (ReferenceType(field.name)) {
            state.kind = ValueKind::Reference;
        } else if (value == ColorValueText) {
            state.kind = ValueKind::Color;
        } else if (IsBooleanText(value)) {
            state.kind = ValueKind::Check;
        } else if (!state.options.IsEmpty()) {
            state.kind = ValueKind::Choice;
        } else if (TryParseDouble(value)) {
            state.kind = ValueKind::Number;
        }

        if (auto stored = properties_.TryPushBack(Move(state)); !stored) {
            return stored;
        }

        if (auto reset = ResetProperty(i); !reset) {
            return reset;
        }
    }

    return Result<void>::Success();
}

Result<void> BrowserDetailsSource::ResetProperty(usize index) noexcept {
    PropertyState& state = properties_[index];
    const StringView value = state.initial;
    state.check = IsTrueText(value);
    state.color = SampleColorValue;
    state.choice = 0;
    for (usize option = 0; option < state.options.Size(); ++option) {
        if (state.options[option] == value) {
            state.choice = static_cast<int32>(option);
        }
    }

    if (state.kind == ValueKind::Number) {
        const auto parsed = TryParseDouble(value);
        if (!parsed) {
            return Result<void>::Failure(parsed.Error());
        }

        state.number = parsed.Value();
    }

    state.elements.Clear();
    if (state.kind == ValueKind::Array) {
        const auto count = TryParseUInt32(value);
        if (!count) {
            Log::Error(LogDetailsSource, "The sample array '{Name}' has a bad count '{Value}'",
                       state.name, value);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize element = 0; element < count.Value(); ++element) {
            String text(allocator_);
            if (auto assigned = text.TryAssign(ArraySampleValue(state.name, element)); !assigned) {
                return assigned;
            }

            if (auto stored = state.elements.TryPushBack(Move(text)); !stored) {
                return stored;
            }
        }
    }

    if (auto text = state.text.TryAssign(value); !text) {
        return text;
    }

    return UpdateDisplay(index);
}

Result<void> BrowserDetailsSource::UpdateDisplay(usize index) noexcept {
    PropertyState& state = properties_[index];
    StringView shown = state.text.View();
    StringBuilder<> number(allocator_);
    switch (state.kind) {
    case ValueKind::Number: {
        const bool integer = !state.initial.Contains(".");
        auto written = integer ? number.TryAppendFormat("{}", static_cast<int64>(state.number))
                               : number.TryAppendFormat("{}", state.number);
        if (!written) {
            return written;
        }

        shown = number.View();
        break;
    }
    case ValueKind::Check:
        shown = state.check ? TrueValueText : FalseValueText;
        break;
    case ValueKind::Choice:
        shown = state.options[static_cast<usize>(state.choice)];
        break;
    case ValueKind::Reference:
        shown = state.choice == 0 ? state.initial : NoneValueText;
        break;
    case ValueKind::Color:
    case ValueKind::Array:
        shown = {};
        break;
    case ValueKind::Text:
        break;
    }

    return state.display.TryAssign(shown);
}

bool BrowserDetailsSource::Differs(usize index) const noexcept {
    const PropertyState& state = properties_[index];
    const StringView value = state.initial;
    switch (state.kind) {
    case ValueKind::Text:
        return state.text.View() != value;
    case ValueKind::Check:
        return state.check != IsTrueText(value);
    case ValueKind::Number: {
        const auto parsed = TryParseDouble(value);
        return !parsed || state.number != parsed.Value();
    }
    case ValueKind::Choice:
        return state.options[static_cast<usize>(state.choice)] != value;
    case ValueKind::Reference:
        return state.choice != 0;
    case ValueKind::Color:
        return !(state.color == SampleColorValue);
    case ValueKind::Array: {
        // 원소 수와 원소 글자를 모두 본다(UE 배열 차이 표시).
        const auto count = TryParseUInt32(value);
        if (!count || state.elements.Size() != count.Value()) {
            return true;
        }

        for (usize element = 0; element < state.elements.Size(); ++element) {
            if (state.elements[element].View() != ArraySampleValue(state.name, element)) {
                return true;
            }
        }

        return false;
    }
    }

    return false;
}

uint64 BrowserDetailsSource::ItemPrefix() const noexcept {
    return static_cast<uint64>(itemId_) << ItemKeyShift;
}

bool BrowserDetailsSource::PropertyOf(uint64 key, usize& index) const noexcept {
    const uint64 local = key & LocalKeyMask;
    if ((key & ~LocalKeyMask) != ItemPrefix() || local < PropertyKeyBase ||
        local >= PropertyKeyBase + properties_.Size()) {
        return false;
    }

    index = static_cast<usize>(local - PropertyKeyBase);
    return !properties_[index].name.IsEmpty();
}

bool BrowserDetailsSource::ElementOf(uint64 key, usize& index, usize& element) const noexcept {
    const uint64 local = key & LocalKeyMask;
    if ((key & ~LocalKeyMask) != ItemPrefix() || local < ElementKeyBase) {
        return false;
    }

    index = static_cast<usize>((local - ElementKeyBase) / ElementKeyStride);
    element = static_cast<usize>((local - ElementKeyBase) % ElementKeyStride);
    return index < properties_.Size() && properties_[index].kind == ValueKind::Array &&
           element < properties_[index].elements.Size();
}

BrowserDetailsSource::PropertyState* BrowserDetailsSource::StateFor(uint64 key) noexcept {
    usize index = 0;
    return PropertyOf(key, index) ? &properties_[index] : nullptr;
}

String* BrowserDetailsSource::TextFor(uint64 key) noexcept {
    usize index = 0;
    usize element = 0;
    if (ElementOf(key, index, element)) {
        return &properties_[index].elements[element];
    }

    PropertyState* state = StateFor(key);
    return state && state->kind == ValueKind::Text ? &state->text : nullptr;
}

uint64 BrowserDetailsSource::PropertyKey(StringView name) const noexcept {
    for (usize i = 0; i < properties_.Size(); ++i) {
        if (!name.IsEmpty() && properties_[i].name == name) {
            return ItemPrefix() | (PropertyKeyBase + i);
        }
    }

    return 0;
}

uint64 BrowserDetailsSource::ElementKey(StringView name, usize element) const noexcept {
    const uint64 property = PropertyKey(name);
    return property == 0
               ? 0
               : ItemPrefix() |
                     (ElementKeyBase +
                      ((property & LocalKeyMask) - PropertyKeyBase) * ElementKeyStride + element);
}

StringView BrowserDetailsSource::DisplayText(StringView name) const noexcept {
    usize index = 0;
    return PropertyOf(PropertyKey(name), index) ? properties_[index].display.View() : StringView{};
}

uint64 BrowserDetailsSource::NestedGroupKey(usize nested) const noexcept {
    return item_ && nested < NestedGroupCount ? nestedKeys_[nested] : 0;
}

uint32 BrowserDetailsSource::RootCount() const noexcept {
    return item_ ? static_cast<uint32>(CategoryCount + 1) : 1u;
}

uint64 BrowserDetailsSource::RootKey(uint32 index) const noexcept {
    if (index == 0) {
        return AssetCategoryKey;
    }

    return item_ && index <= CategoryCount ? categoryKeys_[index - 1] : 0;
}

uint32 BrowserDetailsSource::NamedCount(BrowserPropertyRange range) const noexcept {
    uint32 count = 0;
    for (usize i = range.first; i < range.last && i < properties_.Size(); ++i) {
        count += properties_[i].name.IsEmpty() ? 0u : 1u;
    }

    return count;
}

uint64 BrowserDetailsSource::NamedKey(BrowserPropertyRange range, uint32 index) const noexcept {
    uint32 seen = 0;
    for (usize i = range.first; i < range.last && i < properties_.Size(); ++i) {
        if (properties_[i].name.IsEmpty()) {
            continue;
        }

        if (seen++ == index) {
            return ItemPrefix() | (PropertyKeyBase + i);
        }
    }

    return 0;
}

uint32 BrowserDetailsSource::ChildCount(uint64 parent) const noexcept {
    uint32 count = 0;
    while (ChildKey(parent, count) != 0) {
        ++count;
    }

    return count;
}

uint64 BrowserDetailsSource::ChildKey(uint64 parent, uint32 index) const noexcept {
    if (parent == AssetCategoryKey) {
        return index < sizeof(AssetKeys) / sizeof(AssetKeys[0]) ? AssetKeys[index] : 0;
    }

    if (!item_) {
        return 0;
    }

    if (parent == categoryKeys_[GeneralSlot]) {
        return NamedKey(GeneralRange, index);
    }

    if (parent == categoryKeys_[SecondSlot]) {
        return NamedKey(SecondRange, index);
    }

    if (parent == categoryKeys_[ThirdSlot]) {
        // 셋째 범주는 안 묶음 하나(그 안에 속성과 더 안 묶음)다.
        return index == 0 && NamedCount(ThirdRange) > 0 ? nestedKeys_[0] : 0;
    }

    if (parent == nestedKeys_[0]) {
        const uint32 direct = NamedCount(NestedRange);
        if (index < direct) {
            return NamedKey(NestedRange, index);
        }

        return index == direct && NamedCount(DeeperRange) > 0 ? nestedKeys_[1] : 0;
    }

    if (parent == nestedKeys_[1]) {
        return NamedKey(DeeperRange, index);
    }

    if (parent == categoryKeys_[FourthSlot]) {
        return NamedKey(FourthRange, index);
    }

    usize property = 0;
    if (PropertyOf(parent, property) && properties_[property].kind == ValueKind::Array &&
        index < properties_[property].elements.Size()) {
        return ItemPrefix() | (ElementKeyBase + property * ElementKeyStride + index);
    }

    return 0;
}

bool BrowserDetailsSource::Describe(uint64 key, PropertyGridItem& out) const noexcept {
    out = {};
    out.key = key;
    if (key == AssetCategoryKey) {
        out.kind = PropertyGridItemKind::Category;
        out.persistId = AssetCategoryName;
        out.displayName = AssetCategoryName;
        return true;
    }

    if (key == TypeKey || key == PathKey) {
        out.persistId = key == TypeKey ? "Type" : "Path";
        out.displayName = out.persistId;
        out.valueText = key == TypeKey ? type_.View() : path_.View();
        out.readOnly = true;
        return true;
    }

    if (!item_) {
        return false;
    }

    for (usize c = 0; c < CategoryCount; ++c) {
        if (key == categoryKeys_[c]) {
            out.kind = PropertyGridItemKind::Category;
            out.persistId = categoryNames_[c];
            out.displayName = categoryNames_[c];
            return true;
        }
    }

    for (usize n = 0; n < NestedGroupCount; ++n) {
        if (key == nestedKeys_[n]) {
            out.kind = PropertyGridItemKind::Group;
            out.persistId = nestedNames_[n];
            out.displayName = nestedNames_[n];
            return true;
        }
    }

    usize property = 0;
    usize element = 0;
    if (ElementOf(key, property, element)) {
        const PropertyState& state = properties_[property];
        out.kind = PropertyGridItemKind::ArrayElement;
        out.persistId = state.name;
        out.displayName = state.name;
        out.arrayIndex = static_cast<uint32>(element);
        out.valueText = state.elements[element].View();
        return true;
    }

    if (!PropertyOf(key, property)) {
        return false;
    }

    const PropertyState& state = properties_[property];
    out.persistId = state.name;
    out.displayName = state.name;
    out.differsFromDefault = Differs(property);
    // 검색·복사는 지금 값 글자다(숫자·참조 포함).
    out.valueText = state.display.View();
    if (state.kind == ValueKind::Array) {
        out.kind = PropertyGridItemKind::ArrayHeader;
        out.arrayCount = static_cast<uint32>(state.elements.Size());
    }

    return true;
}

void BrowserDetailsSource::ValueChanged() noexcept {
    if (grid_) {
        WarnDetailsSource(grid_->UpdateItemStates(), "update the property rows");
    }
}

void BrowserDetailsSource::StructureChanged() noexcept {
    if (grid_) {
        WarnDetailsSource(grid_->Refresh(), "refresh the properties");
    }
}

void BrowserDetailsSource::EditProperty(uint64 key,
                                        Delegate<void(PropertyState&)>&& apply) noexcept {
    usize index = 0;
    if (!PropertyOf(key, index)) {
        // 행이 늦게 풀리는 사이 다른 자산을 골랐다 — 그 값은 버린다.
        Log::Warning(LogDetailsSource, "The property {Key} is gone; the edit is dropped", key);
        return;
    }

    apply.ExecuteIfBound(properties_[index]);
    WarnDetailsSource(UpdateDisplay(index), "show a property value");
    ValueChanged();
}

Result<SharedPtr<Element>> BrowserDetailsSource::MakeTextValue(uint64 key,
                                                               Allocator& allocator) noexcept {
    String* value = TextFor(key);
    if (!value) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::NotFound);
    }

    auto box = SharedPtr<EditableTextBox>::TryMake(allocator, allocator, shaper_, platform_, false);
    if (!box) {
        return Result<SharedPtr<Element>>::Failure(box.Error());
    }

    if (auto made = box.Value()->Initialize(value->View(), DetailsSourceFontSize); !made) {
        return Result<SharedPtr<Element>>::Failure(made.Error());
    }

    // 콜백은 키로 다시 찾는다(행이 늦게 풀리는 사이 자산·배열이 바뀌어도 옛 자리에 쓰지 않는다).
    BrowserDetailsSource* self = this;
    box.Value()->Editor().SetOnTextChanged(
        Delegate<void(StringView)>::CreateLambda([self, key](StringView text) noexcept {
            String* target = self->TextFor(key);
            if (!target) {
                Log::Warning(LogDetailsSource, "The property {Key} is gone; the text is dropped",
                             key);
                return;
            }

            if (auto assigned = target->TryAssign(text); !assigned) {
                WarnDetailsSource(assigned, "store a text value");
                return;
            }

            usize index = 0;
            if (self->PropertyOf(key, index)) {
                WarnDetailsSource(self->UpdateDisplay(index), "show a property value");
            }

            self->ValueChanged();
        }));
    return Result<SharedPtr<Element>>::Success(box.Value());
}

Result<SharedPtr<Element>> BrowserDetailsSource::MakePropertyValue(usize index,
                                                                   Allocator& allocator) noexcept {
    const PropertyState& state = properties_[index];
    const uint64 key = ItemPrefix() | (PropertyKeyBase + index);
    BrowserDetailsSource* self = this;
    switch (state.kind) {
    case ValueKind::Text:
        return MakeTextValue(key, allocator);
    case ValueKind::Check: {
        auto check = SharedPtr<CheckBox>::TryMake(allocator, allocator);
        if (!check) {
            return Result<SharedPtr<Element>>::Failure(check.Error());
        }

        if (auto set =
                check.Value()->SetState(state.check ? CheckState::Checked : CheckState::Unchecked);
            !set) {
            return Result<SharedPtr<Element>>::Failure(set.Error());
        }

        check.Value()->SetOnChanged(
            Delegate<void(CheckState)>::CreateLambda([self, key](CheckState next) noexcept {
                self->EditProperty(key, Delegate<void(PropertyState&)>::CreateLambda(
                                            [next](PropertyState& target) noexcept {
                                                target.check = next == CheckState::Checked;
                                            }));
            }));
        return Result<SharedPtr<Element>>::Success(check.Value());
    }
    case ValueKind::Number: {
        auto spin = SharedPtr<SpinBox>::TryMake(allocator, allocator, shaper_, platform_);
        if (!spin) {
            return Result<SharedPtr<Element>>::Failure(spin.Error());
        }

        auto made = spin.Value()->Initialize(DetailsSourceFontSize);
        // 처음 값에 소수점이 없으면 정수 칸이다(LOD Count "3" — "3.0"으로 보이지 않게).
        if (made && !state.initial.Contains(".")) {
            made = spin.Value()->SetNumericKind(NumericKind::Int32);
        }

        if (made) {
            made = spin.Value()->SetValue(state.number);
        }

        if (!made) {
            return Result<SharedPtr<Element>>::Failure(made.Error());
        }

        spin.Value()->SetOnChanged(
            Delegate<void(double)>::CreateLambda([self, key](double changed) noexcept {
                self->EditProperty(key, Delegate<void(PropertyState&)>::CreateLambda(
                                            [changed](PropertyState& target) noexcept {
                                                target.number = changed;
                                            }));
            }));
        return Result<SharedPtr<Element>>::Success(spin.Value());
    }
    case ValueKind::Choice:
    case ValueKind::Reference: {
        // 참조는 지금 값과 None 두 선택지다(견본 — 자산 선택기 대신).
        const StringView referenceChoices[] = {state.initial, NoneValueText};
        const Span<const StringView> options = state.kind == ValueKind::Choice
                                                   ? state.options
                                                   : Span<const StringView>(referenceChoices);
        auto combo = SharedPtr<TextComboBox>::TryMake(allocator, allocator, shaper_);
        if (!combo) {
            return Result<SharedPtr<Element>>::Failure(combo.Error());
        }

        auto made = combo.Value()->Initialize(
            {.options = options,
             .selected = state.choice,
             .fontSize = DetailsSourceFontSize,
             .onSelectionChanged = TextComboBox::SelectionHandler::CreateLambda(
                 [self, key](int32 selected, StringView, SelectionCause) noexcept {
                     if (selected >= 0) {
                         self->EditProperty(key, Delegate<void(PropertyState&)>::CreateLambda(
                                                     [selected](PropertyState& target) noexcept {
                                                         target.choice = selected;
                                                     }));
                     }
                 })});
        if (!made) {
            return Result<SharedPtr<Element>>::Failure(made.Error());
        }

        if (state.kind == ValueKind::Choice) {
            return Result<SharedPtr<Element>>::Success(combo.Value());
        }

        // 참조: 형식 아이콘 + 콤보(UE 자산 선택기 썸네일).
        const BrowserAssetType* type = ReferenceType(state.name);
        auto row = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
        auto icon = SharedPtr<Frame>::TryMake(allocator, allocator);
        if (!row || !icon) {
            return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
        }

        icon.Value()->SetDesiredSize(ReferenceIconSize);
        icon.Value()->SetVisibility(Visibility::HitTestInvisible);
        auto built =
            icon.Value()->SetStyleBrush(StyleBrush::Svg(type->icon, ReferenceIconSize, type->tint));
        if (built) {
            built = row.Value()->TryAddSlot(
                icon.Value(), {.after = ReferenceIconGap, .alignment = StackAlignment::Center});
        }

        if (built) {
            built = row.Value()->TryAddSlot(
                combo.Value(), {.rule = StackSizeRule::Fill, .alignment = StackAlignment::Center});
        }

        return built ? Result<SharedPtr<Element>>::Success(row.Value())
                     : Result<SharedPtr<Element>>::Failure(built.Error());
    }
    case ValueKind::Color: {
        auto color =
            SharedPtr<ColorPickerButton>::TryMake(allocator, allocator, shaper_, platform_);
        auto made = color ? color.Value()->Initialize(DetailsSourceFontSize)
                          : Result<void>::Failure(color.Error());
        if (made) {
            made = color.Value()->SetColor(state.color);
        }

        if (!made) {
            return Result<SharedPtr<Element>>::Failure(made.Error());
        }

        color.Value()->SetThemeStore(colorThemes_);
        color.Value()->SetOnColorCommitted(
            Delegate<void(LinearColor)>::CreateLambda([self, key](LinearColor next) noexcept {
                self->EditProperty(
                    key, Delegate<void(PropertyState&)>::CreateLambda(
                             [next](PropertyState& target) noexcept { target.color = next; }));
            }));
        return Result<SharedPtr<Element>>::Success(color.Value());
    }
    case ValueKind::Array:
        // 배열 머리 값 칸은 격자가 만든다(원소 수·더하기·비우기).
        return Result<SharedPtr<Element>>::Success(SharedPtr<Element>{});
    }

    return Result<SharedPtr<Element>>::Failure(ErrorCode::InvalidArgument);
}

Result<SharedPtr<Element>> BrowserDetailsSource::MakeValueElement(const PropertyGridItem& item,
                                                                  Allocator& allocator) noexcept {
    if (item.key == TypeKey || item.key == PathKey) {
        auto label = MakePlainLabel(
            allocator, shaper_, Text::FromValue(item.key == TypeKey ? type_.View() : path_.View()),
            DetailsSourceFontSize);
        if (!label) {
            return Result<SharedPtr<Element>>::Failure(label.Error());
        }

        label.Value()->SetColor(ColorRef::FromTheme(ThemeSlot::Foreground));
        return Result<SharedPtr<Element>>::Success(label.Value());
    }

    usize property = 0;
    usize element = 0;
    if (ElementOf(item.key, property, element)) {
        return MakeTextValue(item.key, allocator);
    }

    if (!PropertyOf(item.key, property)) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::NotFound);
    }

    return MakePropertyValue(property, allocator);
}

void BrowserDetailsSource::OnResetToDefault(uint64 key) noexcept {
    usize property = 0;
    if (!PropertyOf(key, property)) {
        return;
    }

    WarnDetailsSource(ResetProperty(property), "reset a property");
    // 값 칸이 옛 값을 보이므로 다시 만든다(행은 다음 배치에서 다시 묶인다).
    StructureChanged();
}

bool BrowserDetailsSource::CopyText(uint64 key, String& out) const noexcept {
    usize property = 0;
    usize element = 0;
    if (ElementOf(key, property, element)) {
        return static_cast<bool>(out.TryAssign(properties_[property].elements[element].View()));
    }

    if (!PropertyOf(key, property)) {
        return false;
    }

    const PropertyState& state = properties_[property];
    return state.kind != ValueKind::Array && state.kind != ValueKind::Color &&
           static_cast<bool>(out.TryAssign(state.display.View()));
}

bool BrowserDetailsSource::CanCopy(uint64 key) const noexcept {
    String ignored(allocator_);
    return CopyText(key, ignored);
}

bool BrowserDetailsSource::CanPaste(uint64 key) const noexcept {
    return CanCopy(key);
}

void BrowserDetailsSource::OnCopy(uint64 key) noexcept {
    String text(allocator_);
    if (!CopyText(key, text)) {
        Log::Warning(LogDetailsSource, "The property {Key} has no text to copy", key);
        return;
    }

    if (!platform_.writeClipboardText) {
        Log::Warning(LogDetailsSource, "The clipboard is not available to the details panel");
        return;
    }

    WarnDetailsSource(platform_.writeClipboardText(text.View()), "copy a property");
}

void BrowserDetailsSource::OnPaste(uint64 key) noexcept {
    if (!platform_.readClipboardText) {
        Log::Warning(LogDetailsSource, "The clipboard is not available to the details panel");
        return;
    }

    String text(allocator_);
    if (auto read = platform_.readClipboardText(text); !read) {
        WarnDetailsSource(read, "read the clipboard");
        return;
    }

    // 종류에 맞게 읽는다(맞지 않는 글자는 원인을 남기고 바꾸지 않는다).
    const StringView pasted = text.View();
    auto applied = Result<void>::Success();
    usize property = 0;
    usize element = 0;
    if (ElementOf(key, property, element)) {
        applied = properties_[property].elements[element].TryAssign(pasted);
    } else if (PropertyOf(key, property)) {
        PropertyState& state = properties_[property];
        if (state.kind == ValueKind::Text) {
            applied = state.text.TryAssign(pasted);
        } else if (state.kind == ValueKind::Check && IsBooleanText(pasted)) {
            state.check = IsTrueText(pasted);
        } else if (state.kind == ValueKind::Number && TryParseDouble(pasted)) {
            state.number = TryParseDouble(pasted).Value();
        } else if (state.kind == ValueKind::Choice || state.kind == ValueKind::Reference) {
            const Span<const StringView> options = state.options;
            applied = Result<void>::Failure(ErrorCode::InvalidArgument);
            for (usize i = 0; state.kind == ValueKind::Choice && i < options.Size(); ++i) {
                if (options[i] == pasted) {
                    state.choice = static_cast<int32>(i);
                    applied = Result<void>::Success();
                }
            }

            if (state.kind == ValueKind::Reference &&
                (pasted == state.initial || pasted == NoneValueText)) {
                state.choice = pasted == state.initial ? 0 : 1;
                applied = Result<void>::Success();
            }
        } else {
            applied = Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (applied) {
            applied = UpdateDisplay(property);
        }
    } else {
        return;
    }

    if (!applied) {
        Log::Warning(LogDetailsSource, "'{Text}' cannot be pasted into the property {Key}: {Error}",
                     pasted, key, ErrorCodeName(applied.Error()));
        return;
    }

    // 값 칸이 옛 값을 보이므로 다시 만든다.
    StructureChanged();
}

void BrowserDetailsSource::OnArrayAdd(uint64 key) noexcept {
    usize property = 0;
    if (!PropertyOf(key, property) || properties_[property].kind != ValueKind::Array) {
        return;
    }

    Array<String>& elements = properties_[property].elements;
    if (elements.Size() >= MaxDetailsElements) {
        Log::Warning(LogDetailsSource, "Sample arrays hold at most {Count} elements",
                     MaxDetailsElements);
        return;
    }

    String text(allocator_);
    auto added = text.TryAssign(NewDetailsElement);
    if (added) {
        added = elements.TryPushBack(Move(text));
    }

    WarnDetailsSource(added, "add an array element");
}

void BrowserDetailsSource::OnArrayClear(uint64 key) noexcept {
    usize property = 0;
    if (PropertyOf(key, property) && properties_[property].kind == ValueKind::Array) {
        properties_[property].elements.Clear();
    }
}

void BrowserDetailsSource::OnArrayInsert(uint64 key) noexcept {
    usize property = 0;
    usize element = 0;
    if (!ElementOf(key, property, element)) {
        return;
    }

    if (properties_[property].elements.Size() >= MaxDetailsElements) {
        Log::Warning(LogDetailsSource, "Sample arrays hold at most {Count} elements",
                     MaxDetailsElements);
        return;
    }

    String text(allocator_);
    auto inserted = text.TryAssign(NewDetailsElement);
    if (inserted) {
        inserted = properties_[property].elements.TryInsert(Move(text), element);
    }

    WarnDetailsSource(inserted, "insert an array element");
}

void BrowserDetailsSource::OnArrayDelete(uint64 key) noexcept {
    usize property = 0;
    usize element = 0;
    if (ElementOf(key, property, element)) {
        WarnDetailsSource(properties_[property].elements.TryRemoveAt(element),
                          "delete an array element");
    }
}

void BrowserDetailsSource::OnArrayDuplicate(uint64 key) noexcept {
    usize property = 0;
    usize element = 0;
    if (!CanArrayDuplicate(key) || !ElementOf(key, property, element)) {
        return;
    }

    Array<String>& elements = properties_[property].elements;
    String text(allocator_);
    auto duplicated = text.TryAssign(elements[element].View());
    if (duplicated) {
        duplicated = elements.TryInsert(Move(text), element + 1);
    }

    WarnDetailsSource(duplicated, "duplicate an array element");
}

bool BrowserDetailsSource::CanArrayDuplicate(uint64 key) const noexcept {
    usize property = 0;
    usize element = 0;
    return ElementOf(key, property, element) &&
           properties_[property].elements.Size() < MaxDetailsElements;
}

bool BrowserDetailsSource::CanArrayInsert(uint64 key) const noexcept {
    return CanArrayDuplicate(key);
}

bool BrowserDetailsSource::InitialExpansion(const PropertyGridItem& item, bool advanced,
                                            bool defaultExpanded) const noexcept {
    if (!advanced && (item.kind == PropertyGridItemKind::Group ||
                      item.kind == PropertyGridItemKind::ArrayHeader)) {
        return true;
    }

    return defaultExpanded;
}

} // namespace rocks::ui::gallery
