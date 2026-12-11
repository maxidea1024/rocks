// 레벨 navigation 데이터 쓰기·열기·검사·지문(Docs/Design/Navigation 5.3절 NV5a).
#include <Navigation/NavLevelData.h>

#include "NavBoundsTiles.h"
#include "NavMeshState.h"
#include "NavigationLog.h"

#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Text/NamePool.h>
#include <Navigation/NavigationSettings.h>
#include <string.h>

#include <DetourCommon.h>
#include <DetourNavMesh.h>

namespace rocks {

namespace {

constexpr uint8 LevelDataMagic[4] = {'R', 'N', 'L', 'D'};
// agent 이름 byte 상한이다(설정 이름은 짧다 — 손상 길이를 일찍 거른다).
constexpr uint32 NavMaxAgentNameBytes = 1024;
// off-mesh 다각형의 꼭짓점 수다(Detour 끝점 둘).
constexpr int OffMeshPolyVerts = 2;
// 바깥 변 neis의 방향 칸이다(DT_EXT_LINK 아래 byte).
constexpr unsigned short ExtLinkDirectionMask = 0xff;
// Detour 이웃 tile 방향 수다(0–7).
constexpr unsigned short ExtLinkDirections = 8;
// detail 삼각형 한 개의 byte 수다(꼭짓점 색인 셋 + flag).
constexpr usize DetailTriBytes = 4;

// Detour 배치 표지(5.3절 layoutKey): 판단에 쓰는 크기·상수를 FNV-1a 32로 섞는다.
constexpr uint32 MixLayout(uint32 hash, uint32 value) noexcept {
    for (int i = 0; i < 4; ++i) {
        hash ^= (value >> (8 * i)) & 0xffu;
        hash *= 16777619u;
    }

    return hash;
}

constexpr uint32 DetourLayoutKey() noexcept {
    uint32 hash = 2166136261u;
    hash = MixLayout(hash, static_cast<uint32>(sizeof(dtPolyRef)));
    hash = MixLayout(hash, static_cast<uint32>(DT_VERTS_PER_POLYGON));
    hash = MixLayout(hash, static_cast<uint32>(DT_POLY_BITS));
    hash = MixLayout(hash, static_cast<uint32>(sizeof(dtMeshHeader)));
    hash = MixLayout(hash, static_cast<uint32>(sizeof(dtPoly)));
    hash = MixLayout(hash, static_cast<uint32>(sizeof(dtLink)));
    hash = MixLayout(hash, static_cast<uint32>(sizeof(dtPolyDetail)));
    hash = MixLayout(hash, static_cast<uint32>(sizeof(dtBVNode)));
    hash = MixLayout(hash, static_cast<uint32>(sizeof(dtOffMeshConnection)));
    return hash;
}

constexpr uint32 NavDetourLayoutKey = DetourLayoutKey();

// 결정적 byte 쓰기(little endian).
class ByteWriter {
public:
    explicit ByteWriter(Array<uint8>& out) noexcept : out_(out) {
    }

    bool Bytes(const void* data, usize size) noexcept {
        return out_.TryAppend(Span<const uint8>(static_cast<const uint8*>(data), size)).IsOk();
    }

    bool U32(uint32 value) noexcept {
        uint8 bytes[4];
        for (int i = 0; i < 4; ++i) {
            bytes[i] = static_cast<uint8>(value >> (8 * i));
        }

        return Bytes(bytes, sizeof(bytes));
    }

    bool I32(int32 value) noexcept {
        return U32(static_cast<uint32>(value));
    }

    bool U64(uint64 value) noexcept {
        return U32(static_cast<uint32>(value)) && U32(static_cast<uint32>(value >> 32));
    }

    bool F32(float value) noexcept {
        uint32 bits = 0;
        memcpy(&bits, &value, sizeof(bits));
        return U32(bits);
    }

    bool F64(double value) noexcept {
        uint64 bits = 0;
        memcpy(&bits, &value, sizeof(bits));
        return U64(bits);
    }

private:
    Array<uint8>& out_;
};

// 결정적 byte 읽기(little endian, 끝을 넘으면 거짓).
class ByteReader {
public:
    explicit ByteReader(Span<const uint8> bytes) noexcept : bytes_(bytes) {
    }

