// Import/Export 도구에서 체크한 파일들(Docs/Design/Terrain 8.10.6절 TN8e2).
#include "TerrainTransferSelection.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Layers/TerrainNewLayer.h"
#include "TerrainFileLayer.h"

#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>

namespace rocks {

namespace {

// set에서 체크한 layers를 out에 더한다.
Result<void> ReadSelectedLayers(const TerrainToolSettings& settings,
                                Span<const TerrainFileLayer> layers, TerrainLayerFileSet set,
                                bool isExporting, TerrainTransferSelection& out) noexcept {
    for (const TerrainFileLayer& layer : layers) {
        const TerrainLayerFileSettings* file = settings.FindLayerFile(layer.text.View(), set);
        if (file == nullptr || !file->isSelected || layer.layerInfo.IsNull()) {
            continue;
        }

        TerrainTransferSelection::Layer selected;
        selected.name = layer.name;
        selected.layerInfo = layer.layerInfo;
        auto added =
            selected.file.TryAssign((isExporting ? file->exportFile : file->importFile).View());
        if (added) {
            added = out.layers.TryPushBack(Move(selected));
        }

        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ReadSelection(const TerrainToolSettings& settings, Span<const TerrainFileLayer> layers,
                           bool isExporting, TerrainTransferSelection& out) noexcept {
    out.usesHeightmap = settings.usesHeightmapFile;
    out.flipY = settings.flipYAxis;
    out.usesEditLayer = settings.exportEditLayer;
    out.exportsSingleFile = settings.exportSingleFile;
    if (out.usesHeightmap) {
        const String& heightmap =
            isExporting ? settings.heightmapExportFile : settings.heightmapFile;
        if (auto copied = out.heightmapFile.TryAssign(heightmap.View()); !copied) {
            return copied;
        }
    }

    return ReadSelectedLayers(settings, layers, TerrainLayerFileSet::Transfer, isExporting, out);
}

Result<void> ReadNewSelection(const TerrainToolSettings& settings, Span<const TerrainNewLayer> rows,
                              TerrainTransferSelection& out) noexcept {
    out.usesHeightmap = true;
    out.flipY = settings.flipYAxis;
    auto read = out.heightmapFile.TryAssign(settings.heightmapFile.View());
    for (const TerrainNewLayer& row : rows) {
        if (row.file.IsEmpty()) {
            continue;
        }

        TerrainTransferSelection::Layer layer;
        layer.name = row.name;
        layer.layerInfo = row.layerInfo;
        if (read) {
            read = layer.file.TryAssign(row.file.View());
        }

        if (read) {
            read = out.layers.TryPushBack(Move(layer));
        }
    }

    return read;
}

} // namespace

Result<void> TerrainTransferSelection::Read(const TerrainToolSettings& settings,
                                            Span<const TerrainFileLayer> fileLayers,
                                            bool isExporting) noexcept {
    *this = {};
    auto read = ReadSelection(settings, fileLayers, isExporting, *this);
    if (!read) {
        *this = {};
    }

    return read;
}

Result<void> TerrainTransferSelection::ReadNew(const TerrainToolSettings& settings,
                                               Span<const TerrainNewLayer> rows) noexcept {
    *this = {};
    auto read = ReadNewSelection(settings, rows, *this);
    if (!read) {
        *this = {};
    }

    return read;
}

Result<void>
TerrainTransferSelection::ReadRegion(const TerrainToolSettings& settings,
                                     Span<const TerrainFileLayer> fileLayers) noexcept {
    *this = {};
    usesHeightmap = true;
    auto read = heightmapFile.TryAssign(settings.regionHeightmapFile.View());
    if (read) {
        read = ReadSelectedLayers(settings, fileLayers, TerrainLayerFileSet::Region, false, *this);
    }

    if (!read) {
        *this = {};
    }

    return read;
}

bool TerrainTransferSelection::HasSharedLayerInfo() const noexcept {
    for (usize index = 0; index < layers.Size(); ++index) {
        for (usize before = 0; before < index; ++before) {
            if (!layers[index].layerInfo.IsNull() &&
                layers[before].layerInfo == layers[index].layerInfo) {
                return true;
            }
        }
    }

    return false;
}

usize TerrainTransferSelection::FileCount() const noexcept {
    usize count = usesHeightmap && !heightmapFile.IsEmpty() ? 1u : 0u;
    for (const Layer& layer : layers) {
        count += layer.file.IsEmpty() ? 0u : 1u;
    }

    return count;
}

bool operator==(const TerrainTransferSelection& left,
                const TerrainTransferSelection& right) noexcept {
    if (left.usesHeightmap != right.usesHeightmap || left.flipY != right.flipY ||
        left.usesEditLayer != right.usesEditLayer ||
        left.exportsSingleFile != right.exportsSingleFile ||
        left.heightmapFile.View() != right.heightmapFile.View() ||
        left.layers.Size() != right.layers.Size()) {
        return false;
    }

    for (usize index = 0; index < left.layers.Size(); ++index) {
        if (!(left.layers[index] == right.layers[index])) {
            return false;
        }
    }

    return true;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
