// 레벨 navigation 데이터 시험이다(Docs/Design/Navigation 5.3·5.5절 NV5a1): 쓰기 → 열기 왕복과
// 데이터만 있는 navmesh(tile byte·경로가 원래와 같음), 두 번 쓰기 byte 같음, 레벨 상자의 tile만,
// 같은 상자는 하나만, 지문(tile을 바꾸는 설정·area 이름만, 이름 pool 필수), 손상(모든 byte 변이 —
// 연 데이터는 붙이고 질의해도 안전, 고른 칸 변이 — link 없음·BV·detail·이웃·퇴화 변·양자화, 판,
// 길이), 재배치(다른 원점에서 경로가 같음, 정수배 아닌·너무 먼 원점 거부), tile 떼기와 되돌리기,
// tile 자리 키우기.
#include <Navigation/NavLevelData.h>
#include <Navigation/NavMeshTileBytes.h>
#include "NavTestGeometry.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Navigation/NavAgentSettings.h>
#include <Navigation/NavMeshGenerationSettings.h>
#include <math.h>
#include <string.h>

namespace rocks::test::nav_level_data_tests_file {

using nav_test_geometry::AddFloor;
using nav_test_geometry::Bounds;
using nav_test_geometry::PathQuery;
using nav_test_geometry::Succeeded;

namespace {

// 기본 tile 너비(cm — trunc(1000 / 19) × 19)다.
constexpr double DefaultTileWidth = 988.0;
// 재배치 경로 비교 허용치(cm — float 원점 상대 좌표의 반올림)다.
constexpr double RebaseTolerance = 0.5;
// Detour tile header의 4 byte 칸 번호다(dtMeshHeader 배치 — 시험은 Detour 헤더를 보지 않는다).
constexpr usize HeaderPolyCountField = 6;
constexpr usize HeaderVertCountField = 7;
constexpr usize HeaderMaxLinkCountField = 8;
constexpr usize HeaderDetailMeshCountField = 9;
constexpr usize HeaderDetailVertCountField = 10;
constexpr usize HeaderDetailTriCountField = 11;
constexpr usize HeaderBvNodeCountField = 12;
constexpr usize HeaderBoundsMinField = 18;
constexpr usize HeaderBoundsMaxField = 21;
constexpr usize HeaderBvQuantFactorField = 24;
// BV 양자화 좌표 상한이다(질의가 상한 쪽에 1을 더해 unsigned short로 바꾼다).
constexpr double BvQuantizedLimit = 65534.0;
// Detour tile header 크기(byte)다(4 byte 칸 25개).
constexpr usize DetourHeaderBytes = 100;
// Detour 구조 크기(byte — DT_POLYREF64 배치)다.
constexpr usize DetourVertBytes = 12;
constexpr usize DetourPolyBytes = 32;
constexpr usize DetourLinkBytes = 16;
constexpr usize DetourDetailBytes = 12;
constexpr usize DetourDetailTriBytes = 4;
constexpr usize DetourBvNodeBytes = 16;
// 다각형 안 칸 자리다(firstLink 4, verts 6 × 2, neis 6 × 2, flags 2, vertCount 1).
constexpr usize PolyVertsOffset = 4;
constexpr usize PolyNeisOffset = 16;
constexpr usize PolyVertCountOffset = 30;
// detail 안 정점 수·삼각형 시작 자리다.
constexpr usize DetailTriBaseOffset = 4;
constexpr usize DetailVertCountOffset = 8;
// BV 노드 안 색인 자리다.
constexpr usize BvNodeIndexOffset = 12;
// 바깥 변 표지(DT_EXT_LINK)와 없는 방향 8이다.
constexpr uint16 ExtLinkWithBadDirection = 0x8008;
// 너무 큰 BV 양자화 배수다(unsigned short 밖).
constexpr float HugeQuantFactor = 1.0e30f;

NavGeometry LevelGeometry() noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, -2500.0, -2500.0, 4500.0, 2500.0, 0.0);
    (void)nav_test_geometry::AddBox(geometry, 0.0, 0.0, 300.0, 0.0, 200.0);
    (void)nav_test_geometry::AddBox(geometry, 3100.0, -200.0, 250.0, 0.0, 120.0);
    return geometry;
}

const Box<double> LevelBounds[] = {Bounds(-2500.0, -2500.0, -200.0, 2500.0, 2500.0, 600.0),
                                   Bounds(2000.0, -1000.0, -200.0, 4500.0, 1500.0, 600.0)};

