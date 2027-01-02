// 레벨 navigation 데이터 쓰기·열기·검사·지문(Docs/Design/Navigation 5.3절 NV5a).
#include <Navigation/NavLevelData.h>

#include "NavBoxOrder.h"
#include "NavBoundsTiles.h"
#include "NavBuildLimits.h"
#include "NavLevelDataFormat.h"
#include "NavMeshState.h"
#include "NavTileCanonical.h"
#include "NavTileSurface.h"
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
// 바깥 변 neis의 방향 칸이다(DT_EXT_LINK 아래 byte).
constexpr unsigned short ExtLinkDirectionMask = 0xff;
// Detour 이웃 tile 방향 수다(0–7).
constexpr unsigned short ExtLinkDirections = 8;
// detail 삼각형 한 개의 byte 수다(꼭짓점 색인 셋 + flag).
constexpr usize DetailTriBytes = 4;
// off-mesh 연결 끝점이 같은 tile이라는 side 값이다(Detour classifyOffMeshPoint 0xff).
constexpr unsigned char OffMeshSideInside = 0xff;
// off-mesh 다각형의 정점 수다(시작·끝).
constexpr int OffMeshPolyVerts = 2;
// 지면 정점 하한이다(지면 다각형 하나 — 삼각형).
constexpr int64 MinGroundVerts = 3;
// BV 양자화 좌표 상한이다(Detour BV 노드는 unsigned short — queryPolygonsInTile이 상한 쪽을
// qfac × 범위 + 1로 변환하므로 65535보다 하나 작다).
constexpr double BvQuantizedMax = 65534.0;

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

