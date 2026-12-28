// 지형 전체를 파일로 내보내기(Docs/Design/Terrain 8.9.8절, 9.8.6절).
#include "TerrainExport.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/TerrainEditText.h"
#include "../TerrainEditorLog.h"
#include "../Tools/TerrainToolTarget.h"
#include "TerrainExportRequest.h"
#include "TerrainFileWriter.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Platform/File.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainTools/Files/TerrainFileReport.h>
#include <TerrainTools/Files/TerrainFileSize.h>
#include <TerrainTools/Files/TerrainFileTiles.h>
#include <TerrainTools/World/TerrainExportTiles.h>
#include <TerrainTools/World/TerrainImageReader.h>

namespace rocks {

namespace {

// 병합한 값은 마지막 병합의 결과다. 병합하지 못한 것이 남았으면 낡은 값을 쓰지 않는다.
Result<void> ExportFinishMerge(TerrainToolTarget& target) noexcept {
    if (TerrainEditorMerge* merge = target.Merge()) {
        merge->Tick();
    }

    const TerrainWorldSubsystem* subsystem = target.Subsystem();
    return subsystem != nullptr && subsystem->HasMergeRequests(target.TerrainGuid())
               ? Result<void>::Failure(ErrorCode::NotReady)
               : Result<void>::Success();
}

// 타일 이름을 정하고 필요하면 세로 번호를 뒤집는다. 파일을 쓰기 전에 크기를 모두 본다.
Result<void> ExportNumberTiles(const TerrainExportRequest& request,
                               Array<TerrainExportTile>& tiles) noexcept {
    const int32 lastRow = tiles.Last().position.y;
    for (TerrainExportTile& tile : tiles) {
        const TerrainFileSize size{.width = tile.vertices.max.x - tile.vertices.min.x,
                                   .height = tile.vertices.max.y - tile.vertices.min.y};
        if (!size.IsValid()) {
            Log::Error(LogTerrainEditor,
                       "The terrain could not be exported: a file of {Width} x {Height} vertices "
                       "is larger than {Limit} on a side",
                       size.width, size.height, TerrainFileSize::MaxSide);
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        if (request.flipY) {
            tile.position.y = lastRow - tile.position.y;
        }
    }

    return Result<void>::Success();
}

Result<void> ExportNamePath(const TerrainExportRequest& request, StringView file,
                            const TerrainExportTile& tile, String& path) noexcept {
    return request.grid.HasRegions() ? TerrainExportTiles::MakePath(file, tile.position, path)
                                     : path.TryAssign(file);
}

// file의 타일을 모두 쓰기 시작한다. read(vertices, image)가 그림을 채운다.
template <class TSample, class TRead>
Result<void> ExportWriteTiles(const TerrainExportRequest& request,
                              const TerrainSampleExport<TSample>& file,
                              Span<const TerrainExportTile> tiles, TerrainFileWriter& writer,
                              const TRead& read) noexcept {
    for (const TerrainExportTile& tile : tiles) {
        TerrainSampleExport<TSample> part;
        part.format = file.format;
        auto done = ExportNamePath(request, file.path.View(), tile, part.path);
        if (done) {
            done = read(tile.vertices, part.image);
        }

        if (done) {
            done = writer.Add(Move(part));
        }

        if (!done) {
            return done;
        }
    }

    return Result<void>::Success();
}

Result<void> ExportWriteFiles(const TerrainExportRequest& request, TerrainImageReader& reader,
                              Span<const TerrainExportTile> tiles,
                              TerrainFileWriter& writer) noexcept {
    for (const TerrainSampleExport<uint16>& file : request.files.heights) {
        auto written = ExportWriteTiles(
            request, file, tiles, writer,
            [&reader](const IntRect& vertices, TerrainHeightImage& image) noexcept {
                return reader.ReadHeights(vertices, image);
            });
        if (!written) {
            return written;
        }
    }

    for (usize index = 0; index < request.files.weights.Size(); ++index) {
        const AssetId& layer = request.layers[index];
        auto written = ExportWriteTiles(
            request, request.files.weights[index], tiles, writer,
            [&reader, &layer](const IntRect& vertices, TerrainWeightImage& image) noexcept {
                return reader.ReadWeights(layer, vertices, image);
            });
        if (!written) {
            return written;
        }
    }

    return Result<void>::Success();
}

// files 가운데 count 격자보다 큰 타일이 폴더에 남은 첫 파일을 found에 준다. 없으면 비어 있다.
template <class TSample>
void ExportFindLeftover(platform::FileSystem& system,
                        Span<const TerrainSampleExport<TSample>> files, IntVec2 count,
                        String& found) noexcept {
    String pattern(TerrainAllocator());
    for (usize index = 0; found.IsEmpty() && index < files.Size(); ++index) {
        auto looked = TerrainExportTiles::MakePattern(files[index].path.View(), pattern);
        if (looked) {
            looked = TerrainFileTiles::FindOutside(system, pattern.View(), count, found);
        }

        if (!looked) {
            Log::Warning(LogTerrainEditor,
                         "The folder of {File} could not be checked for the tiles of an earlier "
                         "export: {Error}",
                         files[index].path.View(), ErrorCodeName(looked.Error()));
        }
    }
}

// 함께 가져오면 섞일 타일이 남았으면 주의와 함께 끝낸다.
void ExportEnd(const TerrainExportRequest& request, IntVec2 count,
               TerrainFileWriter& writer) noexcept {
    String found(TerrainAllocator());
    if (request.grid.HasRegions()) {
        platform::FileSystem& system = writer.Files();
        ExportFindLeftover(system, request.files.heights.View(), count, found);
        ExportFindLeftover(system, request.files.weights.View(), count, found);
    }

    if (found.IsEmpty()) {
        writer.End();
        return;
    }

    writer.End(
        TerrainFileReport::Warning(TerrainExportLeftoverText(TerrainFileDisplayName(found.View()))),
        found.View());
}

} // namespace

Result<IntVec2> StartTerrainExport(TerrainToolTarget& target, const TerrainExportRequest& request,
                                   TerrainFileWriter& writer) noexcept {
    using Started = Result<IntVec2>;
    const TerrainExportFiles& files = request.files;
    if (files.Count() == 0 || request.layers.Size() != files.weights.Size()) {
        return Started::Failure(ErrorCode::InvalidArgument);
    }

    if (!request.usesLayer) {
        if (auto merged = ExportFinishMerge(target); !merged) {
            return Started::Failure(merged.Error());
        }
    }

    const Guid layer = target.EditLayer();
    auto reader = TerrainImageReader::Open(target.GetWorld(), target.TerrainGuid(),
                                           request.usesLayer ? &layer : nullptr);
    if (!reader) {
        return Started::Failure(reader.Error());
    }

    const IntRect& extent = reader.Value().Extent();
    Array<TerrainExportTile> tiles(TerrainAllocator());
    auto ready =
        TerrainExportTiles::Split(extent, request.grid, target.ComponentSizeQuads(), tiles);
    IntVec2 count;
    if (ready) {
        // 행 우선이라 마지막 타일이 끝이다.
        count = tiles.Last().position + IntVec2(1, 1);
        ready = ExportNumberTiles(request, tiles);
    }

    String first(TerrainAllocator());
    if (ready) {
        ready = ExportNamePath(request,
                               files.heights.IsEmpty() ? files.weights[0].path.View()
                                                       : files.heights[0].path.View(),
                               tiles[0], first);
    }

    if (ready) {
        ready = writer.Begin(files.Count() * tiles.Size(), first.View());
    }

    if (!ready) {
        return Started::Failure(ready.Error());
    }

    if (auto written = ExportWriteFiles(request, reader.Value(), tiles.View(), writer); !written) {
        writer.Abandon();
        return Started::Failure(written.Error());
    }

    ExportEnd(request, count, writer);
    return Started::Success(IntVec2(extent.max.x - extent.min.x, extent.max.y - extent.min.y));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