Result<NavMesh> BuildLevel() noexcept {
    return NavMeshBuilder::Build(LevelGeometry(), LevelBounds, NavAgentSettings{},
                                 NavMeshGenerationSettings{}, NavAreaTable());
}

Result<Array<uint8>> Write(const NavMesh& navMesh, Span<const Box<double>> boxes) noexcept {
    nav_test_geometry::AreaNames names;
    NavLevelDataWriter writer;
    if (Result<void> added = writer.AddAgent(navMesh, StringView(), boxes, &names.pool); !added) {
        return Result<Array<uint8>>::Failure(added.Error());
    }

    return writer.Finish();
}

// 데이터 agent 항목으로 navmesh를 만들고 모든 tile을 붙인다.
Result<NavMesh> Attach(const NavLevelAgent& agent, uint32 pool) noexcept {
    Result<NavMesh> made = NavMeshBuilder::CreateForLevelData(
        agent, NavAgentSettings{}, NavMeshGenerationSettings{}, NavAreaTable(), pool);
    if (!made) {
        return made;
    }

    for (usize i = 0; i < agent.tiles.Size(); ++i) {
        Result<NavTileData> tile = NavMeshBuilder::LevelTile(made.Value(), agent, i);
        if (!tile) {
            return Result<NavMesh>::Failure(tile.Error());
        }

        NavTileData tiles[] = {Move(tile.Value())};
        if (Result<void> committed = NavMeshBuilder::CommitTiles(made.Value(), tiles); !committed) {
            return Result<NavMesh>::Failure(committed.Error());
        }
    }

    return made;
}

bool SameBytes(const NavMesh& left, const NavMesh& right) noexcept {
    SystemAllocator allocator;
    Array<uint8> a(allocator);
    Array<uint8> b(allocator);
    if (!navigation::AppendTileBytes(left, a) || !navigation::AppendTileBytes(right, b) ||
        a.IsEmpty() || a.Size() != b.Size()) {
        return false;
    }

    return memcmp(a.Data(), b.Data(), a.Size()) == 0;
}

// 두 navmesh의 같은 질의 경로가 tolerance 안에서 같은지다.
bool SamePath(NavMesh& left, NavMesh& right, const Vec3d& start, const Vec3d& end,
              double tolerance) noexcept {
    const NavPathResult a = left.FindPath(PathQuery(start, end));
    const NavPathResult b = right.FindPath(PathQuery(start, end));
    if (!Succeeded(a) || !Succeeded(b) || a.path.points.Size() != b.path.points.Size()) {
        return false;
    }

    for (usize i = 0; i < a.path.points.Size(); ++i) {
        const Vec3d delta = a.path.points[i].location - b.path.points[i].location;
        if (math::Abs(delta.x) > tolerance || math::Abs(delta.y) > tolerance ||
            math::Abs(delta.z) > tolerance) {
            return false;
        }
    }

    return true;
}

uint32 ReadU32(const uint8* at) noexcept {
    uint32 value = 0;
    memcpy(&value, at, sizeof(value));
    return value;
}

// 첫 tile 데이터의 byte 자리다(연 보기의 포인터 차이).
usize FirstTileOffset(Span<const uint8> bytes) noexcept {
    Result<NavLevelData> opened = NavLevelData::Open(bytes);
    if (!opened || opened.Value().Agents().IsEmpty() ||
        opened.Value().Agents()[0].tiles.IsEmpty()) {
        return 0;
    }

    return static_cast<usize>(opened.Value().Agents()[0].tiles[0].bytes.Data() - bytes.Data());
}

void WriteU32(uint8* at, uint32 value) noexcept {
    memcpy(at, &value, sizeof(value));
}

// 첫 tile 안 배열 자리다(dtNavMesh::addTile 순서 — 여기 쓰는 배열 크기는 모두 4의 배수다).
struct TileOffsets {
    usize polys = 0;
    usize links = 0;
    usize detailMeshes = 0;
    usize detailTris = 0;
    usize bvTree = 0;
    uint32 polyCount = 0;
    uint32 maxLinkCount = 0;
    uint32 bvNodeCount = 0;
};

