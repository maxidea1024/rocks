#pragma once

#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <TerrainEditor/Tools/TerrainNewLayerSettings.h>

namespace rocks {

// New 도구의 칠 layer 하나를 바꿀 값이다(TerrainToolDocument::SetNewLayers). 글은 빌린다.
//
// 사용 예:
//   TerrainNewLayerValues values = TerrainNewLayerValues::Of(settings.FindNewLayer("Grass"));
//   values.layerInfo = grass;
//   const TerrainNewLayerChange change{.layer = "Grass", .values = values};
//   (void)document.SetNewLayers(Span<const TerrainNewLayerChange>(&change, 1), "Set Layer Info");
struct TerrainNewLayerValues {
    // layer의 지금 값이다. null이면 기본값이다.
    static TerrainNewLayerValues Of(const TerrainNewLayerSettings* layer) noexcept {
        return layer != nullptr ? TerrainNewLayerValues{.layerInfo = layer->layerInfo.asset,
                                                        .file = layer->file.View()}
                                : TerrainNewLayerValues{};
    }

    // 도구 문서에 담지 않는 값인지다.
    bool IsDefault() const noexcept {
        return layerInfo.IsNull() && file.IsEmpty();
    }

    friend bool operator==(const TerrainNewLayerValues& left,
                           const TerrainNewLayerValues& right) noexcept {
        return left.layerInfo == right.layerInfo && left.file == right.file;
    }

    AssetId layerInfo = {};
    StringView file = {};
};

} // namespace rocks