// 다각형 하나의 변 neis 값을 본다(5.3절 — 안쪽 이웃은 지면 다각형 번호 + 1).
bool ValidNeighbour(unsigned short nei, int groundPolyCount) noexcept {
    if (nei == 0) {
        return true;
    }

    if ((nei & DT_EXT_LINK) != 0) {
        const unsigned short direction = nei & ExtLinkDirectionMask;
        return direction < ExtLinkDirections || direction == ExtLinkDirectionMask;
    }

    return nei <= groundPolyCount;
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

    // 지면 다각형·link가 하나 이상이다(addTile은 links[maxLinkCount − 1]에 쓴다 — upstream
    // dtCreateNavMeshData는 빈 tile을 만들지 않고, Rocks 빌드는 다각형 없는 tile을 만들지 않는다).
    // poly 번호가 poly ref bit에 든다. off-mesh 연결은 지면 다각형 뒤 다각형이다(6.3.1절 — 내보낸
    // 정점은 연결 끝점인 정규형이다).
    if (header.polyCount < 1 || header.offMeshBase < 1 || header.maxLinkCount < 1 ||
        static_cast<uint64>(header.polyCount) > (uint64{1} << DT_POLY_BITS)) {
        return false;
    }

    if (!FiniteFloats(header.bmin, 3) || !FiniteFloats(header.bmax, 3) ||
        !Finite(header.bvQuantFactor) || header.bvQuantFactor <= 0.0f ||
        !Finite(header.walkableHeight) || !Finite(header.walkableRadius) ||
        !Finite(header.walkableClimb)) {
        return false;
    }

    // BV 양자화 좌표가 unsigned short에 든다(질의의 float → 정수 변환).
    for (int axis = 0; axis < 3; ++axis) {
        if (header.bmin[axis] > header.bmax[axis] ||
            (static_cast<double>(header.bmax[axis]) - static_cast<double>(header.bmin[axis])) *
                    static_cast<double>(header.bvQuantFactor) >
                BvQuantizedMax) {
            return false;
        }
    }

    // 지면 다각형마다 detail이 있고 off-mesh 다각형은 그 뒤다. BV 노드는 지면 다각형 × 2개까지다.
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

    // off-mesh 다각형은 dtCreateNavMeshData 배치 그대로다: 정점은 지면 정점 뒤 연결마다 둘(붙이기가
    // 그 정점만 고쳐 쓰므로 지면 정점을 가리키면 안 된다), 이웃은 없다(질의가 안쪽 이웃 색인을 범위
    // 검사 없이 읽는다).
    const int64 groundVerts =
        static_cast<int64>(header.vertCount) - int64{OffMeshPolyVerts} * header.offMeshConCount;
    if (groundVerts < MinGroundVerts) {
        return false;
    }

    for (int i = header.offMeshBase; i < header.polyCount; ++i) {
        const dtPoly poly =
            ReadAt<dtPoly>(data, layout.polys + static_cast<uint64>(i) * sizeof(dtPoly));
        const int64 first = groundVerts + int64{OffMeshPolyVerts} * (i - header.offMeshBase);
        if (poly.getType() != DT_POLYTYPE_OFFMESH_CONNECTION ||
            poly.vertCount != OffMeshPolyVerts || poly.verts[0] != first ||
            poly.verts[1] != first + 1) {
            return false;
        }

        for (int j = 0; j < DT_VERTS_PER_POLYGON; ++j) {
            if (poly.neis[j] != 0) {
                return false;
            }
        }
    }

    for (int i = 0; i < header.offMeshConCount; ++i) {
        const dtOffMeshConnection con = ReadAt<dtOffMeshConnection>(
            data, layout.offMeshCons + static_cast<uint64>(i) * sizeof(dtOffMeshConnection));
        if (con.poly != header.offMeshBase + i || !FiniteFloats(con.pos, 6) || !Finite(con.rad) ||
            con.rad < 0.0f || (con.flags & ~DT_OFFMESH_CON_BIDIR) != 0 ||
            (con.side >= ExtLinkDirections && con.side != OffMeshSideInside)) {
            return false;
        }
    }

    for (int i = 0; i < header.offMeshBase; ++i) {
        const dtPoly poly =
            ReadAt<dtPoly>(data, layout.polys + static_cast<uint64>(i) * sizeof(dtPoly));
        if (poly.getType() != DT_POLYTYPE_GROUND || poly.vertCount < 3 ||
            poly.vertCount > DT_VERTS_PER_POLYGON) {
            return false;
        }

        // 퇴화 변(같은 정점 둘)은 바깥 변 portal 계산이 0으로 나눈다.
        for (int j = 0; j < poly.vertCount; ++j) {
            const unsigned short next = poly.verts[(j + 1) % poly.vertCount];
            if (poly.verts[j] >= header.vertCount || poly.verts[j] == next ||
                !ValidNeighbour(poly.neis[j], header.offMeshBase)) {
                return false;
            }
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

    return true;
}

bool SameLevelBox(const Box<double>& a, const Box<double>& b) noexcept {
    return !navigation::BoxComesBefore(a, b) && !navigation::BoxComesBefore(b, a);
}

bool FiniteBox(const Box<double>& box) noexcept {
    return math::IsFinite(box.min.x) && math::IsFinite(box.min.y) && math::IsFinite(box.min.z) &&
           math::IsFinite(box.max.x) && math::IsFinite(box.max.y) && math::IsFinite(box.max.z) &&
           box.min.x <= box.max.x && box.min.y <= box.max.y && box.min.z <= box.max.z;
}

Result<NavLevelData> Corrupt() noexcept {
    return Result<NavLevelData>::Failure(ErrorCode::CorruptData);
}

// 판 format의 agent 항목 하나를 읽는다(tile 내용은 보지 않는다). 실패: CorruptData·OutOfMemory.
ErrorCode ReadAgent(ByteReader& reader, uint32 format, NavLevelAgent& agent) noexcept {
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

    const bool canHaveSurfaces = format > NavOldestLevelDataVersion;
    uint32 hasSurfaces = 0;
    if (canHaveSurfaces && (!reader.U32(hasSurfaces) || hasSurfaces > 1)) {
        return ErrorCode::CorruptData;
    }

    agent.hasSurfaces = hasSurfaces != 0;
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
            !FiniteBox(box) || (i > 0 && !navigation::BoxComesBefore(agent.boxes[i - 1], box))) {
            return ErrorCode::CorruptData;
        }

        (void)agent.boxes.TryPushBack(box);
    }

    uint32 streamedCount = 0;
    if (!reader.U32(streamedCount) || streamedCount > navigation::NavMaxTiles) {
        return ErrorCode::CorruptData;
    }

    // 손상된 수로 크게 잡지 않게 읽은 만큼만 늘린다.
    for (uint32 i = 0; i < streamedCount; ++i) {
        NavTileCoord coord;
        if (!reader.I32(coord.x) || !reader.I32(coord.y) ||
            (i > 0 && !navigation::TileCoordBefore(agent.streamed[i - 1], coord))) {
            return ErrorCode::CorruptData;
        }

        if (!agent.streamed.TryPushBack(coord)) {
            return ErrorCode::OutOfMemory;
        }
    }

    uint32 tileCount = 0;
    if (!reader.U32(tileCount) || tileCount > navigation::NavMaxTiles) {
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

        uint32 surfaceCount = 0;
        if (canHaveSurfaces && (!reader.U32(surfaceCount) || surfaceCount > NavMaxTileBytes ||
                                (surfaceCount > 0 && !agent.hasSurfaces) ||
                                !reader.Bytes(surfaceCount, tile.surface))) {
            return ErrorCode::CorruptData;
        }

        if (i > 0 && !navigation::TileCoordBefore(agent.tiles[i - 1].coord, tile.coord)) {
            return ErrorCode::CorruptData;
        }

        if (!agent.tiles.TryPushBack(tile)) {
            return ErrorCode::OutOfMemory;
        }
    }

    return ErrorCode::None;
}