TileOffsets OffsetsOf(const uint8* data, usize tile) noexcept {
    auto field = [&](usize index) noexcept { return ReadU32(data + tile + index * 4); };
    TileOffsets at;
    at.polyCount = field(HeaderPolyCountField);
    at.maxLinkCount = field(HeaderMaxLinkCountField);
    at.bvNodeCount = field(HeaderBvNodeCountField);
    at.polys = tile + DetourHeaderBytes + field(HeaderVertCountField) * DetourVertBytes;
    at.links = at.polys + at.polyCount * DetourPolyBytes;
    at.detailMeshes = at.links + at.maxLinkCount * DetourLinkBytes;
    const usize detailVerts =
        at.detailMeshes + field(HeaderDetailMeshCountField) * DetourDetailBytes;
    at.detailTris = detailVerts + field(HeaderDetailVertCountField) * DetourVertBytes;
    at.bvTree = at.detailTris + field(HeaderDetailTriCountField) * DetourDetailTriBytes;
    return at;
}

bool OpensAsCorrupt(Span<const uint8> bytes) noexcept {
    Result<NavLevelData> data = NavLevelData::Open(bytes);
    return !data && data.Error() == ErrorCode::CorruptData;
}

const Vec3d PathStart(-2000.0, -2000.0, 0.0);
const Vec3d PathEnd(4000.0, 1000.0, 0.0);

} // namespace

TEST(NavLevelData_RoundTripMatchesBuild) {
    Result<NavMesh> built = BuildLevel();
    REQUIRE(built);
    Result<Array<uint8>> bytes = Write(built.Value(), LevelBounds);
    REQUIRE(bytes);
    Result<NavLevelData> opened = NavLevelData::Open(bytes.Value().View());
    REQUIRE(opened);
    REQUIRE(opened.Value().Agents().Size() == 1u);
    const NavLevelAgent& agent = opened.Value().Agents()[0];
    CHECK(agent.name.IsEmpty());
    CHECK(agent.origin == built.Value().Origin());
    CHECK(agent.tileWidth == static_cast<float>(DefaultTileWidth));
    CHECK(agent.boxes.Size() == 2u);
    CHECK(agent.tiles.Size() == built.Value().TileCount());

    Result<NavMesh> attached = Attach(agent, built.Value().TileCount());
    REQUIRE(attached);
    CHECK(attached.Value().TileCount() == built.Value().TileCount());
    CHECK(SameBytes(built.Value(), attached.Value()));
    CHECK(SamePath(built.Value(), attached.Value(), PathStart, PathEnd, 0.0));

    // 데이터만 있는 navmesh도 경계 tile 목록·문맥 잡기가 된다.
    Array<NavTileCoord> builtTiles(NavigationAllocator());
    Array<NavTileCoord> dataTiles(NavigationAllocator());
    REQUIRE(NavMeshBuilder::AppendBoundsTiles(built.Value(), builtTiles));
    REQUIRE(NavMeshBuilder::AppendBoundsTiles(attached.Value(), dataTiles));
    CHECK(builtTiles.Size() == dataTiles.Size());
    CHECK(NavMeshBuilder::CaptureTileContext(attached.Value()));
}

TEST(NavLevelData_WritingIsDeterministic) {
    Result<NavMesh> first = BuildLevel();
    Result<NavMesh> second = BuildLevel();
    REQUIRE(first);
    REQUIRE(second);
    Result<Array<uint8>> a = Write(first.Value(), LevelBounds);
    Result<Array<uint8>> b = Write(second.Value(), LevelBounds);
    // 상자 순서가 달라도 같은 byte다(상자는 정렬한다).
    const Box<double> reversed[] = {LevelBounds[1], LevelBounds[0]};
    Result<Array<uint8>> c = Write(first.Value(), reversed);
    REQUIRE(a);
    REQUIRE(b);
    REQUIRE(c);
    REQUIRE(a.Value().Size() == b.Value().Size());
    REQUIRE(a.Value().Size() == c.Value().Size());
    CHECK(memcmp(a.Value().Data(), b.Value().Data(), a.Value().Size()) == 0);
    CHECK(memcmp(a.Value().Data(), c.Value().Data(), a.Value().Size()) == 0);

    // 같은 상자 둘(복제한 경계 volume)은 하나로 쓰여 읽기가 받는다.
    const Box<double> repeated[] = {LevelBounds[1], LevelBounds[0], LevelBounds[1]};
    Result<Array<uint8>> d = Write(first.Value(), repeated);
    REQUIRE(d);
    REQUIRE(a.Value().Size() == d.Value().Size());
    CHECK(memcmp(a.Value().Data(), d.Value().Data(), a.Value().Size()) == 0);
    CHECK(NavLevelData::Open(d.Value().View()));
}