    bool Bytes(usize size, Span<const uint8>& out) noexcept {
        if (size > bytes_.Size() - offset_) {
            return false;
        }

        out = Span<const uint8>(bytes_.Data() + offset_, size);
        offset_ += size;
        return true;
    }

    bool U32(uint32& value) noexcept {
        Span<const uint8> raw;
        if (!Bytes(4, raw)) {
            return false;
        }

        value = 0;
        for (int i = 0; i < 4; ++i) {
            value |= static_cast<uint32>(raw[static_cast<usize>(i)]) << (8 * i);
        }

        return true;
    }

    bool I32(int32& value) noexcept {
        uint32 bits = 0;
        if (!U32(bits)) {
            return false;
        }

        value = static_cast<int32>(bits);
        return true;
    }

    bool U64(uint64& value) noexcept {
        uint32 low = 0;
        uint32 high = 0;
        if (!U32(low) || !U32(high)) {
            return false;
        }

        value = static_cast<uint64>(low) | (static_cast<uint64>(high) << 32);
        return true;
    }

    bool F32(float& value) noexcept {
        uint32 bits = 0;
        if (!U32(bits)) {
            return false;
        }

        memcpy(&value, &bits, sizeof(value));
        return true;
    }

    bool F64(double& value) noexcept {
        uint64 bits = 0;
        if (!U64(bits)) {
            return false;
        }

        memcpy(&value, &bits, sizeof(value));
        return true;
    }

