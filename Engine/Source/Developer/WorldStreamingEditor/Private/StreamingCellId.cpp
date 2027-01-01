#include <ContentHashing/DeriveGuid.h>
#include <Core/Containers/Array.h>
#include <Core/Algorithms.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Text/String.h>
#include <World/Streaming/WorldStreamingSettings.h>
#include <WorldStreamingEditor/StreamingCellId.h>

namespace rocks {

namespace {

// 아래 byte 배치를 바꾸면 버전을 올린다.
constexpr StringView StreamingCellDomain = "Rocks.WorldStreaming.Cell.v1";

// 더하기가 -0을 0으로 바꾼다.
void WriteCoordinate(ByteWriter& writer, double value) noexcept {
    writer.WriteF64LE(value + 0.0);
}

} // namespace

Result<Guid> StreamingCellId(Allocator& allocator, const StreamingCellIdentity& identity) noexcept {
    // Name의 표기는 그 실행에서 먼저 등록한 것이라 대소문자가 다를 수 있다.
    String grid(allocator);
    if (auto named = grid.TryAssign(identity.grid.IsEmpty() ? StringView(DefaultStreamingGridName)
                                                            : identity.grid);
        !named) {
        return Result<Guid>::Failure(named.Error());
    }

    grid.ToLowerAscii();

    Array<uint8> place(allocator);
    ByteWriter placeWriter(place);
    placeWriter.WriteLittleEndian<int32>(identity.cellSize);
    WriteCoordinate(placeWriter, identity.origin.x);
    WriteCoordinate(placeWriter, identity.origin.y);
    WriteCoordinate(placeWriter, identity.origin.z);
    placeWriter.WriteU8(identity.is2D ? 1 : 0);
    placeWriter.WriteU8(identity.spatial ? 1 : 0);
    placeWriter.WriteU8(identity.hlodStage);
    placeWriter.WriteU8(identity.placement.hierarchyLevel);
    placeWriter.WriteLittleEndian<int64>(identity.placement.x);
    placeWriter.WriteLittleEndian<int64>(identity.placement.y);
    placeWriter.WriteLittleEndian<int64>(identity.placement.z);
    if (auto status = placeWriter.Status(); !status) {
        return Result<Guid>::Failure(status.Error());
    }

    Array<Guid> layers(allocator);
    if (auto reserved = layers.TryReserve(identity.layers.Size()); !reserved) {
        return Result<Guid>::Failure(reserved.Error());
    }

    for (const AssetId& layer : identity.layers) {
        if (auto added = layers.TryPushBack(layer.value); !added) {
            return Result<Guid>::Failure(added.Error());
        }
    }

    algo::Sort(layers.View(), [](const Guid& left, const Guid& right) noexcept {
        return left.high != right.high ? left.high < right.high : left.low < right.low;
    });

    Array<uint8> layerBytes(allocator);
    ByteWriter layerWriter(layerBytes);
    for (const Guid& layer : layers) {
        layerWriter.WriteBytes(GuidBytes(layer).View());
    }

    if (auto status = layerWriter.Status(); !status) {
        return Result<Guid>::Failure(status.Error());
    }

    const StringView name = grid.View();
    const Span<const uint8> parts[] = {
        Span<const uint8>(reinterpret_cast<const uint8*>(name.Data()), name.ByteCount()),
        Span<const uint8>(place.Data(), place.Size()),
        Span<const uint8>(layerBytes.Data(), layerBytes.Size())};
    return Result<Guid>::Success(
        DeriveGuid(StreamingCellDomain, Span<const Span<const uint8>>(parts)));
}

Result<Guid> StreamingCellPlanId(Allocator& allocator, NamePool& names,
                                 const WorldStreamingSettings& settings,
                                 const StreamingCellPlan& cell, uint8 hlodStage) noexcept {
    const StreamingGrid& grid = settings.Grid(cell.grid);
    Array<AssetId> layers(allocator);
    for (const uint16 layer : cell.layers) {
        if (auto added = layers.TryPushBack(settings.layers[layer].layer.asset); !added) {
            return Result<Guid>::Failure(added.Error());
        }
    }

    StreamingCellIdentity identity;
    identity.cellSize = grid.cellSize;
    identity.origin = grid.origin;
    identity.is2D = grid.is2D;
    identity.spatial = cell.spatial;
    identity.hlodStage = hlodStage;
    identity.placement = cell.placement;
    identity.layers = layers.View();
    if (grid.name.IsNone()) {
        return StreamingCellId(allocator, identity);
    }

    auto name = names.Acquire(grid.name);
    if (!name) {
        return Result<Guid>::Failure(name.Error());
    }

    identity.grid = name.Value().View();
    return StreamingCellId(allocator, identity);
}

} // namespace rocks
