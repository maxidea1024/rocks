#include <EditorFramework/Shell/AssetCategory.h>

#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral AssetCategoryBasicText = Loc("AssetCategory.Basic", "Basic");
constexpr TextLiteral AssetCategoryAnimationText = Loc("AssetCategory.Animation", "Animation");
constexpr TextLiteral AssetCategoryMaterialText = Loc("AssetCategory.Material", "Material");
constexpr TextLiteral AssetCategoryTextureText = Loc("AssetCategory.Texture", "Texture");
constexpr TextLiteral AssetCategoryAudioText = Loc("AssetCategory.Audio", "Audio");
constexpr TextLiteral AssetCategoryPhysicsText = Loc("AssetCategory.Physics", "Physics");
constexpr TextLiteral AssetCategoryUiText = Loc("AssetCategory.UI", "User Interface");
constexpr TextLiteral AssetCategoryInputText = Loc("AssetCategory.Input", "Input");
constexpr TextLiteral AssetCategoryGameplayText = Loc("AssetCategory.Gameplay", "Gameplay");
constexpr TextLiteral AssetCategoryFoliageText = Loc("AssetCategory.Foliage", "Foliage");
constexpr TextLiteral AssetCategoryAiText = Loc("AssetCategory.AI", "Artificial Intelligence");
constexpr TextLiteral AssetCategoryDataText = Loc("AssetCategory.Data", "Data");
constexpr TextLiteral AssetCategoryWorldText = Loc("AssetCategory.World", "World");
constexpr TextLiteral AssetCategoryFxText = Loc("AssetCategory.FX", "FX");
constexpr TextLiteral AssetCategoryMiscText = Loc("AssetCategory.Misc", "Miscellaneous");

} // namespace

Text AssetCategoryText(AssetCategory category) noexcept {
    switch (category) {
    case AssetCategory::Basic:
        return Text(AssetCategoryBasicText);
    case AssetCategory::Animation:
        return Text(AssetCategoryAnimationText);
    case AssetCategory::Material:
        return Text(AssetCategoryMaterialText);
    case AssetCategory::Texture:
        return Text(AssetCategoryTextureText);
    case AssetCategory::Audio:
        return Text(AssetCategoryAudioText);
    case AssetCategory::Physics:
        return Text(AssetCategoryPhysicsText);
    case AssetCategory::UI:
        return Text(AssetCategoryUiText);
    case AssetCategory::Input:
        return Text(AssetCategoryInputText);
    case AssetCategory::Gameplay:
        return Text(AssetCategoryGameplayText);
    case AssetCategory::Foliage:
        return Text(AssetCategoryFoliageText);
    case AssetCategory::AI:
        return Text(AssetCategoryAiText);
    case AssetCategory::Data:
        return Text(AssetCategoryDataText);
    case AssetCategory::World:
        return Text(AssetCategoryWorldText);
    case AssetCategory::FX:
        return Text(AssetCategoryFxText);
    case AssetCategory::Misc:
        break;
    }

    return Text(AssetCategoryMiscText);
}

} // namespace rocks::editor
