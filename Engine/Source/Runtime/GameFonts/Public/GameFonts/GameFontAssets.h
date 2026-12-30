#pragma once

#include <Object/AssetId.h>

namespace rocks::ui {

// GameFontService가 읽을 에셋이다(Docs/Design/Font 15.6절). 빈 id는 엔진의 고정 에셋이다
// (EngineFontAssets.h). 게임은 defaultFont만 채운다.
//
// 사용 예:
//   const auto* settings = FindEngineFontSettings(engine.Settings());
//   auto loaded = fonts.Load(renderer, assets, {.defaultFont = DefaultGameFont(settings, assets)});
struct GameFontAssets {
    // 글꼴을 고르지 않은 글자의 글꼴이다. 비면 engineFont다.
    AssetId defaultFont{};
    // 다른 글꼴을 쓸 수 없을 때의 글꼴이다. 비면 EngineFontId다.
    AssetId engineFont{};
    // 텍스트 라이브러리의 자료(TextLibraryData)다. 비면 TextLibraryDataId다.
    AssetId textLibraryData{};
};

} // namespace rocks::ui
