#pragma once

#include <AssetBrowser/AssetBrowserUserSettings.h>

// 자산 보기 칸 수치다(Docs/Design/RocksStrata 22.5절 ST8a4 1·52.4절 11 — UE SAssetView). Asset
// Browser 보기와 에셋 선택기가 같이 쓴다.
namespace rocks::editor {

inline constexpr float AssetBrowserListRowHeight = 22.0f;

// 타일 칸에서 카드까지의 여백이다(UE SAssetTileItem — 칸 여백 (1, 1, 0, 1)과 그림자 자리 (3, 3, 4,
// 4)). 카드의 너비는 썸네일의 한 변이다.
inline constexpr float AssetTileCardInset = 4.0f;
inline constexpr float AssetTileCardInsetBottom = 5.0f;
// 카드 아래의 이름 칸이다(UE GetTileViewTypeNameHeight 67, 안쪽 여백 (4, 6, 4, 4)). 이름은
// 위에서부터 여러 줄이고 형식(높이 14)은 아래에 붙는다.
inline constexpr float AssetTileCaptionHeight = 67.0f;
inline constexpr float AssetTileCaptionPadding = 4.0f;
inline constexpr float AssetTileCaptionTop = 6.0f;
inline constexpr float AssetTileTypeHeight = 14.0f;
inline constexpr float AssetTileNameHeight =
    AssetTileCaptionHeight - AssetTileCaptionTop - AssetTileTypeHeight - AssetTileCaptionPadding;

// 크기 단계 하나의 타일 수치다.
struct AssetTileMetrics {
    // 썸네일 칸의 한 변이다(UE SAssetView::UpdateThumbnailSizeValue의 단계 값).
    float thumbnail = 0.0f;
    // 종류 그림의 한 변이다(썸네일의 3분의 2).
    float icon = 0.0f;
    // 이름과 형식 글이 있는지다.
    bool hasCaption = true;

    constexpr float Width() const noexcept {
        return thumbnail + 2 * AssetTileCardInset;
    }

    constexpr float Height() const noexcept {
        return AssetTileCardInset + thumbnail + (hasCaption ? AssetTileCaptionHeight : 0.0f) +
               AssetTileCardInsetBottom;
    }
};

constexpr AssetTileMetrics AssetTileMetricsOf(AssetThumbnailSize size) noexcept {
    switch (size) {
    case AssetThumbnailSize::Tiny:
        return {.thumbnail = 64.0f, .icon = 43.0f, .hasCaption = false};
    case AssetThumbnailSize::Small:
        return {.thumbnail = 80.0f, .icon = 53.0f};
    case AssetThumbnailSize::Medium:
        return {.thumbnail = 96.0f, .icon = 64.0f};
    case AssetThumbnailSize::Large:
        return {.thumbnail = 112.0f, .icon = 75.0f};
    case AssetThumbnailSize::XLarge:
        return {.thumbnail = 128.0f, .icon = 85.0f};
    case AssetThumbnailSize::Huge:
        break;
    }

    return {.thumbnail = 136.0f, .icon = 91.0f};
}

// size에서 steps 단계 옮긴 크기다(양수면 크게, 양 끝에서 멈춘다).
constexpr AssetThumbnailSize StepThumbnailSize(AssetThumbnailSize size, int32 steps) noexcept {
    const int32 largest = static_cast<int32>(AssetThumbnailSize::Huge);
    const int32 moved = static_cast<int32>(size) + steps;
    return static_cast<AssetThumbnailSize>(moved < 0 ? 0 : moved > largest ? largest : moved);
}

} // namespace rocks::editor
