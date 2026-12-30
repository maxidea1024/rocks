#pragma once

#include <Core/Text/StringView.h>

namespace rocks::editor {

// 형식별 에셋 문맥 메뉴 이름이다(Docs/Design/RocksStrata/33-AssetKinds.ko.md STD152·33.11절 —
// UE "ContentBrowser.AssetContextMenu.<클래스>"). 종류 등록부가 종류마다 "<접두><도구 이름>"을
// 등록하고 부모는 조상 종류 메뉴, 사슬 끝은 기본 메뉴다. Asset Browser가 기본 메뉴를 등록한다.
// 형식 모듈은 자기 종류 메뉴에 묶음·항목을 더한다(파생 종류가 물려받는다).
//
// 사용 예(형식 모듈 — 텍스처 항목):
//   (void)menus.AddEntry(owner, "AssetBrowser.AssetContextMenu.Texture", "TextureActions", {...});
inline constexpr StringView AssetContextMenuPrefix = "AssetBrowser.AssetContextMenu.";
inline constexpr StringView AssetContextMenuBase = "AssetBrowser.ItemContextMenu";

} // namespace rocks::editor
