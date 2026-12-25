// 지형의 높이와 weight를 정점 사각형마다 한 장으로 읽기(Docs/Design/Terrain 8.9.8절, 9.8.6절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainHeightGaps.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Edit/TerrainVertexRect.h>
#include <TerrainTools/World/TerrainBrushSpace.h>
#include <TerrainTools/World/TerrainImageReader.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

struct TerrainImageReader::State {
    // vertices의 정점 수만큼 image를 0으로 채운 뒤 read(data, rect, values)로 읽는다. 결과는
    // component가 없는 정점의 수다.
    template <class TSample, class TRead>
    Result<usize> Read(const IntRect& vertices, StringView kind, TerrainSampleImage<TSample>& image,
                       const TRead& read) const noexcept {
        const bool isInside = !vertices.IsEmpty() && vertices.min.x >= extent.min.x &&
                              vertices.min.y >= extent.min.y && vertices.max.x <= extent.max.x &&
                              vertices.max.y <= extent.max.y;
        if (!isInside) {
            return Result<usize>::Failure(ErrorCode::InvalidArgument);
        }

        // 지형의 정점 범위 안이라 int32에 든다.
        image.size = {.width = vertices.max.x - vertices.min.x,
                      .height = vertices.max.y - vertices.min.y};
        if (!image.size.IsValid()) {
            return Failed(kind, "cover the vertices", ErrorCode::CapacityExceeded);
        }

        if (auto sized = image.values.TryResize(image.size.Count()); !sized) {
            return Result<usize>::Failure(sized.Error());
        }

        const TerrainVertexRect rect{vertices.min, IntVec2(vertices.max.x - 1, vertices.max.y - 1)};
        const auto done = read(edit->Data(), rect, image.values.View());
        return done ? Result<usize>::Success(static_cast<usize>(done.Value().skippedVertices))
                    : Failed(kind, "read the values", done.Error());
    }

    Result<usize> Failed(StringView kind, StringView what, ErrorCode error) const noexcept {
        Log::Error(LogTerrainTools,
                   "The {Kind} of terrain {Terrain} could not be read: failed to {What}: {Error}",
                   kind, terrain, what, ErrorCodeName(error));
        return Result<usize>::Failure(error);
    }

    Result<void> FillGaps(const IntRect& vertices, TerrainHeightImage& image) noexcept {
        if (!gaps) {
            auto made = TerrainHeightGaps::Create(*edit);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            gaps = Move(made.Value());
        }

        return gaps->Fill(edit->Data(), LayerGuid(), vertices, image);
    }

    // 병합한 값이면 null이다.
    const Guid* LayerGuid() const noexcept {
        return layer ? &*layer : nullptr;
    }

    // edit가 빌린다.
    TerrainDiscardChangeSink discard;
    Optional<TerrainWorldEdit> edit;
    Guid terrain;
    Optional<Guid> layer;
    IntRect extent;
    // 빈 칸을 처음 만날 때 만든다.
    Optional<TerrainHeightGaps> gaps;
};

TerrainImageReader::TerrainImageReader(UniquePtr<State>&& state) noexcept : state_(Move(state)) {
}

TerrainImageReader::TerrainImageReader(TerrainImageReader&& other) noexcept = default;
TerrainImageReader& TerrainImageReader::operator=(TerrainImageReader&& other) noexcept = default;
TerrainImageReader::~TerrainImageReader() = default;

Result<TerrainImageReader> TerrainImageReader::Open(World& world, const Guid& terrainGuid,
                                                    const Guid* layerGuid) noexcept {
    using Opened = Result<TerrainImageReader>;
    auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const Optional<TerrainBrushSpace> space = subsystem != nullptr
                                                  ? TerrainBrushSpace::Of(*subsystem, terrainGuid)
                                                  : Optional<TerrainBrushSpace>();
    if (!space) {
        return Opened::Failure(ErrorCode::NotFound);
    }

    auto state = UniquePtr<State>::TryMake(TerrainAllocator());
    if (!state) {
        return Opened::Failure(state.Error());
    }

    State& opened = *state.Value();
    opened.terrain = terrainGuid;
    opened.extent = space->extent;
    auto edit = TerrainWorldEdit::Open(world, terrainGuid, opened.discard);
    if (!edit) {
        (void)opened.Failed("values", "open the terrain", edit.Error());
        return Opened::Failure(edit.Error());
    }

    if (layerGuid != nullptr) {
        const TerrainEditLayerState* layer = nullptr;
        for (usize index = 0; layer == nullptr && index < edit.Value().LayerCount(); ++index) {
            const TerrainEditLayerState& state = edit.Value().LayerAt(index).state;
            layer = state.layerGuid == *layerGuid ? &state : nullptr;
        }

        if (layer == nullptr) {
            return Opened::Failure(ErrorCode::NotFound);
        }

        if (!layer->storesData) {
            return Opened::Failure(ErrorCode::Unsupported);
        }

        opened.layer = *layerGuid;
    }

    opened.edit = Move(edit.Value());
    return Opened::Success(TerrainImageReader(Move(state.Value())));
}

const IntRect& TerrainImageReader::Extent() const noexcept {
    return state_->extent;
}

Result<void> TerrainImageReader::ReadHeights(const IntRect& vertices,
                                             TerrainHeightImage& image) noexcept {
    image.Clear();
    const Guid* layer = state_->LayerGuid();
    const auto skipped =
        state_->Read(vertices, "heights", image,
                     [layer](const TerrainEditData& data, const TerrainVertexRect& rect,
                             Span<uint16> values) noexcept {
                         return layer != nullptr ? data.ReadHeights(*layer, rect, values)
                                                 : data.ReadMergedHeights(rect, values);
                     });
    Result<void> done = !skipped               ? Result<void>::Failure(skipped.Error())
                        : skipped.Value() == 0 ? Result<void>::Success()
                                               : state_->FillGaps(vertices, image);
    if (!done) {
        image.Clear();
    }

    return done;
}

Result<void> TerrainImageReader::ReadWeights(const AssetId& layerInfo, const IntRect& vertices,
                                             TerrainWeightImage& image) noexcept {
    image.Clear();
    if (layerInfo.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 없는 component에 칠이 있는 것처럼 보이지 않게 0으로 둔다.
    const Guid* layer = state_->LayerGuid();
    const auto skipped =
        state_->Read(vertices, "weights", image,
                     [layer, &layerInfo](const TerrainEditData& data, const TerrainVertexRect& rect,
                                         Span<uint8> values) noexcept {
                         return layer != nullptr ? data.ReadWeights(*layer, layerInfo, rect, values)
                                                 : data.ReadMergedWeights(layerInfo, rect, values);
                     });
    if (!skipped) {
        image.Clear();
        return Result<void>::Failure(skipped.Error());
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
