#include "BrowserDetails.h"

#include "../SampleNames.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/NumberText.h>
#include <Core/Text/StringBuilder.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Colors/ColorPickerButton.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/ExpandableArea.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Scrolling/ScrollView.h>

namespace rocks::ui::gallery {

namespace {

constexpr LogCategory LogDetails{"UiDemo.BrowserDetails"};
constexpr float DetailsNameColumnFraction = 0.46f;
constexpr float DetailsGridThickness = 1.0f;
// 속성 줄 안 작은 아이콘(되돌리기·배열 펼침·추가·비우기)의 크기다.
constexpr Vec2 DetailsIconSize{12, 12};
// 견본 색 속성의 처음 값이다.
constexpr LinearColor SampleColorValue{0.32f, 0.55f, 0.8f, 1.0f};

// 실패한 결과를 원인과 함께 경고한다(버리지 않는다 — 조용한 실패 금지).
void WarnDetails(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogDetails, "The details panel could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

// 배열 머리의 펼침 화살표를 펼침(아래)·접힘(오른쪽) 모양으로 둔다(UE SDetailExpanderArrow —
// TreeArrow caret).
Result<void> SetArrayArrow(Frame& arrow, bool expanded) noexcept {
    return arrow.SetStyleBrush(StyleBrush::Svg(expanded ? icons::CaretDown : icons::CaretRight,
                                               DetailsIconSize, ThemeSlot::Foreground));
}

// 언리얼 DetailsView.GridLine과 같은 테마 색으로 행과 이름/값 열을 구분한다.
Result<SharedPtr<Element>> MakePropertyRow(Allocator& allocator, const SharedPtr<Element>& name,
                                           const SharedPtr<Element>& value) noexcept {
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    auto container = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    auto columnLine = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto rowLine = SharedPtr<Frame>::TryMake(allocator, allocator);
    if (const ErrorCode error = FirstError(row, container, columnLine, rowLine);
        error != ErrorCode::None) {
        return Result<SharedPtr<Element>>::Failure(error);
    }

    columnLine.Value()->SetDesiredSize({DetailsGridThickness, 0});
    rowLine.Value()->SetDesiredSize({0, DetailsGridThickness});
    auto ready = columnLine.Value()->SetStyleBrush(StyleBrush::Color(ThemeSlot::Recessed));
    if (ready) {
        ready = rowLine.Value()->SetStyleBrush(StyleBrush::Color(ThemeSlot::Recessed));
    }

    if (ready) {
        ready = row.Value()->TryAddSlot(name, {.rule = StackSizeRule::Fill,
                                               .weight = DetailsNameColumnFraction,
                                               .before = 10,
                                               .after = 6,
                                               .crossBefore = 2,
                                               .crossAfter = 2,
                                               .alignment = StackAlignment::Center});
    }

    if (ready) {
        ready = row.Value()->TryAddSlot(columnLine.Value(), {});
    }

    if (ready) {
        ready = row.Value()->TryAddSlot(value, {.rule = StackSizeRule::Fill,
                                                .weight = 1.0f - DetailsNameColumnFraction,
                                                .before = 6,
                                                .after = 8,
                                                .crossBefore = 2,
                                                .crossAfter = 2,
                                                .alignment = StackAlignment::Center});
    }

    if (ready) {
        ready = container.Value()->TryAddSlot(row.Value(), {});
    }

    if (ready) {
        ready = container.Value()->TryAddSlot(rowLine.Value(), {});
    }

    if (!ready) {
        return Result<SharedPtr<Element>>::Failure(ready.Error());
    }

    return Result<SharedPtr<Element>>::Success(container.Value());
}

struct SampleProperty {
    StringView name;
    StringView value;
};

struct SampleProperties {
    SampleProperty fields[4];
};

struct AdditionalProperties {
    SampleProperty fields[12];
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

} // namespace

BrowserDetails::BrowserDetails(Allocator& allocator, GalleryContext& context,
                               SharedPtr<TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), context_(context), shaper_(Move(shaper)) {
}

Result<void> BrowserDetails::AddProperty(StringView name, SharedPtr<TextLabel>& value) noexcept {
    auto label = MakeText(context_, name, NormalFont, ColorRef::FromTheme(ThemeSlot::White25));
    auto text = MakeText(context_, "", NormalFont);
    if (const ErrorCode failed = FirstError(label, text); failed != ErrorCode::None) {
        return Result<void>::Failure(failed);
    }

    label.Value()->SetClipToBounds(true);
    text.Value()->SetClipToBounds(true);
    auto row = MakePropertyRow(allocator_, label.Value(), text.Value());
    if (!row) {
        return Result<void>::Failure(row.Error());
    }

    auto added = stack_->TryAddSlot(row.Value(), {});
    if (added) {
        value = text.Value();
    }

    return added;
}

Result<void> BrowserDetails::Initialize() noexcept {
    const Platform clipboard{.readClipboardText = &platform::ReadClipboardText,
                             .writeClipboardText = &platform::WriteClipboardText};
    auto stack = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto title = MakeText(context_, "No selection", NormalBoldFont);
    auto identity = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto assetBar = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto propertyStack = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto scroll = SharedPtr<ScrollView>::TryMake(allocator_, allocator_);
    auto search = SharedPtr<SearchBox>::TryMake(allocator_, allocator_, shaper_, clipboard);
    auto asset =
        MakeText(context_, "ASSET", SmallBoldFont, ColorRef::FromTheme(ThemeSlot::White25));
    if (const ErrorCode failed = FirstError(stack, title, asset, identity, icon, assetBar,
                                            propertyStack, scroll, search);
        failed != ErrorCode::None) {
        return Result<void>::Failure(failed);
    }

    stack_ = stack.Value();
    title_ = title.Value();
    title_->SetClipToBounds(true);
    icon_ = icon.Value();
    icon_->SetDesiredSize({32, 32});
    auto ready =
        identity.Value()->TryAddSlot(icon_, {.after = 8, .alignment = StackAlignment::Center});
    if (ready) {
        ready = identity.Value()->TryAddSlot(title_, Fill(1));
    }

    if (ready) {
        ready = assetBar.Value()->TryAddChild(asset.Value());
    }

    if (ready) {
        ready = assetBar.Value()->SetStyleBrush(StyleBrush::Color(ThemeSlot::Header));
    }

    if (ready) {
        ready = assetBar.Value()->SetPadding({10, 6, 8, 6});
    }

    if (ready) {
        ready = stack_->TryAddSlot(identity.Value(), {.before = 8, .after = 12, .crossBefore = 10});
    }

    if (ready) {
        ready =
            search.Value()->Initialize({.hint = "Search",
                                        .fontSize = NormalFontSize,
                                        .onTextChanged = Delegate<void(StringView)>::CreateLambda(
                                            [this](StringView query) noexcept { Filter(query); })});
    }

    if (ready) {
        search_ = search.Value();
        ready = stack_->TryAddSlot(search_,
                                   {.before = 4, .after = 6, .crossBefore = 6, .crossAfter = 6});
    }

    if (ready) {
        ready = stack_->TryAddSlot(assetBar.Value(), {.before = 4, .after = 4});
    }

    if (ready) {
        ready = AddProperty("Type", type_);
    }

    if (ready) {
        ready = AddProperty("Path", path_);
    }

    SharedPtr<VerticalStack> propertyBody;
    for (usize i = 0; ready && i < PropertyCount; ++i) {
        if (i % 4 == 0) {
            auto body = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
            auto area = SharedPtr<ExpandableArea>::TryMake(allocator_, allocator_, shaper_);
            if (const ErrorCode failed = FirstError(body, area); failed != ErrorCode::None) {
                return Result<void>::Failure(failed);
            }

            propertyBody = body.Value();
            const StringView titles[] = {"General", "Settings", "Advanced", "More"};
            auto heading = MakeText(context_, titles[i / 4], SmallBoldFont);
            if (!heading) {
                return Result<void>::Failure(heading.Error());
            }

            categories_[i / 4] = heading.Value();
            categoryAreas_[i / 4] = area.Value();
            ready = area.Value()->Initialize({.header = heading.Value(),
                                              .body = propertyBody,
                                              .initiallyCollapsed = false,
                                              .animate = false,
                                              .border = StyleBrush::Color(ThemeSlot::Header),
                                              .bodyBrush = StyleBrush::Color(ThemeSlot::Panel)});
            if (ready) {
                ready = propertyStack.Value()->TryAddSlot(area.Value(), {.before = 2});
            }
        }

        // 세 번째 카테고리에서 두 단계의 접이식 하위 섹션을 보여준다.
        if (ready && (i == 8 || i == 10)) {
            auto body = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
            auto area = SharedPtr<ExpandableArea>::TryMake(allocator_, allocator_, shaper_);
            auto title = MakeText(context_, i == 8 ? "Settings" : "Advanced", SmallFont);
            if (const ErrorCode failed = FirstError(body, area, title); failed != ErrorCode::None) {
                return Result<void>::Failure(failed);
            }

            const usize nested = i == 8 ? 0 : 1;
            nestedTitles_[nested] = title.Value();
            nestedAreas_[nested] = area.Value();
            ready = area.Value()->Initialize({.header = title.Value(),
                                              .body = body.Value(),
                                              .initiallyCollapsed = false,
                                              .animate = false,
                                              .border = StyleBrush::Color(ThemeSlot::Panel),
                                              .bodyBrush = StyleBrush::Color(ThemeSlot::Panel)});
            if (ready) {
                ready = propertyBody->TryAddSlot(area.Value(), {.crossBefore = 10});
            }

            propertyBody = body.Value();
        }

        if (!ready) {
            break;
        }

        auto name = MakeText(context_, "", NormalFont, ColorRef::FromTheme(ThemeSlot::White25));
        auto value =
            SharedPtr<EditableTextBox>::TryMake(allocator_, allocator_, shaper_, clipboard, false);
        auto check = SharedPtr<CheckBox>::TryMake(allocator_, allocator_);
        auto spin = SharedPtr<SpinBox>::TryMake(allocator_, allocator_, shaper_, clipboard);
        auto combo = SharedPtr<TextComboBox>::TryMake(allocator_, allocator_, shaper_);
        auto valueSlot = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
        auto reset = SharedPtr<Button>::TryMake(allocator_, allocator_);
        auto resetIcon = SharedPtr<Frame>::TryMake(allocator_, allocator_);
        auto reference = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
        auto referenceIcon = SharedPtr<Frame>::TryMake(allocator_, allocator_);
        auto referenceCombo = SharedPtr<TextComboBox>::TryMake(allocator_, allocator_, shaper_);
        auto color =
            SharedPtr<ColorPickerButton>::TryMake(allocator_, allocator_, shaper_, clipboard);
        auto array = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
        auto arrayBody = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
        auto arrayHeader = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
        auto arrayCount =
            MakeText(context_, "0 elements", SmallFont, ColorRef::FromTheme(ThemeSlot::White25));
        auto arrayArrow = SharedPtr<Frame>::TryMake(allocator_, allocator_);
        auto toggle = SharedPtr<Button>::TryMake(allocator_, allocator_);
        auto add = SharedPtr<Button>::TryMake(allocator_, allocator_);
        auto addIcon = SharedPtr<Frame>::TryMake(allocator_, allocator_);
        auto remove = SharedPtr<Button>::TryMake(allocator_, allocator_);
        auto removeIcon = SharedPtr<Frame>::TryMake(allocator_, allocator_);
        if (const ErrorCode failed =
                FirstError(name, value, check, spin, combo, valueSlot, reset, resetIcon, reference,
                           referenceIcon, referenceCombo, color, array, arrayBody, arrayHeader,
                           arrayCount, arrayArrow, toggle, add, addIcon, remove, removeIcon);
            failed != ErrorCode::None) {
            return Result<void>::Failure(failed);
        }

        resetIcon.Value()->SetDesiredSize(DetailsIconSize);
        ready = resetIcon.Value()->SetStyleBrush(
            StyleBrush::Svg(icons::ResetToDefault, DetailsIconSize, ThemeSlot::Foreground));
        if (ready) {
            ready = reset.Value()->Construct({.content = resetIcon.Value(),
                                              .style = SimpleButtonStyle(),
                                              .horizontalAlignment = StackAlignment::Center,
                                              .verticalAlignment = StackAlignment::Center});
        }

        if (!ready) {
            return ready;
        }

        removeIcon.Value()->SetDesiredSize(DetailsIconSize);
        ready = removeIcon.Value()->SetStyleBrush(
            StyleBrush::Svg(icons::Delete, DetailsIconSize, ThemeSlot::Foreground));
        if (ready) {
            ready = remove.Value()->Construct({.content = removeIcon.Value(),
                                               .style = SimpleButtonStyle(),
                                               .horizontalAlignment = StackAlignment::Center,
                                               .verticalAlignment = StackAlignment::Center});
        }

        addIcon.Value()->SetDesiredSize(DetailsIconSize);
        if (ready) {
            ready = addIcon.Value()->SetStyleBrush(
                StyleBrush::Svg(icons::Plus, DetailsIconSize, ThemeSlot::Foreground));
        }

        if (ready) {
            ready = add.Value()->Construct({.content = addIcon.Value(),
                                            .style = SimpleButtonStyle(),
                                            .horizontalAlignment = StackAlignment::Center,
                                            .verticalAlignment = StackAlignment::Center});
        }

        arrayArrow.Value()->SetDesiredSize(DetailsIconSize);
        if (ready) {
            ready = SetArrayArrow(*arrayArrow.Value(), true);
        }

        // 버튼 안 아이콘은 누름을 버튼에 넘긴다.
        resetIcon.Value()->SetVisibility(Visibility::HitTestInvisible);
        removeIcon.Value()->SetVisibility(Visibility::HitTestInvisible);
        addIcon.Value()->SetVisibility(Visibility::HitTestInvisible);
        arrayArrow.Value()->SetVisibility(Visibility::HitTestInvisible);

        if (!ready) {
            return ready;
        }

        names_[i] = name.Value();
        values_[i] = value.Value();
        checks_[i] = check.Value();
        spins_[i] = spin.Value();
        combos_[i] = combo.Value();
        references_[i] = reference.Value();
        referenceIcons_[i] = referenceIcon.Value();
        referenceCombos_[i] = referenceCombo.Value();
        colors_[i] = color.Value();
        arrays_[i] = array.Value();
        arrayBodies_[i] = arrayBody.Value();
        arrayCounts_[i] = arrayCount.Value();
        arrayArrows_[i] = arrayArrow.Value();
        arrayToggles_[i] = toggle.Value();
        arrayAdds_[i] = add.Value();
        names_[i]->SetClipToBounds(true);
        referenceCombos_[i]->SetClipToBounds(true);
        ready = values_[i]->Initialize("", NormalFontSize);
        if (!ready) {
            return ready;
        }

        ready = spins_[i]->Initialize(NormalFontSize);
        if (ready) {
            constexpr StringView initialOptions[] = {"Default"};
            ready = combos_[i]->Initialize({.options = initialOptions, .selected = 0});
            if (ready) {
                ready = referenceCombos_[i]->Initialize({.options = initialOptions, .selected = 0});
            }
        }

        if (ready) {
            ready = colors_[i]->Initialize(SmallFontSize);
            colors_[i]->SetThemeStore(context_.colorThemes);
        }

        if (!ready) {
            return ready;
        }

        referenceIcon.Value()->SetDesiredSize({36, 36});
        ready = reference.Value()->TryAddSlot(referenceIcon.Value(), {.after = 5});
        if (ready) {
            ready = reference.Value()->TryAddSlot(referenceCombos_[i], Fill(1));
        }

        if (ready) {
            ready = toggle.Value()->Construct(
                {.content = arrayArrow.Value(), .style = SimpleButtonStyle()});
        }

        if (ready) {
            ready = arrayHeader.Value()->TryAddSlot(toggle.Value(), {.after = 3});
        }

        if (ready) {
            ready = arrayHeader.Value()->TryAddSlot(arrayCount.Value(), Fill(1));
        }

        if (ready) {
            ready = arrayHeader.Value()->TryAddSlot(add.Value(), {.before = 2});
        }

        if (ready) {
            ready = arrayHeader.Value()->TryAddSlot(remove.Value(), {.before = 4});
        }

        if (ready) {
            ready = array.Value()->TryAddSlot(arrayHeader.Value(), {});
        }

        for (usize element = 0; ready && element < ArrayElementCapacity; ++element) {
            const StringView labels[] = {"Element 0", "Element 1", "Element 2"};
            auto elementName = MakeText(context_, labels[element], SmallFont,
                                        ColorRef::FromTheme(ThemeSlot::White25));
            auto elementValue = SharedPtr<EditableTextBox>::TryMake(allocator_, allocator_, shaper_,
                                                                    clipboard, false);
            if (const ErrorCode failed = FirstError(elementName, elementValue);
                failed != ErrorCode::None) {
                return Result<void>::Failure(failed);
            }

            ready = elementValue.Value()->Initialize("None", NormalFontSize);
            if (ready) {
                auto elementRow =
                    MakePropertyRow(allocator_, elementName.Value(), elementValue.Value());
                if (!elementRow) {
                    return Result<void>::Failure(elementRow.Error());
                }

                arrayElements_[i][element] = elementRow.Value();
                arrayValues_[i][element] = elementValue.Value();
                ready = arrayBody.Value()->TryAddSlot(elementRow.Value(), {.crossBefore = 12});
            }
        }

        add.Value()->SetOnClicked(Delegate<void()>::CreateLambda([this, i]() noexcept {
            WarnDetails(SetArrayCount(i, arrayCount_[i] < ArrayElementCapacity
                                             ? arrayCount_[i] + 1
                                             : ArrayElementCapacity),
                        "add an array element");
        }));
        remove.Value()->SetOnClicked(Delegate<void()>::CreateLambda(
            [this, i]() noexcept { WarnDetails(SetArrayCount(i, 0), "clear the array"); }));
        toggle.Value()->SetOnClicked(Delegate<void()>::CreateLambda([this, i]() noexcept {
            arrayExpanded_[i] = !arrayExpanded_[i];
            arrayBodies_[i]->SetVisibility(arrayExpanded_[i] ? Visibility::Visible
                                                             : Visibility::Collapsed);
            WarnDetails(SetArrayArrow(*arrayArrows_[i], arrayExpanded_[i]),
                        "change the array arrow");
        }));
        if (ready) {
            ready = valueSlot.Value()->TryAddSlot(values_[i], Fill(1));
        }

        if (ready) {
            ready = valueSlot.Value()->TryAddSlot(checks_[i], {});
        }

        if (ready) {
            ready = valueSlot.Value()->TryAddSlot(spins_[i], Fill(1));
        }

        if (ready) {
            ready = valueSlot.Value()->TryAddSlot(combos_[i], Fill(1));
        }

        if (ready) {
            ready = valueSlot.Value()->TryAddSlot(references_[i], Fill(1));
        }

        if (ready) {
            ready = valueSlot.Value()->TryAddSlot(colors_[i], Fill(1));
        }

        if (ready) {
            ready = valueSlot.Value()->TryAddSlot(arrays_[i], Fill(1));
        }

        if (ready) {
            reset.Value()->SetOnClicked(Delegate<void()>::CreateLambda(
                [this, i]() noexcept { WarnDetails(ResetProperty(i), "reset a property"); }));
            auto resetSize = Sized(context_, reset.Value(), {20, 20});
            if (!resetSize) {
                return Result<void>::Failure(resetSize.Error());
            }

            ready = valueSlot.Value()->TryAddSlot(
                resetSize.Value(), {.before = 2, .alignment = StackAlignment::Center});
        }

        if (ready) {
            auto row = MakePropertyRow(allocator_, names_[i], valueSlot.Value());
            auto container = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
            if (!row || !container) {
                return Result<void>::Failure(FirstError(row, container));
            }

            rows_[i] = container.Value();
            ready = container.Value()->TryAddSlot(row.Value(), {});
            if (ready) {
                ready = container.Value()->TryAddSlot(arrayBody.Value(), {});
            }

            if (ready) {
                ready = propertyBody->TryAddSlot(container.Value(), {});
            }
        }
    }

    if (ready) {
        ready = scroll.Value()->TryAddChild(propertyStack.Value());
    }

    if (ready) {
        ready = stack_->TryAddSlot(scroll.Value(), Fill(1));
    }

    auto actions = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto actionButtons = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    auto actionSpacer = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto actionStatus = MakeText(context_, "", SmallFont, ColorRef::FromTheme(ThemeSlot::White25));
    auto reimport = MakeTextButton(context_, "Reimport", DefaultButtonStyle());
    auto source = MakeTextButton(context_, "Find Source", DefaultButtonStyle());
    if (const ErrorCode failed =
            FirstError(actions, actionButtons, actionSpacer, actionStatus, reimport, source);
        failed != ErrorCode::None) {
        return Result<void>::Failure(failed);
    }

    actions_ = actions.Value();
    actionStatus_ = actionStatus.Value();
    actionStatus_->SetClipToBounds(true);
    reimport.Value()->SetOnClicked(Delegate<void()>::CreateLambda([this]() noexcept {
        WarnDetails(
            context_.text.SetText(*actionStatus_, "Reimport simulated (showcase)", SmallFont),
            "show the reimport status");
    }));
    source.Value()->SetOnClicked(Delegate<void()>::CreateLambda([this]() noexcept {
        WarnDetails(context_.text.SetText(*actionStatus_, "No source file (showcase)", SmallFont),
                    "show the source file status");
    }));
    if (ready) {
        ready = actionSpacer.Value()->SetStyleBrush(StyleBrush::None());
    }

    if (ready) {
        ready = actionButtons.Value()->TryAddSlot(actionSpacer.Value(), Fill(1));
    }

    if (ready) {
        ready = actionButtons.Value()->TryAddSlot(reimport.Value(), {.after = 5});
    }

    if (ready) {
        ready = actionButtons.Value()->TryAddSlot(source.Value(), {});
    }

    if (ready) {
        ready =
            actions.Value()->TryAddSlot(actionStatus.Value(), {.crossBefore = 6, .crossAfter = 6});
    }

    if (ready) {
        ready = actions.Value()->TryAddSlot(
            actionButtons.Value(), {.before = 5, .after = 5, .crossBefore = 6, .crossAfter = 6});
    }

    if (ready) {
        ready = stack_->TryAddSlot(actions.Value(), {});
    }

    if (ready) {
        ready = TryAddChild(stack_);
    }

    if (!ready) {
        return ready;
    }

    return Show(nullptr, {}, 0);
}

Result<void> BrowserDetails::Show(const BrowserItem* item, StringView path, usize count) noexcept {
    auto set = [&](TextLabel& label, StringView text) noexcept {
        return context_.text.SetText(label, text, NormalFont);
    };
    StringBuilder<> title(allocator_);
    if (count > 1) {
        if (auto formatted = title.TryAppendFormat("{} items selected", count); !formatted) {
            return formatted;
        }
    } else if (auto appended = title.TryAppend(item ? item->name.View() : "No selection");
               !appended) {
        return appended;
    }

    auto result = context_.text.SetText(*title_, title.View(), NormalBoldFont);
    actions_->SetVisibility(item && !item->folder ? Visibility::Visible : Visibility::Collapsed);
    if (result) {
        result = context_.text.SetText(*actionStatus_, "", SmallFont);
    }

    icon_->SetVisibility(item ? Visibility::HitTestInvisible : Visibility::Collapsed);
    if (result && item) {
        result =
            icon_->SetStyleBrush(StyleBrush::Svg(item->type->icon, {32, 32}, item->type->tint));
    }

    if (result) {
        result = set(*type_, item ? item->type->name : "-");
    }

    if (result) {
        result = set(*path_, item ? path : "-");
    }

    const SampleProperties fields =
        item ? PropertiesFor(*item->type)
             : SampleProperties{{{"", ""}, {"", ""}, {"", ""}, {"", ""}}};
    const AdditionalProperties additional =
        item ? AdditionalFor(*item->type) : AdditionalProperties{};
    if (item) {
        namespace t = browser_types;
        const BrowserAssetType* type = item->type;
        StringView second = "Settings";
        StringView third = "Advanced";
        StringView fourth = "Additional Settings";
        StringView nested = "Settings";
        StringView deeper = "Advanced";
        if (type == &t::StaticMesh || type == &t::SkeletalMesh) {
            second = "Static Mesh Settings";
            third = "Rendering";
            fourth = "Materials and Collision";
            nested = "Distance Fields";
            deeper = "Rendering Options";
        } else if (type == &t::Texture || type == &t::TextureCube || type == &t::RenderTarget) {
            second = "Compression";
            third = "Level of Detail";
            fourth = "Adjustments";
            nested = "Mipmaps";
            deeper = "Streaming";
        } else if (type == &t::Material || type == &t::MaterialInstance) {
            second = "Material";
            third = "Usage";
            fourth = "Material Properties";
            nested = "Rendering";
            deeper = "Usage Flags";
        } else if (type == &t::Sound || type == &t::SoundEvent || type == &t::AttenuationSettings) {
            second = "Sound";
            third = "Attenuation";
        } else if (type == &t::AnimationClip || type == &t::AnimationSlotClip ||
                   type == &t::AnimationBlend || type == &t::AnimationGraph) {
            second = "Animation";
            third = "Preview";
        } else if (type == &t::DataAsset) {
            second = "Character Base";
            third = "Collision";
            fourth = "Gameplay";
            nested = "Collision Settings";
            deeper = "Collision Responses";
        }

        if (result) {
            result = context_.text.SetText(*categories_[1], second, SmallBoldFont);
        }

        if (result) {
            result = context_.text.SetText(*categories_[2], third, SmallBoldFont);
        }

        if (result) {
            result = context_.text.SetText(*categories_[3], fourth, SmallBoldFont);
        }

        if (result) {
            result = context_.text.SetText(*nestedTitles_[0], nested, SmallFont);
        }

        if (result) {
            result = context_.text.SetText(*nestedTitles_[1], deeper, SmallFont);
        }
    }

    for (usize i = 0; result && i < PropertyCount; ++i) {
        const SampleProperty field = i < 4 ? fields.fields[i] : additional.fields[i - 4];
        propertyNames_[i] = field.name;
        defaultValues_[i] = field.value;
        result = set(*names_[i], field.name);
        if (result) {
            const StringView value = field.value;
            const bool checked = value == "True" || value == "Enabled";
            const bool boolean = checked || value == "False" || value == "Disabled";
            const auto number = TryParseDouble(value);
            const bool numeric = !boolean && number.IsOk();
            const Span<const StringView> options = OptionsFor(field.name);
            const bool enumeration = !options.IsEmpty();
            const BrowserAssetType* referenceType = ReferenceType(field.name);
            const bool array = IsArrayProperty(field.name);
            const bool color = value == "Color";
            values_[i]->SetVisibility(!boolean && !numeric && !enumeration && !referenceType &&
                                              !array && !color
                                          ? Visibility::Visible
                                          : Visibility::Collapsed);
            checks_[i]->SetVisibility(boolean ? Visibility::Visible : Visibility::Collapsed);
            spins_[i]->SetVisibility(numeric && !enumeration && !array ? Visibility::Visible
                                                                       : Visibility::Collapsed);
            combos_[i]->SetVisibility(enumeration ? Visibility::Visible : Visibility::Collapsed);
            references_[i]->SetVisibility(referenceType ? Visibility::Visible
                                                        : Visibility::Collapsed);
            arrays_[i]->SetVisibility(array ? Visibility::Visible : Visibility::Collapsed);
            arrayExpanded_[i] = array;
            arrayBodies_[i]->SetVisibility(array ? Visibility::Visible : Visibility::Collapsed);
            colors_[i]->SetVisibility(color ? Visibility::Visible : Visibility::Collapsed);
            if (referenceType) {
                const StringView choices[] = {value, "None"};
                result = referenceIcons_[i]->SetStyleBrush(
                    StyleBrush::Svg(referenceType->icon, {36, 36}, referenceType->tint));
                if (result) {
                    result = referenceCombos_[i]->SetOptions(choices);
                }

                if (result) {
                    result = referenceCombos_[i]->Select(0);
                }
            } else if (array) {
                const auto count = TryParseUInt32(value);
                result = SetArrayCount(i, count && count.Value() <= ArrayElementCapacity
                                              ? static_cast<usize>(count.Value())
                                              : 0);
                for (usize element = 0; result && element < ArrayElementCapacity; ++element) {
                    result = arrayValues_[i][element]->Editor().SetText(
                        ArraySampleValue(field.name, element));
                }

                if (result) {
                    result = SetArrayArrow(*arrayArrows_[i], true);
                }
            } else if (color) {
                result = colors_[i]->SetColor(SampleColorValue);
            } else if (boolean) {
                result =
                    checks_[i]->SetState(checked ? CheckState::Checked : CheckState::Unchecked);
            } else if (enumeration) {
                result = combos_[i]->SetOptions(options);
                for (usize option = 0; result && option < options.Size(); ++option) {
                    if (options[option] == value) {
                        result = combos_[i]->Select(static_cast<int32>(option));
                        break;
                    }
                }
            } else if (numeric) {
                result = spins_[i]->SetValue(number.Value());
            } else {
                result = values_[i]->Editor().SetText(value);
            }
        }
    }

    Filter(search_ ? search_->GetText() : StringView{});
    return result;
}

void BrowserDetails::Filter(StringView query) noexcept {
    bool categoryVisible[4]{};
    for (usize i = 0; i < PropertyCount; ++i) {
        const bool visible =
            !propertyNames_[i].IsEmpty() && ContainsNameNoCase(propertyNames_[i], query);
        rows_[i]->SetVisibility(visible ? Visibility::Visible : Visibility::Collapsed);
        categoryVisible[i / 4] |= visible;
    }

    nestedAreas_[0]->SetVisibility(categoryVisible[2] ? Visibility::Visible
                                                      : Visibility::Collapsed);
    nestedAreas_[1]->SetVisibility((rows_[10]->GetVisibility() == Visibility::Visible ||
                                    rows_[11]->GetVisibility() == Visibility::Visible)
                                       ? Visibility::Visible
                                       : Visibility::Collapsed);
    for (usize i = 0; i < 4; ++i) {
        categoryAreas_[i]->SetVisibility(categoryVisible[i] ? Visibility::Visible
                                                            : Visibility::Collapsed);
    }
}

Result<void> BrowserDetails::ResetProperty(usize index) noexcept {
    const StringView value = defaultValues_[index];
    if (references_[index]->GetVisibility() == Visibility::Visible) {
        return referenceCombos_[index]->Select(0);
    }

    if (arrays_[index]->GetVisibility() == Visibility::Visible) {
        const auto count = TryParseUInt32(value);
        auto result = SetArrayCount(index, count && count.Value() <= ArrayElementCapacity
                                               ? static_cast<usize>(count.Value())
                                               : 0);
        for (usize element = 0; result && element < ArrayElementCapacity; ++element) {
            result = arrayValues_[index][element]->Editor().SetText(
                ArraySampleValue(propertyNames_[index], element));
        }

        return result;
    }

    if (colors_[index]->GetVisibility() == Visibility::Visible) {
        return colors_[index]->SetColor(SampleColorValue);
    }

    if (checks_[index]->GetVisibility() == Visibility::Visible) {
        return checks_[index]->SetState(
            value == "True" || value == "Enabled" ? CheckState::Checked : CheckState::Unchecked);
    }

    if (spins_[index]->GetVisibility() == Visibility::Visible) {
        const auto number = TryParseDouble(value);
        return number ? spins_[index]->SetValue(number.Value())
                      : Result<void>::Failure(number.Error());
    }

    if (combos_[index]->GetVisibility() == Visibility::Visible) {
        for (usize i = 0; i < combos_[index]->OptionCount(); ++i) {
            if (combos_[index]->OptionAt(i) == value) {
                return combos_[index]->Select(static_cast<int32>(i));
            }
        }
    }

    return values_[index]->Editor().SetText(value);
}

Result<void> BrowserDetails::SetArrayCount(usize index, usize count) noexcept {
    if (index >= PropertyCount || count > 3) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    arrayCount_[index] = count;
    for (usize element = 0; element < ArrayElementCapacity; ++element) {
        arrayElements_[index][element]->SetVisibility(element < count ? Visibility::Visible
                                                                      : Visibility::Collapsed);
    }

    StringBuilder<> label(allocator_);
    auto result = label.TryAppendFormat("{} elements", count);
    if (!result) {
        return result;
    }

    return context_.text.SetText(*arrayCounts_[index], label.View(), SmallFont);
}

Vec2 BrowserDetails::ComputeDesiredSize(float) const noexcept {
    return stack_ ? stack_->GetDesiredSize() : Vec2{};
}

Result<void> BrowserDetails::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return stack_ ? stack_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}))
                  : Result<void>::Success();
}

usize BrowserDetails::ArrayIndex(StringView property) const noexcept {
    for (usize i = 0; i < PropertyCount; ++i) {
        if (propertyNames_[i] == property && arrays_[i] &&
            arrays_[i]->GetVisibility() == Visibility::Visible) {
            return i;
        }
    }

    return PropertyCount;
}

Button* BrowserDetails::ArrayToggle(StringView property) const noexcept {
    const usize index = ArrayIndex(property);
    return index < PropertyCount ? arrayToggles_[index].Get() : nullptr;
}

Button* BrowserDetails::ArrayAddButton(StringView property) const noexcept {
    const usize index = ArrayIndex(property);
    return index < PropertyCount ? arrayAdds_[index].Get() : nullptr;
}

} // namespace rocks::ui::gallery
