#pragma once

#include <Core/Text/StringView.h>
#include <UiCore/ThemeColors.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui::gallery {

// 견본 Content Browser의 자산 형식이다(Docs/Design/UiToolkit 26.12절 — 이름은 Rocks 용어, UE
// Blueprint는 Prefab). newStem은 Add·Import가 만드는 기본 이름("NewMaterial" — 겹치면 번호)이다.
struct BrowserAssetType {
    StringView name;
    VectorImageKey icon;
    ThemeSlot tint;
    StringView newStem;
};

namespace browser_types {

// 콘텐츠 브라우저 견본의 아이콘은 UiDemo 콘텐츠에 둔다.
inline constexpr BrowserAssetType Folder{"Folder",
                                         VectorImageKey::FromPath("UiDemo/Browser/Folder"),
                                         ThemeSlot::AccentFolder, "NewFolder"};
inline constexpr BrowserAssetType Material{"Material",
                                           VectorImageKey::FromPath("UiDemo/Browser/Material"),
                                           ThemeSlot::AccentGreen, "NewMaterial"};
inline constexpr BrowserAssetType Texture{"Texture",
                                          VectorImageKey::FromPath("UiDemo/Browser/Texture"),
                                          ThemeSlot::AccentRed, "NewTexture"};
inline constexpr BrowserAssetType StaticMesh{"StaticMesh",
                                             VectorImageKey::FromPath("UiDemo/Browser/StaticMesh"),
                                             ThemeSlot::AccentBlue, "NewStaticMesh"};
inline constexpr BrowserAssetType SkeletalMesh{
    "SkeletalMesh", VectorImageKey::FromPath("UiDemo/Browser/SkeletalMesh"), ThemeSlot::AccentPink,
    "NewSkeletalMesh"};
inline constexpr BrowserAssetType Level{"Level", VectorImageKey::FromPath("UiDemo/Browser/Level"),
                                        ThemeSlot::AccentOrange, "NewLevel"};
inline constexpr BrowserAssetType Prefab{"Prefab",
                                         VectorImageKey::FromPath("UiDemo/Browser/Prefab"),
                                         ThemeSlot::AccentBlue, "NewPrefab"};
inline constexpr BrowserAssetType Sound{"Sound", VectorImageKey::FromPath("UiDemo/Browser/Sound"),
                                        ThemeSlot::AccentPurple, "NewSound"};
inline constexpr BrowserAssetType Curve{"Curve", VectorImageKey::FromPath("UiDemo/Browser/Curve"),
                                        ThemeSlot::AccentYellow, "NewCurve"};

inline constexpr BrowserAssetType MaterialInstance{
    "MaterialInstance", VectorImageKey::FromPath("UiDemo/Browser/MaterialInstance"),
    ThemeSlot::AccentGreen, "NewMaterialInstance"};
inline constexpr BrowserAssetType TextureCube{
    "TextureCube", VectorImageKey::FromPath("UiDemo/Browser/TextureCube"), ThemeSlot::AccentRed,
    "NewTextureCube"};
inline constexpr BrowserAssetType RenderTarget{
    "RenderTarget", VectorImageKey::FromPath("UiDemo/Browser/RenderTarget"), ThemeSlot::AccentRed,
    "NewRenderTarget"};
inline constexpr BrowserAssetType Skeleton{"Skeleton",
                                           VectorImageKey::FromPath("UiDemo/Browser/Skeleton"),
                                           ThemeSlot::AccentPink, "NewSkeleton"};
inline constexpr BrowserAssetType AnimationClip{
    "AnimationClip", VectorImageKey::FromPath("UiDemo/Browser/AnimationClip"),
    ThemeSlot::AccentPink, "NewAnimationSequence"};
inline constexpr BrowserAssetType AnimationSlotClip{
    "AnimationSlotClip", VectorImageKey::FromPath("UiDemo/Browser/AnimationSlotClip"),
    ThemeSlot::AccentPink, "NewAnimationMontage"};
inline constexpr BrowserAssetType AnimationBlend{
    "AnimationBlend", VectorImageKey::FromPath("UiDemo/Browser/AnimationBlend"),
    ThemeSlot::AccentPink, "NewBlendSpace"};
inline constexpr BrowserAssetType AnimationGraph{
    "AnimationGraph", VectorImageKey::FromPath("UiDemo/Browser/AnimationGraph"),
    ThemeSlot::AccentPink, "NewAnimationGraph"};
inline constexpr BrowserAssetType PhysicsAsset{
    "PhysicsAsset", VectorImageKey::FromPath("UiDemo/Browser/PhysicsAsset"), ThemeSlot::AccentBlue,
    "NewPhysicsAsset"};
inline constexpr BrowserAssetType Effect{"Effect",
                                         VectorImageKey::FromPath("UiDemo/Browser/Effect"),
                                         ThemeSlot::AccentPurple, "NewParticleSystem"};
inline constexpr BrowserAssetType SoundEvent{"SoundEvent",
                                             VectorImageKey::FromPath("UiDemo/Browser/SoundEvent"),
                                             ThemeSlot::AccentPurple, "NewSoundCue"};
inline constexpr BrowserAssetType AttenuationSettings{
    "AttenuationSettings", VectorImageKey::FromPath("UiDemo/Browser/AttenuationSettings"),
    ThemeSlot::AccentPurple, "NewSoundAttenuation"};
inline constexpr BrowserAssetType Font{"Font", VectorImageKey::FromPath("UiDemo/Browser/Font"),
                                       ThemeSlot::AccentOrange, "NewFont"};
inline constexpr BrowserAssetType DataTable{"DataTable",
                                            VectorImageKey::FromPath("UiDemo/Browser/DataTable"),
                                            ThemeSlot::AccentYellow, "NewDataTable"};
inline constexpr BrowserAssetType DataAsset{"DataAsset",
                                            VectorImageKey::FromPath("UiDemo/Browser/DataAsset"),
                                            ThemeSlot::AccentYellow, "NewDataAsset"};
inline constexpr BrowserAssetType WidgetAsset{
    "WidgetAsset", VectorImageKey::FromPath("UiDemo/Browser/WidgetAsset"), ThemeSlot::AccentBlue,
    "NewUserInterface"};
inline constexpr BrowserAssetType Timeline{"Timeline",
                                           VectorImageKey::FromPath("UiDemo/Browser/Timeline"),
                                           ThemeSlot::AccentOrange, "NewTimeline"};
inline constexpr BrowserAssetType Sequence{"Sequence",
                                           VectorImageKey::FromPath("UiDemo/Browser/Sequence"),
                                           ThemeSlot::AccentOrange, "NewSequence"};
inline constexpr BrowserAssetType Landscape{"Landscape",
                                            VectorImageKey::FromPath("UiDemo/Browser/Landscape"),
                                            ThemeSlot::AccentGreen, "NewLandscape"};
inline constexpr BrowserAssetType PostProcess{
    "PostProcess", VectorImageKey::FromPath("UiDemo/Browser/PostProcess"), ThemeSlot::AccentPurple,
    "NewPostProcess"};

// 필터 메뉴 순서다(형식마다 체크 — 26.12절). 순서가 필터 비트 번호다.
inline constexpr const BrowserAssetType* Filterable[] = {
    &Material,       &Texture,      &StaticMesh,    &SkeletalMesh,      &Level,
    &Prefab,         &Sound,        &Curve,         &MaterialInstance,  &TextureCube,
    &RenderTarget,   &Skeleton,     &AnimationClip, &AnimationSlotClip, &AnimationBlend,
    &AnimationGraph, &PhysicsAsset, &Effect,        &SoundEvent,        &AttenuationSettings,
    &Font,           &DataTable,    &DataAsset,     &WidgetAsset,       &Timeline,
    &Sequence,       &Landscape,    &PostProcess};
inline constexpr usize FilterableCount = sizeof(Filterable) / sizeof(Filterable[0]);
static_assert(FilterableCount <= 32);

// Add 메뉴의 자산 항목이다(26.12절 — New Folder 아래).
inline constexpr const BrowserAssetType* Creatable[] = {&Material, &Texture, &Level, &Prefab};

} // namespace browser_types

} // namespace rocks::ui::gallery