TEST(NavLevelData_HoldsOnlyLevelBoundsTiles) {
    Result<NavMesh> built = BuildLevel();
    REQUIRE(built);
    const Box<double> second[] = {LevelBounds[1]};
    Result<Array<uint8>> bytes = Write(built.Value(), second);
    REQUIRE(bytes);
    Result<NavLevelData> opened = NavLevelData::Open(bytes.Value().View());
    REQUIRE(opened);
    const NavLevelAgent& agent = opened.Value().Agents()[0];
    CHECK(agent.tiles.Size() > 0u);
    CHECK(agent.tiles.Size() < built.Value().TileCount());
    const Vec3d origin = built.Value().Origin();
    for (const NavLevelTile& tile : agent.tiles) {
        // 상자의 빌드 tile 범위(x = −(X − ox) / w, y = −(Y − oy) / w) 안이다.
        CHECK(static_cast<double>(tile.coord.x) >=
              math::Floor(-(LevelBounds[1].max.x - origin.x) / DefaultTileWidth));
        CHECK(static_cast<double>(tile.coord.x) <=
              math::Floor(-(LevelBounds[1].min.x - origin.x) / DefaultTileWidth));
        CHECK(static_cast<double>(tile.coord.y) >=
              math::Floor(-(LevelBounds[1].max.y - origin.y) / DefaultTileWidth));
        CHECK(static_cast<double>(tile.coord.y) <=
              math::Floor(-(LevelBounds[1].min.y - origin.y) / DefaultTileWidth));
    }

    // 상자가 없으면 tile 없는 항목이다.
    Result<Array<uint8>> empty = Write(built.Value(), Span<const Box<double>>());
    REQUIRE(empty);
    Result<NavLevelData> none = NavLevelData::Open(empty.Value().View());
    REQUIRE(none);
    CHECK(none.Value().Agents()[0].tiles.IsEmpty());
}

TEST(NavLevelData_FingerprintCoversTileSettingsOnly) {
    nav_test_geometry::AreaNames names;
    REQUIRE(names.ready);
    const NavAreaDefinition road[] = {names.Area("Road", 0.5f)};
    const NavAreaDefinition renamed[] = {names.Area("Path", 0.5f)};
    const NavAreaDefinition cheaper[] = {names.Area("Road", 0.25f)};
    REQUIRE(names.ready);
    Result<NavAreaTable> roadTable = NavAreaTable::Create(&names.pool, road);
    Result<NavAreaTable> renamedTable = NavAreaTable::Create(&names.pool, renamed);
    Result<NavAreaTable> cheaperTable = NavAreaTable::Create(&names.pool, cheaper);
    REQUIRE(roadTable);
    REQUIRE(renamedTable);
    REQUIRE(cheaperTable);

    const NavAgentSettings agent;
    const NavMeshGenerationSettings generation;
    auto print = [&](const NavAgentSettings& a, const NavMeshGenerationSettings& g,
                     const NavAreaTable& areas) noexcept {
        Result<ContentHash> hash = NavBuildFingerprint(a, g, areas, &names.pool);
        return hash ? hash.Value() : ContentHash{};
    };
    const ContentHash base = print(agent, generation, roadTable.Value());
    CHECK(!(base == ContentHash{}));

    NavAgentSettings wider = agent;
    wider.radius += 10.0f;
    NavMeshGenerationSettings finer = generation;
    finer.cellSize = 10.0f;
    CHECK(!(print(wider, generation, roadTable.Value()) == base));
    CHECK(!(print(agent, finer, roadTable.Value()) == base));
    CHECK(!(print(agent, generation, renamedTable.Value()) == base));
    CHECK(!(print(agent, generation, NavAreaTable()) == base));

    // 질의만 쓰는 값과 비용은 지문을 바꾸지 않는다.
    NavAgentSettings query = agent;
    query.defaultQueryExtent = Vec3d(1.0, 2.0, 3.0);
    NavMeshGenerationSettings nodes = generation;
    nodes.maxSearchNodes = 64;
    nodes.heuristicScale = 2.0f;
    CHECK(print(query, generation, roadTable.Value()) == base);
    CHECK(print(agent, nodes, roadTable.Value()) == base);
    CHECK(print(agent, generation, cheaperTable.Value()) == base);

    // 이름 pool이 없으면 area 이름 바꿈을 놓치므로 거부한다.
    Result<ContentHash> unnamed =
        NavBuildFingerprint(agent, generation, roadTable.Value(), nullptr);
    CHECK(!unnamed);
    if (!unnamed) {
        CHECK(unnamed.Error() == ErrorCode::InvalidArgument);
    }
}