bool ValidKind(uint32 kind) noexcept {
    return kind <= static_cast<uint32>(NavLevelDataKind::Cell);
}

// 종류에 맞는 내용인지다(8.3절).
bool MatchesKind(NavLevelDataKind kind, Span<const NavLevelAgent> agents) noexcept {
    if (kind != NavLevelDataKind::Whole && agents.IsEmpty()) {
        return false;
    }

    for (const NavLevelAgent& agent : agents) {
        const bool matches =
            kind == NavLevelDataKind::Main
                ? agent.tiles.IsEmpty()
                : agent.streamed.IsEmpty() && (kind == NavLevelDataKind::Whole ||
                                               (agent.boxes.IsEmpty() && !agent.tiles.IsEmpty()));
        if (!matches) {
            return false;
        }
    }

    return true;
}

// navmesh tile 하나를 정규형(link 영역·firstLink 0)으로 쓴다.
bool WriteTile(navigation::NavByteWriter& writer, const dtMeshTile& tile,
               Array<float>& verts) noexcept {
    const dtMeshHeader& header = *tile.header;
    const TileLayout layout = LayoutOf(header);
    if (layout.total != static_cast<uint64>(tile.dataSize) || layout.total > NavMaxTileBytes) {
        return false;
    }

    if (!navigation::WriteLevelDataTile(writer, NavTileCoord{header.x, header.y},
                                        static_cast<uint32>(layout.total))) {
        return false;
    }

    // off-mesh 정점은 연결 끝점으로 되돌린다(6.2절 ND28 정규형).
    const uint8* data = tile.data;
    if (navigation::CanonicalTileVerts(tile, verts) != ErrorCode::None) {
        return false;
    }

    const uint64 vertBytes = uint64{verts.Size()} * sizeof(float);
    if (!writer.Bytes(data, static_cast<usize>(layout.verts)) ||
        !writer.Bytes(verts.Data(), static_cast<usize>(vertBytes)) ||
        !writer.Bytes(data + layout.verts + vertBytes,
                      static_cast<usize>(layout.polys - layout.verts - vertBytes))) {
        return false;
    }

    for (int i = 0; i < header.polyCount; ++i) {
        // firstLink 0, smart link 다각형은 Null(6.11절 ND49).
        dtPoly poly;
        navigation::CanonicalTilePoly(tile, i, poly);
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

namespace navigation {

bool WriteLevelDataHeader(NavByteWriter& writer, NavLevelDataKind kind,
                          uint32 agentCount) noexcept {
    return writer.Bytes(LevelDataMagic, sizeof(LevelDataMagic)) &&
           writer.U32(NavLevelDataVersion) && writer.U32(static_cast<uint32>(DT_NAVMESH_VERSION)) &&
           writer.U32(NavDetourLayoutKey) && writer.U32(static_cast<uint32>(kind)) &&
           writer.U32(agentCount);
}

bool WriteLevelDataAgent(NavByteWriter& writer, const NavLevelAgentHead& head,
                         uint32 tileCount) noexcept {
    bool written = writer.U32(static_cast<uint32>(head.name.ByteCount())) &&
                   writer.Bytes(head.name.Data(), head.name.ByteCount()) &&
                   writer.Bytes(head.fingerprint.bytes, ContentHash::Bytes) &&
                   writer.F64(head.origin.x) && writer.F64(head.origin.y) &&
                   writer.F64(head.origin.z) && writer.F32(head.tileWidth) &&
                   writer.F32(head.minHeight) && writer.F32(head.maxHeight) &&
                   writer.U32(head.hasSurfaces ? 1u : 0u) &&
                   writer.U32(static_cast<uint32>(head.boxes.Size()));
    for (usize i = 0; written && i < head.boxes.Size(); ++i) {
        const Box<double>& box = head.boxes[i];
        written = writer.F64(box.min.x) && writer.F64(box.min.y) && writer.F64(box.min.z) &&
                  writer.F64(box.max.x) && writer.F64(box.max.y) && writer.F64(box.max.z);
    }

    written = written && writer.U32(static_cast<uint32>(head.streamed.Size()));
    for (usize i = 0; written && i < head.streamed.Size(); ++i) {
        written = writer.I32(head.streamed[i].x) && writer.I32(head.streamed[i].y);
    }

    return written && writer.U32(tileCount);
}

bool WriteLevelDataTile(NavByteWriter& writer, NavTileCoord coord, uint32 byteCount) noexcept {
    constexpr int32 Layer = 0;
    return writer.I32(coord.x) && writer.I32(coord.y) && writer.I32(Layer) && writer.U32(byteCount);
}

bool WriteLevelDataSurface(NavByteWriter& writer, Span<const uint8> surface) noexcept {
    return writer.U32(static_cast<uint32>(surface.Size())) &&
           writer.Bytes(surface.Data(), surface.Size());
}

} // namespace navigation

NavLevelData::NavLevelData() noexcept : agents_(NavigationAllocator()) {
}

Result<NavLevelData> NavLevelData::Open(Span<const uint8> bytes) noexcept {
    Result<NavLevelData> opened = OpenFrame(bytes);
    if (!opened) {
        return opened;
    }

    for (const NavLevelAgent& agent : opened.Value().Agents()) {
        for (const NavLevelTile& tile : agent.tiles) {
            if (!IsTileValid(tile)) {
                return Corrupt();
            }
        }
    }

    return opened;
}

bool NavLevelData::IsTileValid(const NavLevelTile& tile) noexcept {
    return tile.bytes.IsEmpty() ? !tile.surface.IsEmpty() : ValidTile(tile.bytes, tile.coord);
}

Result<NavLevelData> NavLevelData::OpenFrame(Span<const uint8> bytes) noexcept {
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

    if (format < NavOldestLevelDataVersion || format > NavLevelDataVersion ||
        detour != static_cast<uint32>(DT_NAVMESH_VERSION) || layout != NavDetourLayoutKey) {
        return Result<NavLevelData>::Failure(ErrorCode::Unsupported);
    }

    uint32 kind = 0;
    if (!reader.U32(kind) || !ValidKind(kind) || !reader.U32(agentCount) ||
        agentCount > NavMaxSupportedAgents) {
        return Corrupt();
    }

    NavLevelData data;
    data.kind_ = static_cast<NavLevelDataKind>(kind);
    if (!data.agents_.TryReserve(agentCount)) {
        return Result<NavLevelData>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 i = 0; i < agentCount; ++i) {
        (void)data.agents_.TryPushBack(NavLevelAgent());
        if (const ErrorCode error = ReadAgent(reader, format, data.agents_[i]);
            error != ErrorCode::None) {
            return Result<NavLevelData>::Failure(error);
        }

        // 붙이기는 agent를 이름으로 찾으므로 같은 이름 둘은 손상이다.
        for (uint32 j = 0; j < i; ++j) {
            if (data.agents_[j].name == data.agents_[i].name) {
                return Corrupt();
            }
        }
    }

    if (!reader.AtEnd() || !MatchesKind(data.kind_, data.agents_.View())) {
        return Corrupt();
    }

    return Result<NavLevelData>::Success(Move(data));
}

NavLevelDataWriter::NavLevelDataWriter() noexcept : body_(NavigationAllocator()) {
}

Result<void> NavLevelDataWriter::AddAgent(const NavMesh& navMesh, StringView agentName,
                                          Span<const Box<double>> boxes, NamePool* names,
                                          bool withSurfaces) noexcept {
    return WriteAgent(navMesh, nullptr, Span<const NavTileCoord>(), agentName, boxes, names,
                      withSurfaces);
}

Result<void> NavLevelDataWriter::AddAgentReplacing(const NavMesh& navMesh,
                                                   const NavMesh& replacement,
                                                   Span<const NavTileCoord> replaced,
                                                   StringView agentName,
                                                   Span<const Box<double>> boxes, NamePool* names,
                                                   bool withSurfaces) noexcept {
    return WriteAgent(navMesh, &replacement, replaced, agentName, boxes, names, withSurfaces);
}

Result<void> NavLevelDataWriter::WriteAgent(const NavMesh& navMesh, const NavMesh* replacement,
                                            Span<const NavTileCoord> replaced, StringView agentName,
                                            Span<const Box<double>> boxes, NamePool* names,
                                            bool withSurfaces) noexcept {
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    if (state == nullptr || state->mesh == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const NavMesh::State* other = nullptr;
    if (replacement != nullptr) {
        const NavMesh::State* otherState = NavMeshInternal::StateOf(*replacement);
        if (otherState == nullptr || otherState->mesh == nullptr) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        if (!(otherState->origin == state->origin) ||
            otherState->plan.tileWidth != state->plan.tileWidth) {
            Log::Warning(navigation::LogNavigation,
                         "Navigation level data rejected: the replaced tiles were built for "
                         "another tile grid");
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        other = otherState;
    }

    // 좌표의 tile과 표면을 가진 navmesh다.
    auto sourceOf = [&](NavTileCoord coord) noexcept -> const NavMesh::State& {
        const bool replaces =
            other != nullptr &&
            algo::BinarySearch(replaced, coord, &navigation::TileCoordBefore) != algo::NotFound;
        return replaces ? *other : *state;
    };

    // 좌표의 tile이다(없으면 null).
    auto tileAt = [&](NavTileCoord coord) noexcept -> const dtMeshTile* {
        return sourceOf(coord).mesh->getTileAt(coord.x, coord.y, 0);
    };

    // 좌표의 표면이다(없거나 담지 않으면 null).
    auto surfaceAt = [&](NavTileCoord coord) noexcept -> const navigation::NavTileSurface* {
        const auto* found =
            withSurfaces ? sourceOf(coord).surfaces.Find(navigation::TileKeyOf(coord)) : nullptr;
        return found != nullptr ? found->Get() : nullptr;
    };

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

    // 같은 상자(복제한 경계 volume)는 하나만 쓴다(읽기는 엄격한 증가 순서를 요구한다).
    algo::Sort(sorted.View(), &navigation::BoxComesBefore);
    usize distinct = 0;
    for (usize i = 0; i < sorted.Size(); ++i) {
        if (distinct == 0 || !SameLevelBox(sorted[distinct - 1], sorted[i])) {
            sorted[distinct++] = sorted[i];
        }
    }

    (void)sorted.TryResize(distinct);
    const double tileWidth = static_cast<double>(state->plan.tileWidth);
    const double border = navigation::TileBorder(state->plan);
    for (const Box<double>& box : sorted) {
        const navigation::NavBoundsTiles range = navigation::TilesOf(box, state->origin, tileWidth);
        if (!navigation::TileRangeInLimits(range, tileWidth, border)) {
            Log::Warning(navigation::LogNavigation,
                         "Navigation level data rejected: a level bounds box reaches farther than "
                         "{Limit} cm from the navmesh origin",
                         navigation::NavMaxRecastCoordinate);
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        for (double ty = range.firstY; ty <= range.lastY; ty += 1.0) {
            for (double tx = range.firstX; tx <= range.lastX; tx += 1.0) {
                const int x = static_cast<int>(tx);
                const int y = static_cast<int>(ty);
                const navigation::NavTileSurface* surface = surfaceAt(NavTileCoord{x, y});
                if (tileAt(NavTileCoord{x, y}) == nullptr && surface == nullptr) {
                    continue;
                }

                // 항목은 높이 범위를 agent마다 하나만 담는다.
                if (surface != nullptr && (surface->minHeight != state->plan.minHeight ||
                                           surface->maxHeight != state->plan.maxHeight)) {
                    Log::Warning(navigation::LogNavigation,
                                 "Navigation level data rejected: the surface of tile ({X}, {Y}) "
                                 "was built for another height range",
                                 x, y);
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                if (!coords.TryPushBack(NavTileCoord{x, y})) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }
        }
    }

    algo::Sort(coords.View(), &navigation::TileCoordBefore);
    usize unique = 0;
    for (usize i = 0; i < coords.Size(); ++i) {
        if (unique == 0 || navigation::TileCoordBefore(coords[unique - 1], coords[i])) {
            coords[unique++] = coords[i];
        }
    }

    (void)coords.TryResize(unique);
    const usize before = body_.Size();
    navigation::NavByteWriter writer(body_);
    navigation::NavLevelAgentHead head;
    head.name = agentName;
    head.fingerprint = fingerprint.Value();
    head.origin = state->origin;
    head.tileWidth = state->plan.tileWidth;
    head.minHeight = state->plan.minHeight;
    head.maxHeight = state->plan.maxHeight;
    head.hasSurfaces = withSurfaces;
    head.boxes = sorted.View();
    bool written =
        navigation::WriteLevelDataAgent(writer, head, static_cast<uint32>(coords.Size()));
    Array<float> verts(NavigationAllocator());
    for (usize i = 0; written && i < coords.Size(); ++i) {
        const dtMeshTile* tile = tileAt(coords[i]);
        const navigation::NavTileSurface* surface = surfaceAt(coords[i]);
        written = (tile != nullptr ? WriteTile(writer, *tile, verts)
                                   : navigation::WriteLevelDataTile(writer, coords[i], 0)) &&
                  navigation::WriteLevelDataSurface(
                      writer, surface != nullptr ? surface->packed.View() : Span<const uint8>());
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
    navigation::NavByteWriter writer(out);
    if (!navigation::WriteLevelDataHeader(writer, NavLevelDataKind::Whole, agentCount_) ||
        !writer.Bytes(body_.Data(), body_.Size())) {
        return Result<Array<uint8>>::Failure(ErrorCode::OutOfMemory);
    }

    body_.Clear();
    agentCount_ = 0;
    return Result<Array<uint8>>::Success(Move(out));
}

Result<ContentHash> NavBuildFingerprint(const NavAgentSettings& agent,
                                        const NavMeshGenerationSettings& generation,
                                        const NavAreaTable& areas, NamePool* names) noexcept {
    // area 이름 글자가 지문에 들어가므로 이름 pool이 있어야 한다(없으면 이름 바꿈을 놓친다).
    if (names == nullptr) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation build fingerprint needs a name pool to read the area names");
        return Result<ContentHash>::Failure(ErrorCode::InvalidArgument);
    }

    // 지문 입력은 고정 길이 값과 길이 붙은 이름 글자다(같은 설정이면 같은 byte). 빌드 고정 값도
    // 넣는다(바뀌면 NavTileBuildVersion을 올리지 않아도 무효가 된다).
    Array<uint8> input(NavigationAllocator());
    navigation::NavByteWriter writer(input);
    bool written = writer.U32(NavTileBuildVersion) &&
                   writer.U32(static_cast<uint32>(navigation::NavMaxVertsPerPoly)) &&
                   writer.F32(navigation::NavDetailSampleDistance) &&
                   writer.F32(navigation::NavDetailSampleMaxError) &&
                   writer.F32(navigation::NavMaxEdgeLengthWorld) &&
                   writer.U32(static_cast<uint32>(navigation::NavBorderPadding)) &&
                   writer.F64(navigation::NavMaxSpanHeight) && writer.F32(agent.radius) &&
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
        if (!name.IsNone()) {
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
