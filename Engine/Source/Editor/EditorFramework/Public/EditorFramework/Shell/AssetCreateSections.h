#pragma once

#include <Localization/Loc.h>

// 만들기 메뉴의 머리글이다(Docs/Design/RocksStrata 33.12절 16 — UE
// ECategoryMenuType::Section). 키가 같은 머리글이 한 묶음이라, 다른 모듈도 여기 있는 것을 쓴다.
//
// 사용 예:
//   desc.createSection = Text(asset_create_sections::Other);
namespace rocks::editor::asset_create_sections {

inline constexpr TextLiteral Curve = Loc("AssetKind.Section.Curve", "Curve");
inline constexpr TextLiteral Npc = Loc("AssetKind.Section.Npc", "NPC");
inline constexpr TextLiteral Other = Loc("AssetKind.Section.Other", "Other");
inline constexpr TextLiteral PhysicalMaterial =
    Loc("AssetKind.Section.PhysicalMaterial", "Physical Material");
inline constexpr TextLiteral Profiles = Loc("AssetKind.Section.Profiles", "Profiles");
inline constexpr TextLiteral Touchscreen = Loc("AssetKind.Section.Touchscreen", "Touchscreen");
inline constexpr TextLiteral VirtualTexture =
    Loc("AssetKind.Section.VirtualTexture", "Virtual Texture");
inline constexpr TextLiteral World = Loc("AssetKind.Section.World", "World");

} // namespace rocks::editor::asset_create_sections
