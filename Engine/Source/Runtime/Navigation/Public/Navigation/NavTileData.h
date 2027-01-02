#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Navigation/NavDroppedLink.h>
#include <Navigation/NavTileCoord.h>

namespace rocks {

class NavMeshBuilder;

namespace navigation {
struct NavTileSurface;
} // namespace navigation

// 지은 navmesh tile 하나다(Docs/Design/Navigation 4.10절 NV4a2). NavMeshBuilder::BuildTile이 만들고
// NavMeshBuilder::CommitTiles가 navmesh에 넘긴다. Detour tile 데이터를 소유하는 이동 전용 값이다
// (형식은 숨긴다). 다각형이 없으면 빈 tile이다(commit은 그 좌표의 tile을 지우기만 한다). 지은
// navmesh의 빌드 번호를 쥐어 다른 navmesh에는 넣지 못한다.
//
// 사용 예:
//   Result<NavTileData> tile = NavMeshBuilder::BuildTile(navMesh, {2, -1}, geometry);
//   if (tile) {
//       NavTileData tiles[] = {Move(tile.Value())};
//       (void)NavMeshBuilder::CommitTiles(navMesh, tiles);
//   }
class ROCKS_NAVIGATION_API NavTileData {
public:
    NavTileData() noexcept;
    NavTileData(NavTileData&& other) noexcept;
    NavTileData& operator=(NavTileData&& other) noexcept;
    ~NavTileData();

    NavTileData(const NavTileData&) = delete;
    NavTileData& operator=(const NavTileData&) = delete;

    NavTileCoord Coord() const noexcept {
        return coord_;
    }

    // 다각형이 없다(commit은 지우기만).
    bool IsEmpty() const noexcept {
        return data_ == nullptr;
    }

    // 시작점이 이 tile인데 쓸 수 없는 off-mesh link다(6.2절 ND26 — 빈 tile이면 시작점이 이 tile인
    // link 모두). 짓기가 담지 않은 것(StartOffNavmesh·SpansTiles)이 먼저고, CommitTiles가 시작점이
    // 이어지지 않은 것(NoPolygonAtStart)을 뒤에 더한다. 부른 쪽이 Warning을 낸다.
    Span<const NavDroppedLink> DroppedLinks() const noexcept {
        return droppedLinks_.View();
    }

    // 지은 navmesh의 빌드 번호다(NavMesh::BuildSerial과 다르면 commit이 거부된다).
    uint64 BuildSerial() const noexcept {
        return buildSerial_;
    }

    // 짓는 데 걸린 시간(ns)이다. 레벨 데이터에서 온 tile이나 ROCKS_DEBUG_DRAWING이 0인 빌드면
    // 0이다.
    uint64 BuildNanoseconds() const noexcept {
        return buildNanoseconds_;
    }

    // tile 데이터 byte 수다(빈 tile은 0).
    usize ByteSize() const noexcept {
        return static_cast<usize>(size_);
    }

private:
    friend class NavMeshBuilder;

    void Release() noexcept;

    NavTileCoord coord_{};
    uint8* data_ = nullptr;
    int32 size_ = 0;
    uint64 buildSerial_ = 0;
    uint64 buildNanoseconds_ = 0;
    Array<NavDroppedLink> droppedLinks_;
    // 담긴 off-mesh 연결의 owner다(연결 차례 — CommitTiles의 시작점 연결 판정).
    Array<uint32> linkOwners_;
    // 형상에서 지은 tile이다. commit이 navmesh가 쥔 그 좌표의 표면을 surface_로 바꾼다(null이면
    // 지운다). 표면이나 레벨 데이터에서 온 tile은 쥔 표면을 건드리지 않는다.
    bool replacesSurface_ = false;
    SharedPtr<const navigation::NavTileSurface> surface_;
};

} // namespace rocks
