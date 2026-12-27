// grass map의 byte 형식(Docs/Design/Terrain 6.8.2절).
#include <Base/NumericLimits.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Move.h>
#include <Terrain/Grass/TerrainGrassMapFormat.h>
#include <Terrain/TerrainSizing.h>

namespace rocks {

namespace {

using GrassMapReadResult = Result<SharedPtr<const TerrainGrassMap>>;

constexpr usize GrassMapMagicSize = 4;
constexpr uint8 GrassMapMagic[GrassMapMagicSize] = {'T', 'N', 'G', 'M'};

// 구멍 평면이 있다.
constexpr uint16 GrassMapHasHoles = 1u << 0;
constexpr uint16 GrassMapKnownFlags = GrassMapHasHoles;

// 평면 하나의 이름과 weight를 읽는다. 앞 평면보다 뒤인 이름이어야 한다.
Result<void> ReadGrassPlane(ByteReader& reader, usize vertices, Array<TerrainGrassPlane>& planes,
                            TerrainGrassPlane& plane) noexcept {
    const usize length = reader.ReadU16LE();
    const Span<const uint8> text = reader.Take(length);
    const Span<const uint8> weights = reader.Take(vertices);
    if (reader.Failed() || length == 0 || length > TerrainGrassMap::MaxNameBytes) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const StringView name(reinterpret_cast<const char*>(text.Data()), text.Size());
    auto key = TryMakeNameKey(name);
    if (!key || key.Value().IsNone() ||
        (!planes.IsEmpty() && !TerrainGrassKeyLess(planes.Last().key, key.Value()))) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    bool any = false;
    for (const uint8 weight : weights) {
        any = any || weight != 0;
    }

    if (!any) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    plane.key = key.Value();
    if (auto assigned = plane.name.TryAssign(name); !assigned) {
        return assigned;
    }

    return plane.weights.TryAppend(weights);
}

// 구멍 bit를 읽는다. 구멍이 하나 이상이고 끝의 남는 bit는 0이어야 한다.
Result<void> ReadGrassHoles(ByteReader& reader, int32 quads, Array<uint8>& holes) noexcept {
    const Span<const uint8> bytes = reader.Take(TerrainGrassMap::HoleByteCount(quads));
    if (reader.Failed()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    bool any = false;
    for (const uint8 value : bytes) {
        any = any || value != 0;
    }

    const usize used = (static_cast<usize>(quads) * static_cast<usize>(quads)) % 8;
    if (!any || (used != 0 && (bytes[bytes.Size() - 1] >> used) != 0)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    return holes.TryAppend(bytes);
}

} // namespace

Result<void> TerrainGrassMapFormat::TryWrite(const TerrainGrassMap& map,
                                             Array<uint8>& output) noexcept {
    if (!TerrainSizing::IsValidComponentSizeQuads(map.componentSizeQuads_)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (map.planes_.Size() > static_cast<usize>(NumericLimits<uint32>::Max())) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    ByteWriter writer(output);
    writer.WriteBytes(Span<const uint8>(GrassMapMagic));
    writer.WriteU16LE(Version);
    writer.WriteU16LE(map.HasHoles() ? GrassMapHasHoles : uint16{0});
    writer.WriteU32LE(static_cast<uint32>(map.componentSizeQuads_));
    writer.WriteU32LE(static_cast<uint32>(map.planes_.Size()));
    for (const uint16 height : map.heights_) {
        writer.WriteU16LE(height);
    }

    writer.WriteBytes(map.holes_.View());
    for (const TerrainGrassPlane& plane : map.planes_) {
        const StringView name = plane.name.View();
        writer.WriteU16LE(static_cast<uint16>(name.ByteCount()));
        writer.WriteBytes(
            Span<const uint8>(reinterpret_cast<const uint8*>(name.Data()), name.ByteCount()));
        writer.WriteBytes(plane.weights.View());
    }

    return writer.Status();
}

GrassMapReadResult TerrainGrassMapFormat::TryRead(Span<const uint8> bytes) noexcept {
    ByteReader reader(bytes);
    const Span<const uint8> magic = reader.Take(GrassMapMagicSize);
    const uint16 version = reader.ReadU16LE();
    const uint16 flags = reader.ReadU16LE();
    const int32 quads = static_cast<int32>(reader.ReadU32LE());
    const uint32 planeCount = reader.ReadU32LE();
    if (reader.Failed() || version == 0) {
        return GrassMapReadResult::Failure(ErrorCode::CorruptData);
    }

    for (usize index = 0; index < GrassMapMagicSize; ++index) {
        if (magic[index] != GrassMapMagic[index]) {
            return GrassMapReadResult::Failure(ErrorCode::CorruptData);
        }
    }

    if (version > Version) {
        return GrassMapReadResult::Failure(ErrorCode::Unsupported);
    }

    if ((flags & ~GrassMapKnownFlags) != 0 || !TerrainSizing::IsValidComponentSizeQuads(quads) ||
        (planeCount == 0 && flags != 0)) {
        return GrassMapReadResult::Failure(ErrorCode::CorruptData);
    }

    auto created = SharedPtr<TerrainGrassMap>::TryMake(TerrainAllocator());
    if (!created) {
        return GrassMapReadResult::Failure(created.Error());
    }

    TerrainGrassMap& map = *created.Value();
    map.componentSizeQuads_ = quads;
    if (planeCount != 0) {
        const usize side = static_cast<usize>(quads) + 1;
        const usize vertices = side * side;
        if (!reader.CanRead(vertices * sizeof(uint16))) {
            return GrassMapReadResult::Failure(ErrorCode::CorruptData);
        }

        if (auto sized = map.heights_.TryResize(vertices); !sized) {
            return GrassMapReadResult::Failure(sized.Error());
        }

        for (uint16& height : map.heights_) {
            height = reader.ReadU16LE();
        }

        if ((flags & GrassMapHasHoles) != 0) {
            if (auto read = ReadGrassHoles(reader, quads, map.holes_); !read) {
                return GrassMapReadResult::Failure(read.Error());
            }
        }

        // 수를 믿고 미리 확보하지 않는다: 모자라면 평면 하나를 읽을 때 멈춘다.
        for (uint32 index = 0; index < planeCount; ++index) {
            TerrainGrassPlane plane;
            if (auto read = ReadGrassPlane(reader, vertices, map.planes_, plane); !read) {
                return GrassMapReadResult::Failure(read.Error());
            }

            if (auto pushed = map.planes_.TryPushBack(Move(plane)); !pushed) {
                return GrassMapReadResult::Failure(pushed.Error());
            }
        }
    }

    if (reader.Failed() || !reader.AtEnd()) {
        return GrassMapReadResult::Failure(ErrorCode::CorruptData);
    }

    return GrassMapReadResult::Success(SharedPtr<const TerrainGrassMap>(Move(created.Value())));
}

} // namespace rocks
