#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainImportMap.h"
#include "TerrainSculptAccess.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Math/Rect.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Files/TerrainSampleImage.h>
#include <TerrainTools/World/TerrainBrushSpace.h>
#include <TerrainTools/World/TerrainImportPlacement.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

class TerrainChangeSink;

// 그림 한 장을 넣을 edit layer다(Docs/Design/Terrain 8.9.8절, 8.10.6절). 높이와 weight가 같은 길로
// 들어간다. 다른 것은 읽고 쓰는 값뿐이다.
struct TerrainImageImport {
    World& world;
    const Guid& terrain;
    const Guid& layer;
    TerrainChangeSink& sink;
    // 바뀐 곳에 예약할 병합이다.
    TerrainMergeKind merge;
    // 로그에 보이는 값의 이름이다("heights").
    StringView kind;

    // image를 placement대로 놓는다. read(edit, rect)는 rect(max는 들지 않는다)의 지금 값을 읽은
    // Result<Values>이고, Values는 고칠 값(행 우선)을 주는 SampleValues()와 달라진 곳만 쓰는
    // Write(edit)를 갖는다. 결과는 달라진 정점의 사각형이다. 오류는 ImportTerrainHeights와 같다.
    template <class TSample, class TRead>
    Result<IntRect> Apply(const TerrainSampleImage<TSample>& image,
                          const TerrainImportPlacement& placement,
                          const TRead& read) const noexcept {
        using ImportResult = Result<IntRect>;
        if (!image.IsValid()) {
            return ImportResult::Failure(ErrorCode::InvalidArgument);
        }

        if (auto checked = TerrainSculptAccess::Check(world, terrain, layer); !checked) {
            return ImportResult::Failure(checked.Error());
        }

        // 위 검사가 subsystem과 지형이 있음을 확인했다.
        const Optional<TerrainBrushSpace> space =
            TerrainBrushSpace::Of(*world.GetSubsystem<TerrainWorldSubsystem>(), terrain);
        if (!space) {
            return ImportResult::Failure(ErrorCode::NotFound);
        }

        if (placement.transform != TerrainImportTransform::Original &&
            !space->VertexSize().HasValue()) {
            return Failed("cover the vertices", ErrorCode::CapacityExceeded);
        }

        const IntRect target = placement.TargetRect(image.size, space->extent);
        if (target.IsEmpty()) {
            return ImportResult::Success(IntRect());
        }

        IntRect changed;
        {
            auto opened = TerrainWorldEdit::Open(world, terrain,
                                                 TerrainSculptAccess::Inclusive(target), sink);
            if (!opened) {
                return Failed("open the terrain", opened.Error());
            }

            auto values = read(opened.Value(), target);
            if (!values) {
                return Failed("read the values", values.Error());
            }

            const TerrainImportMap<TSample> map(image, placement, space->extent);
            if (auto filled = map.Fill(target, values.Value().SampleValues()); !filled) {
                return ImportResult::Failure(filled.Error());
            }

            auto written = values.Value().Write(opened.Value());
            if (!written) {
                return Failed("write the values", written.Error());
            }

            changed = written.Value();
        }

        if (changed.IsEmpty()) {
            return ImportResult::Success(changed);
        }

        if (auto requested = TerrainSculptAccess::RequestMerges(world, terrain, changed, merge);
            !requested) {
            return Failed("request the merge of a changed component", requested.Error());
        }

        return ImportResult::Success(changed);
    }

private:
    Result<IntRect> Failed(StringView what, ErrorCode error) const noexcept {
        Log::Error(LogTerrainTools,
                   "The {Kind} could not be imported into terrain {Terrain}: failed to {What}: "
                   "{Error}",
                   kind, terrain, what, ErrorCodeName(error));
        return Result<IntRect>::Failure(error);
    }
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
