#pragma once

#include <Core/Text/StringView.h>
#include <TerrainEditor/Tools/TerrainLayerFileSettings.h>

namespace rocks {

// 칠 layer 하나의 파일 설정을 바꿀 값이다(TerrainToolDocument::SetLayerFile). 글은 빌린다.
//
// 사용 예:
//   TerrainLayerFileValues values = TerrainLayerFileValues::Of(settings.FindLayerFile("Grass"));
//   values.isSelected = true;
//   (void)document.SetLayerFile("Grass", values, "Select Layer File");
struct TerrainLayerFileValues {
    // file의 지금 값이다. null이면 기본값이다.
    static TerrainLayerFileValues Of(const TerrainLayerFileSettings* file) noexcept {
        return file != nullptr ? TerrainLayerFileValues{.isSelected = file->isSelected,
                                                        .importFile = file->importFile.View(),
                                                        .exportFile = file->exportFile.View()}
                               : TerrainLayerFileValues{};
    }

    // 도구 문서에 담지 않는 값인지다.
    bool IsDefault() const noexcept {
        return *this == TerrainLayerFileValues{};
    }

    friend bool operator==(const TerrainLayerFileValues& left,
                           const TerrainLayerFileValues& right) noexcept {
        return left.isSelected == right.isSelected && left.importFile == right.importFile &&
               left.exportFile == right.exportFile;
    }

    bool isSelected = false;
    StringView importFile = {};
    StringView exportFile = {};
};

} // namespace rocks
