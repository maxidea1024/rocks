#pragma once

#include <Base/Types.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 에셋 종류의 범주다(Docs/Design/RocksStrata/33-AssetKinds.ko.md STD149 — UE EAssetCategoryPaths
// 대응). 종류 하나가 여러 범주에 들 수 있어 bit로 묶는다(AssetKindDesc::categories). Asset Browser
// Filters 메뉴가 범주마다 하위 메뉴를 만든다.
enum class AssetCategory : uint32 {
    Basic = 1u << 0,
    Animation = 1u << 1,
    Material = 1u << 2,
    Texture = 1u << 3,
    Audio = 1u << 4,
    Physics = 1u << 5,
    UI = 1u << 6,
    Input = 1u << 7,
    Gameplay = 1u << 8,
    Foliage = 1u << 9,
    Misc = 1u << 10,
    AI = 1u << 11,
    Data = 1u << 12,
    World = 1u << 13,
    FX = 1u << 14
};

// 범주 수다(AssetCategoryAt의 범위).
inline constexpr uint32 AssetCategoryCount = 15;

// 범주 bit다(AssetKindDesc::categories에 OR로 넣는다).
inline constexpr uint32 AssetCategoryBit(AssetCategory category) noexcept {
    return static_cast<uint32>(category);
}

// 메뉴 순서(Basic 다음은 이름 차례 — UE와 같다)의 index번째 범주다(0 ≤ index < AssetCategoryCount —
// 범위 밖은 Misc).
inline constexpr AssetCategory AssetCategoryAt(uint32 index) noexcept {
    constexpr AssetCategory Order[AssetCategoryCount] = {
        AssetCategory::Basic,    AssetCategory::Animation, AssetCategory::AI,
        AssetCategory::Audio,    AssetCategory::Data,      AssetCategory::Foliage,
        AssetCategory::FX,       AssetCategory::Gameplay,  AssetCategory::Input,
        AssetCategory::Material, AssetCategory::Misc,      AssetCategory::Physics,
        AssetCategory::Texture,  AssetCategory::UI,        AssetCategory::World};
    return index < AssetCategoryCount ? Order[index] : AssetCategory::Misc;
}

// 범주의 표시 이름이다(현지화 키 "AssetCategory.<이름>" — UE 범주 이름과 같은 원문).
ROCKS_EDITORFRAMEWORK_API Text AssetCategoryText(AssetCategory category) noexcept;

} // namespace rocks::editor