    bool AtEnd() const noexcept {
        return offset_ == bytes_.Size();
    }

private:
    Span<const uint8> bytes_;
    usize offset_ = 0;
};

bool Finite(float value) noexcept {
    return math::IsFinite(value);
}

bool FiniteFloats(const float* values, usize count) noexcept {
    for (usize i = 0; i < count; ++i) {
        if (!Finite(values[i])) {
            return false;
        }
    }

    return true;
}

template <class T>
T ReadAt(const uint8* data, uint64 offset) noexcept {
    T value;
    memcpy(&value, data + offset, sizeof(T));
    return value;
}

uint64 Align4(uint64 size) noexcept {
    return (size + 3u) & ~uint64{3};
}

// tile 데이터 배치(dtNavMesh::addTile과 같은 순서 — uint64로 셈한다).
struct TileLayout {
    uint64 verts = 0;
    uint64 polys = 0;
    uint64 links = 0;
    uint64 detailMeshes = 0;
    uint64 detailVerts = 0;
    uint64 detailTris = 0;
    uint64 bvTree = 0;
    uint64 offMeshCons = 0;
    uint64 total = 0;
};

TileLayout LayoutOf(const dtMeshHeader& header) noexcept {
    TileLayout layout;
    uint64 offset = Align4(sizeof(dtMeshHeader));
    auto place = [&](uint64& at, uint64 size) noexcept {
        at = offset;
        offset += Align4(size);
    };
    place(layout.verts, uint64{sizeof(float)} * 3u * static_cast<uint64>(header.vertCount));
    place(layout.polys, uint64{sizeof(dtPoly)} * static_cast<uint64>(header.polyCount));
    place(layout.links, uint64{sizeof(dtLink)} * static_cast<uint64>(header.maxLinkCount));
    place(layout.detailMeshes,
          uint64{sizeof(dtPolyDetail)} * static_cast<uint64>(header.detailMeshCount));
    place(layout.detailVerts,
          uint64{sizeof(float)} * 3u * static_cast<uint64>(header.detailVertCount));
    place(layout.detailTris, DetailTriBytes * static_cast<uint64>(header.detailTriCount));
    place(layout.bvTree, uint64{sizeof(dtBVNode)} * static_cast<uint64>(header.bvNodeCount));
    place(layout.offMeshCons,
          uint64{sizeof(dtOffMeshConnection)} * static_cast<uint64>(header.offMeshConCount));
    layout.total = offset;
    return layout;
}

// 다각형 하나의 변 neis 값을 본다(5.3절).
bool ValidNeighbour(unsigned short nei, int polyCount) noexcept {
    if (nei == 0) {
        return true;
    }

    if ((nei & DT_EXT_LINK) != 0) {
        const unsigned short direction = nei & ExtLinkDirectionMask;
        return direction < ExtLinkDirections || direction == ExtLinkDirectionMask;
    }

    return nei <= polyCount;
}

// Detour tile 데이터 하나를 검사한다(5.3절 — addTile·질의가 따라갈 색인을 모두 본다).
bool ValidTile(Span<const uint8> bytes, NavTileCoord coord) noexcept {
    const uint8* data = bytes.Data();
    const uint64 size = bytes.Size();
    if (size < sizeof(dtMeshHeader)) {
        return false;
    }

    const dtMeshHeader header = ReadAt<dtMeshHeader>(data, 0);
    if (header.magic != DT_NAVMESH_MAGIC || header.version != DT_NAVMESH_VERSION ||
        header.x != coord.x || header.y != coord.y || header.layer != 0) {
        return false;
    }

    if (header.polyCount < 0 || header.vertCount < 0 || header.maxLinkCount < 0 ||
        header.detailMeshCount < 0 || header.detailVertCount < 0 || header.detailTriCount < 0 ||
        header.bvNodeCount < 0 || header.offMeshConCount < 0 || header.offMeshBase < 0) {
        return false;
    }

    if (!FiniteFloats(header.bmin, 3) || !FiniteFloats(header.bmax, 3) ||
        !Finite(header.bvQuantFactor) || !Finite(header.walkableHeight) ||
        !Finite(header.walkableRadius) || !Finite(header.walkableClimb)) {
        return false;
    }

    for (int axis = 0; axis < 3; ++axis) {
        if (header.bmin[axis] > header.bmax[axis]) {
            return false;
        }
    }

    // off-mesh 다각형은 끝에 모이고 detail이 없다. BV 노드는 지면 다각형 × 2개까지다.
    if (static_cast<int64>(header.offMeshBase) + header.offMeshConCount != header.polyCount ||
        header.detailMeshCount != header.offMeshBase ||
        static_cast<int64>(header.bvNodeCount) > static_cast<int64>(header.offMeshBase) * 2) {
        return false;
    }

    const TileLayout layout = LayoutOf(header);
    if (layout.total != size) {
        return false;
    }

    for (int i = 0; i < header.vertCount * 3; ++i) {
        if (!Finite(ReadAt<float>(data, layout.verts + static_cast<uint64>(i) * sizeof(float)))) {
            return false;
        }
    }

    for (int i = 0; i < header.detailVertCount * 3; ++i) {
        if (!Finite(
                ReadAt<float>(data, layout.detailVerts + static_cast<uint64>(i) * sizeof(float)))) {
            return false;
        }
    }

    for (int i = 0; i < header.polyCount; ++i) {
        const dtPoly poly =
            ReadAt<dtPoly>(data, layout.polys + static_cast<uint64>(i) * sizeof(dtPoly));
        const bool offMesh = i >= header.offMeshBase;
        const unsigned char type = poly.getType();
        if (offMesh ? (type != DT_POLYTYPE_OFFMESH_CONNECTION || poly.vertCount != OffMeshPolyVerts)
                    : (type != DT_POLYTYPE_GROUND || poly.vertCount < 3 ||
                       poly.vertCount > DT_VERTS_PER_POLYGON)) {
            return false;
        }

        for (int j = 0; j < poly.vertCount; ++j) {
            if (poly.verts[j] >= header.vertCount ||
                !ValidNeighbour(poly.neis[j], header.polyCount)) {
                return false;
            }
        }

        if (offMesh) {
            continue;
        }

        const dtPolyDetail detail = ReadAt<dtPolyDetail>(
            data, layout.detailMeshes + static_cast<uint64>(i) * sizeof(dtPolyDetail));
        if (uint64{detail.vertBase} + detail.vertCount >
                static_cast<uint64>(header.detailVertCount) ||
            uint64{detail.triBase} + detail.triCount > static_cast<uint64>(header.detailTriCount)) {
            return false;
        }

        const uint32 corners = static_cast<uint32>(poly.vertCount) + detail.vertCount;
        for (uint32 t = 0; t < detail.triCount; ++t) {
            const uint64 at = layout.detailTris + (uint64{detail.triBase} + t) * DetailTriBytes;
            for (uint64 k = 0; k < 3; ++k) {
                if (data[at + k] >= corners) {
                    return false;
                }
            }
        }
    }

    for (int i = 0; i < header.bvNodeCount; ++i) {
        const dtBVNode node =
            ReadAt<dtBVNode>(data, layout.bvTree + static_cast<uint64>(i) * sizeof(dtBVNode));
        if (node.i >= 0) {
            if (node.i >= header.offMeshBase) {
                return false;
            }
        } else if (static_cast<int64>(i) - static_cast<int64>(node.i) > header.bvNodeCount) {
            return false;
        }
    }

    for (int i = 0; i < header.offMeshConCount; ++i) {
        const dtOffMeshConnection connection = ReadAt<dtOffMeshConnection>(
            data, layout.offMeshCons + static_cast<uint64>(i) * sizeof(dtOffMeshConnection));
        if (connection.poly < header.offMeshBase || connection.poly >= header.polyCount ||
            !FiniteFloats(connection.pos, 6) || !Finite(connection.rad) || connection.rad < 0.0f) {
            return false;
        }
    }

    return true;
}

bool BoxBefore(const Box<double>& a, const Box<double>& b) noexcept {
    const double left[6] = {a.min.x, a.min.y, a.min.z, a.max.x, a.max.y, a.max.z};
    const double right[6] = {b.min.x, b.min.y, b.min.z, b.max.x, b.max.y, b.max.z};
    for (int i = 0; i < 6; ++i) {
        if (left[i] != right[i]) {
            return left[i] < right[i];
        }
    }

    return false;
}

bool CoordBefore(const NavTileCoord& a, const NavTileCoord& b) noexcept {
    return a.y != b.y ? a.y < b.y : a.x < b.x;
}

bool FiniteBox(const Box<double>& box) noexcept {
    return math::IsFinite(box.min.x) && math::IsFinite(box.min.y) && math::IsFinite(box.min.z) &&
           math::IsFinite(box.max.x) && math::IsFinite(box.max.y) && math::IsFinite(box.max.z) &&
           box.min.x <= box.max.x && box.min.y <= box.max.y && box.min.z <= box.max.z;
}

Result<NavLevelData> Corrupt() noexcept {
    return Result<NavLevelData>::Failure(ErrorCode::CorruptData);
}

// agent 항목 하나를 읽는다(검사 포함). 실패: CorruptData·OutOfMemory.
ErrorCode ReadAgent(ByteReader& reader, NavLevelAgent& agent) noexcept {
    uint32 nameBytes = 0;
    Span<const uint8> name;
    if (!reader.U32(nameBytes) || nameBytes > NavMaxAgentNameBytes ||
        !reader.Bytes(nameBytes, name)) {
        return ErrorCode::CorruptData;
    }

    agent.name = StringView(reinterpret_cast<const char*>(name.Data()), name.Size());
    Span<const uint8> fingerprint;
    if (!reader.Bytes(ContentHash::Bytes, fingerprint)) {
        return ErrorCode::CorruptData;
    }

    memcpy(agent.fingerprint.bytes, fingerprint.Data(), ContentHash::Bytes);
    if (!reader.F64(agent.origin.x) || !reader.F64(agent.origin.y) || !reader.F64(agent.origin.z) ||
        !reader.F32(agent.tileWidth) || !reader.F32(agent.minHeight) ||
        !reader.F32(agent.maxHeight)) {
        return ErrorCode::CorruptData;
    }

    if (!math::IsFinite(agent.origin.x) || !math::IsFinite(agent.origin.y) ||
        !math::IsFinite(agent.origin.z) || !Finite(agent.tileWidth) || agent.tileWidth <= 0.0f ||
        !Finite(agent.minHeight) || !Finite(agent.maxHeight) || agent.minHeight > agent.maxHeight) {
        return ErrorCode::CorruptData;
    }

    uint32 boxCount = 0;
    if (!reader.U32(boxCount) || boxCount > NavMaxLevelBoxes) {
        return ErrorCode::CorruptData;
    }

    if (!agent.boxes.TryReserve(boxCount)) {
        return ErrorCode::OutOfMemory;
    }

    for (uint32 i = 0; i < boxCount; ++i) {
        Box<double> box;
        if (!reader.F64(box.min.x) || !reader.F64(box.min.y) || !reader.F64(box.min.z) ||
            !reader.F64(box.max.x) || !reader.F64(box.max.y) || !reader.F64(box.max.z) ||
            !FiniteBox(box) || (i > 0 && !BoxBefore(agent.boxes[i - 1], box))) {
            return ErrorCode::CorruptData;
        }

        (void)agent.boxes.TryPushBack(box);
    }

    uint32 tileCount = 0;
    if (!reader.U32(tileCount)) {
        return ErrorCode::CorruptData;
    }

    for (uint32 i = 0; i < tileCount; ++i) {
        NavLevelTile tile;
        int32 layer = 0;
        uint32 byteCount = 0;
        if (!reader.I32(tile.coord.x) || !reader.I32(tile.coord.y) || !reader.I32(layer) ||
            !reader.U32(byteCount) || layer != 0 || byteCount > NavMaxTileBytes ||
            !reader.Bytes(byteCount, tile.bytes)) {
            return ErrorCode::CorruptData;
        }

        if ((i > 0 && !CoordBefore(agent.tiles[i - 1].coord, tile.coord)) ||
            !ValidTile(tile.bytes, tile.coord)) {
            return ErrorCode::CorruptData;
        }

        if (!agent.tiles.TryPushBack(tile)) {
            return ErrorCode::OutOfMemory;
        }
    }

    return ErrorCode::None;
}

// navmesh tile 하나를 정규형(link 영역·firstLink 0)으로 쓴다.
bool WriteTile(ByteWriter& writer, const dtMeshTile& tile) noexcept {
    const dtMeshHeader& header = *tile.header;
    const TileLayout layout = LayoutOf(header);
    if (layout.total != static_cast<uint64>(tile.dataSize) || layout.total > NavMaxTileBytes) {
        return false;
    }

    if (!writer.I32(header.x) || !writer.I32(header.y) || !writer.I32(header.layer) ||
        !writer.U32(static_cast<uint32>(layout.total))) {
        return false;
    }

    const uint8* data = tile.data;
    if (!writer.Bytes(data, static_cast<usize>(layout.polys))) {
        return false;
    }

    for (int i = 0; i < header.polyCount; ++i) {
        dtPoly poly = ReadAt<dtPoly>(data, layout.polys + static_cast<uint64>(i) * sizeof(dtPoly));
        poly.firstLink = 0;
        if (!writer.Bytes(&poly, sizeof(poly))) {
            return false;
        }
    }

    // 다각형 뒤 맞춤 byte와 link 영역은 0이다(link는 addTile이 채운다).
    const uint64 zeros = layout.detailMeshes - layout.polys -
                         uint64{sizeof(dtPoly)} * static_cast<uint64>(header.polyCount);
    for (uint64 i = 0; i < zeros; ++i) {
        const uint8 zero = 0;
        if (!writer.Bytes(&zero, 1)) {
            return false;
        }
    }

    return writer.Bytes(data + layout.detailMeshes,
                        static_cast<usize>(layout.total - layout.detailMeshes));
}

} // namespace

NavLevelData::NavLevelData() noexcept : agents_(NavigationAllocator()) {
}

Result<NavLevelData> NavLevelData::Open(Span<const uint8> bytes) noexcept {
    if (bytes.Size() > NavMaxLevelDataBytes) {
        return Corrupt();
    }

    ByteReader reader(bytes);
    Span<const uint8> magic;
    uint32 format = 0;
    uint32 detour = 0;
    uint32 layout = 0;
    uint32 agentCount = 0;
    if (!reader.Bytes(sizeof(LevelDataMagic), magic) ||
        memcmp(magic.Data(), LevelDataMagic, sizeof(LevelDataMagic)) != 0 || !reader.U32(format) ||
        !reader.U32(detour) || !reader.U32(layout)) {
        return Corrupt();
    }

    if (format != NavLevelDataVersion || detour != static_cast<uint32>(DT_NAVMESH_VERSION) ||
        layout != NavDetourLayoutKey) {
        return Result<NavLevelData>::Failure(ErrorCode::Unsupported);
    }

    if (!reader.U32(agentCount) || agentCount > NavMaxSupportedAgents) {
        return Corrupt();
    }

    NavLevelData data;
    if (!data.agents_.TryReserve(agentCount)) {
        return Result<NavLevelData>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 i = 0; i < agentCount; ++i) {
        (void)data.agents_.TryPushBack(NavLevelAgent());
        if (const ErrorCode error = ReadAgent(reader, data.agents_[i]); error != ErrorCode::None) {
            return Result<NavLevelData>::Failure(error);
        }
    }

    if (!reader.AtEnd()) {
        return Corrupt();
    }

    return Result<NavLevelData>::Success(Move(data));
}

NavLevelDataWriter::NavLevelDataWriter() noexcept : body_(NavigationAllocator()) {
}

Result<void> NavLevelDataWriter::AddAgent(const NavMesh& navMesh, StringView agentName,
                                          Span<const Box<double>> boxes, NamePool* names) noexcept {
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    if (state == nullptr || state->mesh == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (agentName.ByteCount() > NavMaxAgentNameBytes) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation level data rejected: the agent name is {Bytes} bytes (limit "
                     "{Limit})",
                     agentName.ByteCount(), NavMaxAgentNameBytes);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (agentCount_ >= NavMaxSupportedAgents || boxes.Size() > NavMaxLevelBoxes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (const Box<double>& box : boxes) {
        if (!FiniteBox(box)) {
            Log::Warning(navigation::LogNavigation,
                         "Navigation level data rejected: a level bounds box is empty or not "
                         "finite");
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    Result<ContentHash> fingerprint =
        NavBuildFingerprint(state->agent, state->generation, state->areas, names);
    if (!fingerprint) {
        return Result<void>::Failure(fingerprint.Error());
    }

    // 상자는 정렬하고, tile은 상자마다의 빌드 tile 범위 합(중복 없이 (y, x) 순서)이다.
    Array<Box<double>> sorted(NavigationAllocator());
    Array<NavTileCoord> coords(NavigationAllocator());
    if (!sorted.TryAppend(boxes)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    algo::Sort(sorted.View(), &BoxBefore);
    const double tileWidth = static_cast<double>(state->plan.tileWidth);
    for (const Box<double>& box : sorted) {
        const navigation::NavBoundsTiles range = navigation::TilesOf(box, state->origin, tileWidth);
        for (double ty = range.firstY; ty <= range.lastY; ty += 1.0) {
            for (double tx = range.firstX; tx <= range.lastX; tx += 1.0) {
                const int x = static_cast<int>(tx);
                const int y = static_cast<int>(ty);
                if (state->mesh->getTileAt(x, y, 0) == nullptr) {
                    continue;
                }

                if (!coords.TryPushBack(NavTileCoord{x, y})) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }
        }
    }

    algo::Sort(coords.View(), &CoordBefore);
    usize unique = 0;
    for (usize i = 0; i < coords.Size(); ++i) {
        if (unique == 0 || CoordBefore(coords[unique - 1], coords[i])) {
            coords[unique++] = coords[i];
        }
    }

    (void)coords.TryResize(unique);
    const usize before = body_.Size();
    ByteWriter writer(body_);
    bool written = writer.U32(static_cast<uint32>(agentName.ByteCount())) &&
                   writer.Bytes(agentName.Data(), agentName.ByteCount()) &&
                   writer.Bytes(fingerprint.Value().bytes, ContentHash::Bytes) &&
                   writer.F64(state->origin.x) && writer.F64(state->origin.y) &&
                   writer.F64(state->origin.z) && writer.F32(state->plan.tileWidth) &&
                   writer.F32(state->plan.minHeight) && writer.F32(state->plan.maxHeight) &&
                   writer.U32(static_cast<uint32>(sorted.Size()));
    for (usize i = 0; written && i < sorted.Size(); ++i) {
        const Box<double>& box = sorted[i];
        written = writer.F64(box.min.x) && writer.F64(box.min.y) && writer.F64(box.min.z) &&
                  writer.F64(box.max.x) && writer.F64(box.max.y) && writer.F64(box.max.z);
    }

    written = written && writer.U32(static_cast<uint32>(coords.Size()));
    for (usize i = 0; written && i < coords.Size(); ++i) {
        written = WriteTile(writer, *state->mesh->getTileAt(coords[i].x, coords[i].y, 0));
    }

    if (!written || body_.Size() > NavMaxLevelDataBytes) {
        (void)body_.TryResize(before);
        return Result<void>::Failure(written ? ErrorCode::CapacityExceeded
                                             : ErrorCode::OutOfMemory);
    }

    ++agentCount_;
    return Result<void>::Success();
}

Result<Array<uint8>> NavLevelDataWriter::Finish() noexcept {
    Array<uint8> out(NavigationAllocator());
    ByteWriter writer(out);
    if (!writer.Bytes(LevelDataMagic, sizeof(LevelDataMagic)) || !writer.U32(NavLevelDataVersion) ||
        !writer.U32(static_cast<uint32>(DT_NAVMESH_VERSION)) || !writer.U32(NavDetourLayoutKey) ||
        !writer.U32(agentCount_) || !writer.Bytes(body_.Data(), body_.Size())) {
        return Result<Array<uint8>>::Failure(ErrorCode::OutOfMemory);
    }

    body_.Clear();
    agentCount_ = 0;
    return Result<Array<uint8>>::Success(Move(out));
}

Result<ContentHash> NavBuildFingerprint(const NavAgentSettings& agent,
                                        const NavMeshGenerationSettings& generation,
                                        const NavAreaTable& areas, NamePool* names) noexcept {
    // 지문 입력은 고정 길이 값과 길이 붙은 이름 글자다(같은 설정이면 같은 byte).
    Array<uint8> input(NavigationAllocator());
    ByteWriter writer(input);
    bool written = writer.U32(NavTileBuildVersion) && writer.F32(agent.radius) &&
                   writer.F32(agent.height) && writer.F32(agent.maxStepHeight) &&
                   writer.F32(agent.maxSlope) && writer.F32(generation.tileSize) &&
                   writer.F32(generation.cellSize) && writer.F32(generation.cellHeight) &&
                   writer.F32(generation.minRegionArea) && writer.F32(generation.mergeRegionSize) &&
                   writer.F32(generation.maxSimplificationError) &&
                   writer.U32(static_cast<uint32>(generation.partitioning));
    for (usize area = 0; written && area < NavMaxAreas; ++area) {
        if (!areas.IsDefined(area)) {
            written = writer.U32(0);
            continue;
        }

        StringView text;
        Result<NameLease> lease = Result<NameLease>::Failure(ErrorCode::NotFound);
        const Name name = areas.Definition(area).name;
        if (names != nullptr && !name.IsNone()) {
            lease = names->Acquire(name);
            if (!lease) {
                return Result<ContentHash>::Failure(lease.Error());
            }

            text = lease.Value().View();
        }

        written = writer.U32(1) && writer.U32(static_cast<uint32>(text.ByteCount())) &&
                  writer.Bytes(text.Data(), text.ByteCount()) && writer.U32(areas.Flags(area));
    }

    if (!written) {
        return Result<ContentHash>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<ContentHash>::Success(ContentHasher::Hash(input.View()));
}

} // namespace rocks
