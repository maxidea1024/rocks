#include "AssetTypeIcons.h"

namespace rocks::editor {

namespace {

constexpr ui::VectorImageKey Icon(const char* name) noexcept {
    return ui::VectorImageKey::FromPath(name);
}

// 도구 이름 → 아이콘이다(엔진 에셋 클래스 — 색은 견본 Content Browser 형식 색과 같다). 같은
// 아이콘을 쓰는 형식이 여럿일 수 있다(머티리얼 함수는 머티리얼 아이콘).
constexpr AssetTypeIcon AssetTypeIconTable[] = {
    {"Material", Icon("AssetBrowser/Material"), ui::ThemeSlot::AccentGreen},
    {"MaterialInstance", Icon("AssetBrowser/MaterialInstance"), ui::ThemeSlot::AccentGreen},
    {"MaterialFunction", Icon("AssetBrowser/Material"), ui::ThemeSlot::AccentGreen},
    {"MaterialFunctionInstance", Icon("AssetBrowser/Material"), ui::ThemeSlot::AccentGreen},
    {"MaterialAggregate", Icon("AssetBrowser/Material"), ui::ThemeSlot::AccentGreen},
    {"ParameterCollection", Icon("AssetBrowser/DataAsset"), ui::ThemeSlot::AccentGreen},
    {"SubsurfaceProfile", Icon("AssetBrowser/DataAsset"), ui::ThemeSlot::AccentGreen},
    {"Texture2D", Icon("AssetBrowser/Texture"), ui::ThemeSlot::AccentRed},
    {"Texture2DArray", Icon("AssetBrowser/Texture"), ui::ThemeSlot::AccentRed},
    {"VolumeTexture", Icon("AssetBrowser/Texture"), ui::ThemeSlot::AccentRed},
    {"TextureCube", Icon("AssetBrowser/TextureCube"), ui::ThemeSlot::AccentRed},
    {"TextureCubeArray", Icon("AssetBrowser/TextureCube"), ui::ThemeSlot::AccentRed},
    {"StaticMesh", Icon("AssetBrowser/StaticMesh"), ui::ThemeSlot::AccentBlue},
    {"SkeletalMesh", Icon("AssetBrowser/SkeletalMesh"), ui::ThemeSlot::AccentPink},
    {"Skeleton", Icon("AssetBrowser/Skeleton"), ui::ThemeSlot::AccentPink},
    {"AnimationClip", Icon("AssetBrowser/AnimationClip"), ui::ThemeSlot::AccentPink},
    {"LevelAsset", Icon("AssetBrowser/Level"), ui::ThemeSlot::AccentOrange},
    {"PrefabAsset", Icon("AssetBrowser/Prefab"), ui::ThemeSlot::AccentBlue},
    {"SoundClip", Icon("AssetBrowser/Sound"), ui::ThemeSlot::AccentPurple},
    {"SoundGraph", Icon("AssetBrowser/SoundEvent"), ui::ThemeSlot::AccentPurple},
    {"SoundGraphPatch", Icon("AssetBrowser/SoundEvent"), ui::ThemeSlot::AccentPurple},
    {"AttenuationSettings", Icon("AssetBrowser/AttenuationSettings"), ui::ThemeSlot::AccentPurple},
    {"FloatCurveAsset", Icon("AssetBrowser/Curve"), ui::ThemeSlot::AccentYellow},
    {"VectorCurveAsset", Icon("AssetBrowser/Curve"), ui::ThemeSlot::AccentYellow},
    {"ColorCurveAsset", Icon("AssetBrowser/Curve"), ui::ThemeSlot::AccentYellow},
    {"CurveTableAsset", Icon("AssetBrowser/DataTable"), ui::ThemeSlot::AccentYellow},
    {"InputAction", Icon("AssetBrowser/DataAsset"), ui::ThemeSlot::AccentYellow},
    {"InputContext", Icon("AssetBrowser/DataAsset"), ui::ThemeSlot::AccentYellow},
    {"PhysicalMaterial", Icon("AssetBrowser/PhysicsAsset"), ui::ThemeSlot::AccentBlue},
    {"WidgetAsset", Icon("AssetBrowser/WidgetAsset"), ui::ThemeSlot::AccentBlue},
};

} // namespace

const AssetTypeIcon& FindAssetTypeIcon(StringView toolName) noexcept {
    for (const AssetTypeIcon& entry : AssetTypeIconTable) {
        if (entry.toolName == toolName) {
            return entry;
        }
    }

    return UnknownAssetTypeIcon;
}

} // namespace rocks::editor
