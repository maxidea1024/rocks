#pragma once

#include <Base/Types.h>
#include <Navigation/NavTileCoord.h>

namespace rocks {

class NavMeshBuilder;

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
    NavTileData() noexcept = default;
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

    // 지은 navmesh의 빌드 번호다(NavMesh::BuildSerial과 다르면 commit이 거부된다).
    uint64 BuildSerial() const noexcept {
        return buildSerial_;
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
};

} // namespace rocks