TEST(NavLevelData_RejectsCorruption) {
    // tile 하나짜리 작은 데이터로 모든 byte를 바꿔 본다. 열린 데이터는 붙이고 질의해도 안전해야
    // 한다(검사가 Detour 색인을 모두 본다).
    NavGeometry geometry;
    REQUIRE(AddFloor(geometry, -400.0, -400.0, 400.0, 400.0, 0.0));
    const Box<double> bounds[] = {Bounds(-400.0, -400.0, -100.0, 400.0, 400.0, 100.0)};
    Result<NavMesh> built = NavMeshBuilder::Build(geometry, bounds, NavAgentSettings{},
                                                  NavMeshGenerationSettings{}, NavAreaTable());
    REQUIRE(built);
    Result<Array<uint8>> bytes = Write(built.Value(), bounds);
    REQUIRE(bytes);
    const Array<uint8>& good = bytes.Value();
    SystemAllocator allocator;
    Array<uint8> bad(allocator);
    REQUIRE(bad.TryAppend(good.View()));
    usize opened = 0;
    for (usize i = 0; i < good.Size(); ++i) {
        bad[i] = static_cast<uint8>(good[i] ^ 0xa5u);
        Result<NavLevelData> data = NavLevelData::Open(bad.View());
        if (data) {
            ++opened;
            const NavLevelAgent& agent = data.Value().Agents()[0];
            Result<NavMesh> attached = Attach(agent, 4);
            if (attached) {
                (void)attached.Value().FindPath(
                    PathQuery(Vec3d(-300.0, -300.0, 0.0), Vec3d(300.0, 300.0, 0.0)));
                (void)attached.Value().ProjectPoint(Vec3d(0.0, 0.0, 0.0));
            }
        } else {
            CHECK(
                (data.Error() == ErrorCode::CorruptData || data.Error() == ErrorCode::Unsupported));
        }

        bad[i] = good[i];
    }

    CHECK(opened < good.Size());

    // 판·Detour 판·배치 표지가 다르면 Unsupported다.
    for (usize field = 0; field < 3; ++field) {
        bad[4 + field * 4] = static_cast<uint8>(good[4 + field * 4] + 1u);
        Result<NavLevelData> data = NavLevelData::Open(bad.View());
        CHECK(!data);
        if (!data) {
            CHECK(data.Error() == ErrorCode::Unsupported);
        }

        bad[4 + field * 4] = good[4 + field * 4];
    }

    // 짧은 byte·남는 byte.
    CHECK(!NavLevelData::Open(Span<const uint8>(good.Data(), good.Size() - 1)));
    REQUIRE(bad.TryPushBack(0));
    CHECK(!NavLevelData::Open(bad.View()));
    (void)bad.TryResize(good.Size());

    // 고른 색인 칸: 첫 다각형 정점 색인 = vertCount, 음수 detail 정점 수.
    const usize tile = FirstTileOffset(good.View());
    REQUIRE(tile != 0u);
    const uint32 vertCount = ReadU32(good.Data() + tile + HeaderVertCountField * 4);
    const uint16 outside = static_cast<uint16>(vertCount);
    const usize polyVerts = tile + DetourHeaderBytes + vertCount * 12u + PolyVertsOffset;
    memcpy(bad.Data() + polyVerts, &outside, sizeof(outside));
    Result<NavLevelData> vertex = NavLevelData::Open(bad.View());
    CHECK(!vertex);
    if (!vertex) {
        CHECK(vertex.Error() == ErrorCode::CorruptData);
    }

    memcpy(bad.Data() + polyVerts, good.Data() + polyVerts, sizeof(outside));
    const int32 negative = -1;
    memcpy(bad.Data() + tile + HeaderDetailVertCountField * 4, &negative, sizeof(negative));
    Result<NavLevelData> count = NavLevelData::Open(bad.View());
    CHECK(!count);
    if (!count) {
        CHECK(count.Error() == ErrorCode::CorruptData);
    }

    memcpy(bad.Data() + tile + HeaderDetailVertCountField * 4,
           good.Data() + tile + HeaderDetailVertCountField * 4, sizeof(negative));
    REQUIRE(NavLevelData::Open(bad.View()));

    // 배치가 맞는 고른 칸 변이(전 byte 변이가 함께 맞추지 못하는 값)다. 하나씩 바꾸고 되돌린다.
    const TileOffsets at = OffsetsOf(good.Data(), tile);
    REQUIRE(at.polyCount > 0u);
    REQUIRE(at.bvNodeCount > 0u);
    auto rejects = [&](usize offset, const void* value, usize size) noexcept {
        memcpy(bad.Data() + offset, value, size);
        const bool corrupt = OpensAsCorrupt(bad.View());
        memcpy(bad.Data() + offset, good.Data() + offset, size);
        return corrupt;
    };
    const float zero = 0.0f;
    const float huge = HugeQuantFactor;
    CHECK(rejects(tile + HeaderBvQuantFactorField * 4, &zero, sizeof(zero)));
    CHECK(rejects(tile + HeaderBvQuantFactorField * 4, &huge, sizeof(huge)));
    // 경계값: 가장 넓은 축의 범위 × qfac가 상한 이하면 받고, 넘으면(65535 이하라도) 거부한다.
    double range = 0.0;
    for (usize axis = 0; axis < 3; ++axis) {
        float low = 0.0f;
        float high = 0.0f;
        memcpy(&low, good.Data() + tile + (HeaderBoundsMinField + axis) * 4, sizeof(low));
        memcpy(&high, good.Data() + tile + (HeaderBoundsMaxField + axis) * 4, sizeof(high));
        range = math::Max(range, static_cast<double>(high) - static_cast<double>(low));
    }

    REQUIRE(range > 0.0);
    float atLimit = static_cast<float>(BvQuantizedLimit / range);
    while (range * static_cast<double>(atLimit) > BvQuantizedLimit) {
        atLimit = nextafterf(atLimit, 0.0f);
    }

    const float pastLimit = nextafterf(atLimit, HugeQuantFactor);
    REQUIRE(range * static_cast<double>(pastLimit) <= BvQuantizedLimit + 1.0);
    CHECK(!rejects(tile + HeaderBvQuantFactorField * 4, &atLimit, sizeof(atLimit)));
    CHECK(rejects(tile + HeaderBvQuantFactorField * 4, &pastLimit, sizeof(pastLimit)));
    const uint16 badDirection = ExtLinkWithBadDirection;
    CHECK(rejects(at.polys + PolyNeisOffset, &badDirection, sizeof(badDirection)));
    const uint16 pastPolys = static_cast<uint16>(at.polyCount + 1u);
    CHECK(rejects(at.polys + PolyNeisOffset, &pastPolys, sizeof(pastPolys)));
    // 퇴화 변: 둘째 정점 = 첫 정점.
    CHECK(rejects(at.polys + PolyVertsOffset + 2, good.Data() + at.polys + PolyVertsOffset, 2));
    // detail 삼각형 색인 = 다각형 정점 + detail 정점 수(하나 넘음).
    const uint8 corners = static_cast<uint8>(good[at.polys + PolyVertCountOffset] +
                                             good[at.detailMeshes + DetailVertCountOffset]);
    const uint32 triBase = ReadU32(good.Data() + at.detailMeshes + DetailTriBaseOffset);
    CHECK(rejects(at.detailTris + triBase * DetourDetailTriBytes, &corners, sizeof(corners)));
    // BV escape가 끝을 넘음, leaf 다각형 번호 = 다각형 수.
    const int32 escape = -static_cast<int32>(at.bvNodeCount + 1u);
    CHECK(rejects(at.bvTree + BvNodeIndexOffset, &escape, sizeof(escape)));
    usize leaf = at.bvNodeCount;
    for (usize i = 0; i < at.bvNodeCount; ++i) {
        if (static_cast<int32>(ReadU32(good.Data() + at.bvTree + i * DetourBvNodeBytes +
                                       BvNodeIndexOffset)) >= 0) {
            leaf = i;
            break;
        }
    }

    REQUIRE(leaf < at.bvNodeCount);
    const int32 pastLeaf = static_cast<int32>(at.polyCount);
    CHECK(rejects(at.bvTree + leaf * DetourBvNodeBytes + BvNodeIndexOffset, &pastLeaf,
                  sizeof(pastLeaf)));

    // link 영역이 없는 tile(maxLinkCount 0 — addTile이 links[-1]에 쓴다): 배치를 맞춰 link byte를
    // 빼고 tile byte 수를 줄인다.
    const usize linkBytes = at.maxLinkCount * DetourLinkBytes;
    REQUIRE(linkBytes > 0u);
    Array<uint8> linkless(allocator);
    REQUIRE(linkless.TryAppend(Span<const uint8>(good.Data(), at.links)));
    REQUIRE(linkless.TryAppend(
        Span<const uint8>(good.Data() + at.links + linkBytes, good.Size() - at.links - linkBytes)));
    WriteU32(linkless.Data() + tile + HeaderMaxLinkCountField * 4, 0);
    WriteU32(linkless.Data() + tile - 4,
             ReadU32(good.Data() + tile - 4) - static_cast<uint32>(linkBytes));
    CHECK(OpensAsCorrupt(linkless.View()));
}

