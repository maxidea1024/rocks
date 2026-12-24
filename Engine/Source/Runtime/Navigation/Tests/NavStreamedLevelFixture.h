#pragma once

// 셀로 나눈 레벨 데이터의 시험이 함께 쓰는 데이터와 도우미다(Docs/Design/Navigation 8.6·8.7절):
// 사분면으로 나눈 넓은 바닥, 셀 편입, 미상주 좌표 세기, 대기가 끝날 때까지 Tick.
#include "NavLevelAttachFixture.h"

#include <Core/Move.h>
#include <Navigation/NavLevelData.h>
#include <Navigation/NavLevelDataSplit.h>
#include <Navigation/NavTileChunk.h>
#include <Navigation/NavigationAllocator.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <World/World.h>

namespace rocks::test::nav_streamed_level_fixture {

using namespace nav_level_attach_fixture;

// 넓은 바닥(±3000)을 사분면마다 한 묶음으로 나누는 칸(cm)이다.
inline constexpr double QuadrantChunk = 4000.0;
inline constexpr usize QuadrantCount = 4;
// 사분면마다 하나인 점(cm)이다.
inline const Vec3d SouthWest(-2000.0, -2000.0, 0.0);
inline const Vec3d SouthEast(2000.0, -2000.0, 0.0);
inline const Vec3d NorthWest(-2000.0, 2000.0, 0.0);
inline const Vec3d NorthEast(2000.0, 2000.0, 0.0);
inline const Vec3d QuadrantPoints[] = {SouthWest, SouthEast, NorthWest, NorthEast};
// 작은 투영 범위다(cm — 그 자리의 다각형만 찾는다).
inline const Vec3d PointExtent(5.0, 5.0, 50.0);
// 바닥 가운데 tile(±1976 cm)을 저장 때 비우는 구멍의 배율이다(기본 반 크기 100).
inline const Vec3d CenterHoleScale(20.0, 20.0, 3.0);
// 그 안의 점(cm)이다.
inline const Vec3d CenterPoint(500.0, 500.0, 0.0);
// 구멍 밖 가장자리의 점(cm)이다. 저장 데이터에 tile이 있다.
inline const Vec3d RingPoint(2500.0, 500.0, 0.0);

// 쿠킹처럼 나눈 데이터다.
struct SplitLevel {
    SplitLevel() noexcept
        : whole(NavigationAllocator()), main(NavigationAllocator()), cells(NavigationAllocator()),
          chunks(NavigationAllocator()) {
    }

    // point가 든 셀이다. 없으면 셀 수다.
    usize CellAt(const Vec3d& point) const noexcept {
        for (usize i = 0; i < chunks.Size(); ++i) {
            const Box<double>& box = chunks[i].content;
            if (point.x >= box.min.x && point.x < box.max.x && point.y >= box.min.y &&
                point.y < box.max.y) {
                return i;
            }
        }

        return chunks.Size();
    }

    usize TileCount() const noexcept {
        usize count = 0;
        for (const NavTileChunk& chunk : chunks) {
            count += chunk.tiles.Size();
        }

        return count;
    }

    Array<uint8> whole;
    Array<uint8> main;
    Array<Array<uint8>> cells;
    Array<NavTileChunk> chunks;
    bool ready = false;
};

inline SplitLevel Split(Array<uint8>&& whole, double chunkSize) noexcept {
    SplitLevel out;
    out.whole = Move(whole);
    Result<NavLevelData> opened = NavLevelData::Open(out.whole.View());
    if (!opened || !BuildNavTileChunks(opened.Value(), chunkSize, out.chunks)) {
        return out;
    }

    Result<Array<uint8>> main = WriteNavMainData(opened.Value());
    if (!main) {
        return out;
    }

    out.main = Move(main.Value());
    for (const NavTileChunk& chunk : out.chunks) {
        const NavTileChunk* const placed[] = {&chunk};
        Result<Array<uint8>> cell = WriteNavCellData(opened.Value(), placed);
        if (!cell || !out.cells.TryPushBack(Move(cell.Value()))) {
            return out;
        }
    }

    out.ready = !out.cells.IsEmpty();
    return out;
}

inline Array<uint8> WideFloorData(StringView layer, StringView agentName) noexcept {
    return LevelData(
        WideBox, [](AttachFixture& f) noexcept { return f.AddWideFloor(); }, layer, agentName);
}

// 사분면 넷으로 나눈 넓은 바닥이다.
inline SplitLevel WideFloor() noexcept {
    return Split(WideFloorData({}, {}), QuadrantChunk);
}

// 가운데를 구멍으로 비우고 지은 넓은 바닥이다.
inline SplitLevel HoledFloor() noexcept {
    return Split(LevelData(WideBox,
                           [](AttachFixture& f) noexcept {
                               return f.AddWideFloor() &&
                                      !f.AddHole(Vec3d::Zero(), {}, CenterHoleScale).IsNull();
                           }),
                 QuadrantChunk);
}

// split의 주 데이터 좌표 가운데 agent 0에서 미상주인 수다. navmesh 원점이 데이터 원점일 때 쓴다.
inline usize UnloadedCount(const NavigationWorldSubsystem& navigation,
                           const SplitLevel& split) noexcept {
    Result<NavLevelData> main = NavLevelData::Open(split.main.View());
    if (!main) {
        return 0;
    }

    usize count = 0;
    for (const NavTileCoord coord : main.Value().Agents()[0].streamed) {
        count += navigation.IsTileUnloaded(0, coord) ? 1u : 0u;
    }

    return count;
}

inline bool HasFloorAt(NavigationWorldSubsystem& navigation, const Vec3d& point) noexcept {
    return navigation.AgentNavMesh(0).ProjectPoint(point, PointExtent).IsOk();
}

// 셀 cell을 편입한다. 실패하면 빈 handle이다.
inline ObjectHandle AdoptCellOf(AttachFixture& fixture, const SplitLevel& split,
                                usize cell) noexcept {
    return cell < split.cells.Size()
               ? fixture.AdoptCell(split.cells[cell].View(), static_cast<int32>(cell))
               : ObjectHandle{};
}

// 대기와 job이 끝날 때까지 Tick한다.
inline bool SettleTiles(AttachFixture& fixture) noexcept {
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    for (int i = 0; i < MaxSettleTicks; ++i) {
        navigation.WaitForTileJobs();
        if (!fixture.Tick()) {
            return false;
        }

        if (navigation.PendingTileCount() + navigation.RunningTileJobCount() == 0) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::test::nav_streamed_level_fixture
