#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Math/IntVector.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Edit/TerrainVertexRect.h>
#include <TerrainTools/Files/TerrainSampleImage.h>
#include <TerrainTools/World/TerrainBrushSpace.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

// 지형 전체를 한 장으로 읽기다(Docs/Design/Terrain 8.9.8절, 8.10.6절). 높이와 weight가 함께 쓴다.
struct TerrainImageExport {
    World& world;
    const Guid& terrain;
    // null이면 병합한 값이다.
    const Guid* layer = nullptr;
    // 로그에 보이는 값의 이름이다("heights").
    StringView kind;

    // image의 크기를 지형에 맞추고 0으로 채운 뒤 read(data, rect, values)로 읽는다. component가
    // 없는 정점이 있으면 fillGaps(edit, 첫 정점, image)를 부른다. 오류는 ReadTerrainLayerHeights와
    // 같고, 실패하면 image는 빈다.
    template <class TSample, class TRead, class TFillGaps>
    Result<void> Apply(TerrainSampleImage<TSample>& image, const TRead& read,
                       const TFillGaps& fillGaps) const noexcept {
        image.Clear();
        Result<void> done = ReadAll(image, read, fillGaps);
        if (!done) {
            image.Clear();
        }

        return done;
    }

private:
    template <class TSample, class TRead, class TFillGaps>
    Result<void> ReadAll(TerrainSampleImage<TSample>& image, const TRead& read,
                         const TFillGaps& fillGaps) const noexcept {
        auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
        const Optional<TerrainBrushSpace> space = subsystem != nullptr
                                                      ? TerrainBrushSpace::Of(*subsystem, terrain)
                                                      : Optional<TerrainBrushSpace>();
        if (!space) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        const Optional<TerrainFileSize> size = space->VertexSize();
        if (!size) {
            return Failed("cover the vertices", ErrorCode::CapacityExceeded);
        }

        const TerrainVertexRect rect{space->extent.min,
                                     IntVec2(space->extent.max.x - 1, space->extent.max.y - 1)};
        TerrainDiscardChangeSink discard;
        auto edit = TerrainWorldEdit::Open(world, terrain, discard);
        if (!edit) {
            return Failed("open the terrain", edit.Error());
        }

        if (layer != nullptr && !HasLayer(edit.Value())) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        image.size = *size;
        if (auto resized = image.values.TryResize(size->Count()); !resized) {
            return resized;
        }

        auto done = read(edit.Value().Data(), rect, image.values.View());
        if (!done) {
            return Failed("read the values", done.Error());
        }

        return done.Value().skippedVertices > 0 ? fillGaps(edit.Value(), space->extent.min, image)
                                                : Result<void>::Success();
    }

    bool HasLayer(const TerrainWorldEdit& edit) const noexcept {
        for (usize index = 0; index < edit.LayerCount(); ++index) {
            if (edit.LayerAt(index).state.layerGuid == *layer) {
                return true;
            }
        }

        return false;
    }

    Result<void> Failed(StringView what, ErrorCode error) const noexcept {
        Log::Error(LogTerrainTools,
                   "The {Kind} of terrain {Terrain} could not be read: failed to {What}: {Error}",
                   kind, terrain, what, ErrorCodeName(error));
        return Result<void>::Failure(error);
    }
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