TEST(NavLevelData_RebasedTilesKeepPaths) {
    // 원래 navmesh(원점 A)의 데이터를 다른 원점 B의 데이터만 있는 navmesh에 옮겨 붙인다. X·Y·Z
    // 원점이 모두 다르고(음수 이동 포함) 경로가 허용치 안에서 같다.
    Result<NavMesh> built = BuildLevel();
    REQUIRE(built);
    Result<Array<uint8>> bytes = Write(built.Value(), LevelBounds);
    REQUIRE(bytes);
    Result<NavLevelData> opened = NavLevelData::Open(bytes.Value().View());
    REQUIRE(opened);
    const NavLevelAgent& level = opened.Value().Agents()[0];

    const Box<double> far[] = {Bounds(-30000.0, 20000.0, 900.0, -26000.0, 24000.0, 1500.0)};
    Result<NavMesh> other = NavMeshBuilder::Build(NavGeometry(), far, NavAgentSettings{},
                                                  NavMeshGenerationSettings{}, NavAreaTable());
    REQUIRE(other);
    Result<Array<uint8>> otherBytes = Write(other.Value(), far);
    REQUIRE(otherBytes);
    Result<NavLevelData> otherOpened = NavLevelData::Open(otherBytes.Value().View());
    REQUIRE(otherOpened);
    const NavLevelAgent& host = otherOpened.Value().Agents()[0];
    REQUIRE(host.origin.x != level.origin.x);
    REQUIRE(host.origin.y != level.origin.y);
    REQUIRE(host.origin.z != level.origin.z);

    Result<NavMesh> made = NavMeshBuilder::CreateForLevelData(
        host, NavAgentSettings{}, NavMeshGenerationSettings{}, NavAreaTable(), 64);
    REQUIRE(made);
    REQUIRE(NavMeshBuilder::CheckLevelOrigin(made.Value(), level));
    const float shift = static_cast<float>(level.origin.z - host.origin.z);
    Array<Box<double>> boxes(NavigationAllocator());
    REQUIRE(boxes.TryAppend(host.boxes.View()));
    REQUIRE(boxes.TryAppend(level.boxes.View()));
    REQUIRE(NavMeshBuilder::SetLevelBounds(made.Value(), boxes.View(),
                                           math::Min(host.minHeight, level.minHeight + shift),
                                           math::Max(host.maxHeight, level.maxHeight + shift)));
    for (usize i = 0; i < level.tiles.Size(); ++i) {
        Result<NavTileData> tile = NavMeshBuilder::LevelTile(made.Value(), level, i);
        REQUIRE(tile);
        NavTileData tiles[] = {Move(tile.Value())};
        REQUIRE(NavMeshBuilder::CommitTiles(made.Value(), tiles));
    }

    CHECK(made.Value().TileCount() == built.Value().TileCount());
    CHECK(SamePath(built.Value(), made.Value(), PathStart, PathEnd, RebaseTolerance));
    CHECK(SamePath(built.Value(), made.Value(), PathEnd, Vec3d(-1500.0, 2000.0, 0.0),
                   RebaseTolerance));

    // 원점 차이가 tile 폭의 정수배가 아니면 옮기지 않는다.
    NavLevelAgent shifted;
    shifted.origin = level.origin + Vec3d(DefaultTileWidth * 0.5, 0.0, 0.0);
    shifted.tileWidth = level.tileWidth;
    CHECK(!NavMeshBuilder::CheckLevelOrigin(made.Value(), shifted));
    shifted.origin = level.origin + Vec3d(0.0, 0.0, 1.0);
    CHECK(!NavMeshBuilder::CheckLevelOrigin(made.Value(), shifted));
    // 아주 먼 원점(정수배라도 tile 이동량이 int를 넘음)도 거부한다.
    shifted.origin = Vec3d(1.0e300, level.origin.y, level.origin.z);
    CHECK(!NavMeshBuilder::CheckLevelOrigin(made.Value(), shifted));
}

