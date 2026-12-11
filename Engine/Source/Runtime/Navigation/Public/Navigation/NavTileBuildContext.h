#pragma once

#include <Core/Math/Shapes.h>
#include <Core/Memory/SharedPtr.h>
#include <Navigation/NavTileCoord.h>
#include <Navigation/NavTileRange.h>

namespace rocks {

namespace navigation {
struct NavTileContextState;
} // namespace navigation

// navmesh 빌드 문맥의 바뀌지 않는 사본이다(Docs/Design/Navigation 4.10절 NV4b). Recast 설정·tile
// 폭·높이 범위·거르기 상자·원점·agent·생성 설정·area 표·경계 목록·빌드 번호를 공유 소유로 쥐어,
// worker가 navmesh 없이 tile을 지을 수 있게 한다(NavMeshBuilder::BuildTile(context, ...)). 복사는
// 참조 계수만 올린다. 기본 생성한 값은 비어 있다(IsValid 거짓).
//
// 사용 예:
//   auto context = NavMeshBuilder::CaptureTileContext(navMesh);
//   if (!context) { ... }                          // NotReady·OutOfMemory
//   // worker에서: NavMeshBuilder::BuildTile(context.Value(), coord, geometry)
//
// 수명: navmesh와 따로 산다(navmesh를 다시 지어도 사본은 그대로 — 그 결과는 새 navmesh가 commit을
// 거부한다). 스레드: 바뀌지 않으므로 여러 스레드가 같이 읽고 복사해도 된다.
class ROCKS_NAVIGATION_API NavTileBuildContext {
public:
    NavTileBuildContext() noexcept;
    NavTileBuildContext(const NavTileBuildContext& other) noexcept;
    NavTileBuildContext(NavTileBuildContext&& other) noexcept;
    NavTileBuildContext& operator=(const NavTileBuildContext& other) noexcept;
    NavTileBuildContext& operator=(NavTileBuildContext&& other) noexcept;
    ~NavTileBuildContext();

    // 문맥이 있는지다.
    bool IsValid() const noexcept;

    // 잡은 navmesh의 빌드 번호다(빈 값은 0).
    uint64 BuildSerial() const noexcept;

    // 빌드 경계 합 상자의 중심이다(월드 cm — seed가 없을 때 대기 tile 정렬 기준, UE TotalNavBounds
    // 중심). 빈 값은 원점이다.
    Vec3d BoundsCenter() const noexcept;

    // tile 중심이다(월드 cm — XY는 tile 가운데, Z는 navmesh 원점 높이). 빈 값은 원점이다.
    Vec3d TileCenter(NavTileCoord tile) const noexcept;

    // tile 폭(cm)이다. 빈 값은 0이다.
    double TileWidth() const noexcept;

    // navmesh 원점이다(월드 cm — tile 좌표 기준). 빈 값은 원점이다.
    Vec3d Origin() const noexcept;

    // tile이 어느 빌드 경계의 tile 범위 안인지다(4.10절 NV4c — NavMeshBuilder::BuildTile이 빈
    // tile을 내지 않는 좌표와 같은 판정). 빈 값은 거짓이다.
    bool IsBoundsTile(NavTileCoord tile) const noexcept;

    // 모든 빌드 경계 tile 범위의 외접 범위를 range에 넣는다. 경계가 없거나 빈 값이면 거짓이다.
    bool BoundsTileRange(NavTileRange& range) const noexcept;

private:
    friend class NavMeshBuilder;

    explicit NavTileBuildContext(SharedPtr<const navigation::NavTileContextState> state) noexcept;

    SharedPtr<const navigation::NavTileContextState> state_;
};

} // namespace rocks