TEST(NavLevelData_TakeTileAndRestore) {
    Result<NavMesh> built = BuildLevel();
    Result<NavMesh> copy = BuildLevel();
    REQUIRE(built);
    REQUIRE(copy);
    Array<NavTileCoord> coords(NavigationAllocator());
    REQUIRE(NavMeshBuilder::AppendBoundsTiles(copy.Value(), coords));
    REQUIRE(!coords.IsEmpty());
    const uint32 tiles = copy.Value().TileCount();
    const uint64 version = copy.Value().Version();
    Result<NavTileData> taken = NavMeshBuilder::TakeTile(copy.Value(), coords[0]);
    REQUIRE(taken);
    CHECK(!taken.Value().IsEmpty());
    CHECK(copy.Value().TileCount() == tiles - 1u);
    CHECK(copy.Value().Version() == version + 1u);
    NavTileData restore[] = {Move(taken.Value())};
    REQUIRE(NavMeshBuilder::CommitTiles(copy.Value(), restore));
    CHECK(SameBytes(built.Value(), copy.Value()));

    // 없는 좌표는 빈 tile이고 navmesh는 그대로다.
    Result<NavTileData> none = NavMeshBuilder::TakeTile(copy.Value(), NavTileCoord{1000, 1000});
    REQUIRE(none);
    CHECK(none.Value().IsEmpty());
    CHECK(copy.Value().TileCount() == tiles);
}

// 틀만 열기는 tile 내용을 보지 않는다(8.6.1절). 내용은 tile마다 따로 가린다. 틀의 손상은 둘 다
// 거부한다.
TEST(NavLevelData_FrameLeavesTileContents) {
    Result<NavMesh> built = BuildLevel();
    REQUIRE(built);
    Result<Array<uint8>> bytes = Write(built.Value(), LevelBounds);
    REQUIRE(bytes);
    Array<uint8>& data = bytes.Value();
    Result<NavLevelData> whole = NavLevelData::Open(data.View());
    Result<NavLevelData> frame = NavLevelData::OpenFrame(data.View());
    REQUIRE(whole);
    REQUIRE(frame);
    CHECK(frame.Value().Kind() == whole.Value().Kind());
    REQUIRE(frame.Value().Agents().Size() == whole.Value().Agents().Size());
    const NavLevelAgent& agent = frame.Value().Agents()[0];
    REQUIRE(agent.tiles.Size() == whole.Value().Agents()[0].tiles.Size());
    REQUIRE(agent.tiles.Size() >= 2u);
    for (const NavLevelTile& tile : agent.tiles) {
        CHECK(NavLevelData::IsTileValid(tile));
    }

    // 둘째 tile의 첫 byte(Detour 표지)를 깬다.
    const usize at = static_cast<usize>(agent.tiles[1].bytes.Data() - data.Data());
    data[at] = static_cast<uint8>(data[at] ^ 0xffu);
    CHECK(NavLevelData::Open(data.View()).Error() == ErrorCode::CorruptData);
    Result<NavLevelData> damaged = NavLevelData::OpenFrame(data.View());
    REQUIRE(damaged);
    CHECK(NavLevelData::IsTileValid(damaged.Value().Agents()[0].tiles[0]));
    CHECK(!NavLevelData::IsTileValid(damaged.Value().Agents()[0].tiles[1]));

    data[0] = static_cast<uint8>(data[0] ^ 0xffu);
    CHECK(!NavLevelData::OpenFrame(data.View()));
    const Span<const uint8> cut(data.Data(), data.Size() - 1);
    data[0] = static_cast<uint8>(data[0] ^ 0xffu);
    CHECK(NavLevelData::OpenFrame(cut).Error() == ErrorCode::CorruptData);
}

TEST(NavLevelData_ResizeTilePoolKeepsTiles) {
    Result<NavMesh> built = BuildLevel();
    REQUIRE(built);
    Result<Array<uint8>> bytes = Write(built.Value(), LevelBounds);
    REQUIRE(bytes);
    Result<NavLevelData> opened = NavLevelData::Open(bytes.Value().View());
    REQUIRE(opened);
    const NavLevelAgent& level = opened.Value().Agents()[0];
    Result<NavMesh> attached = Attach(level, built.Value().TileCount());
    REQUIRE(attached);
    NavMesh& navMesh = attached.Value();
    const uint64 serial = navMesh.BuildSerial();
    const uint64 version = navMesh.Version();
    CHECK(NavMeshBuilder::ResizeTilePool(navMesh, navMesh.TileCount() - 1u).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(NavMeshBuilder::ResizeTilePool(navMesh, navMesh.TileCount() * 2u));
    CHECK(navMesh.TilePoolSize() == built.Value().TileCount() * 2u);
    CHECK(navMesh.BuildSerial() == serial);
    CHECK(navMesh.Version() == version + 1u);
    CHECK(SameBytes(built.Value(), navMesh));
    CHECK(SamePath(built.Value(), navMesh, PathStart, PathEnd, 0.0));
}

} // namespace rocks::test::nav_level_data_tests_file
