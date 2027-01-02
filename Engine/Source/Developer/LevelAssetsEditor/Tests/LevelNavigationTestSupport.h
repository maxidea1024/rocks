#pragma once

#include "LevelStreamingTestSupport.h"
#include "RecordingNavigation.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <Navigation/NavLevelData.h>
#include <Navigation/NavLevelDataSplit.h>
#include <Navigation/NavTileChunk.h>
#include <Navigation/NavigationAllocator.h>
#include <Navigation/Tests/NavTestGeometry.h>
#include <string.h>

// 레벨 navigation 데이터를 셀에 나누는 시험 도구다(LevelNavigationCookTests·LevelCellLoadTests·
// TryoutLevelNavigationTests). 편집 World의 navmesh 대신 RecordingNavigation이 여기서 지은 진짜
// 데이터를 내보낸다.
namespace rocks::level_navigation_test {

// 묶음 칸이자 시험 격자의 셀 크기(cm)다. tile 폭(988 cm)보다 커서 칸마다 tile이 하나다.
inline constexpr int32 ChunkSize = 1000;
// StripNavigation의 tile이 드는 칸은 x가 0부터 StripChunks - 1까지, y가 0이다.
inline constexpr usize StripChunks = 3;
inline constexpr double StripLength = 2900.0;

// X축으로 뻗은 바닥의 레벨 데이터다(NavLevelDataKind::Whole, 이름 없는 agent 하나). height가 다르면
// byte도 다르다. 설정 없는 World의 navmesh와 지문이 같다. written은 쓸 상자이고 tile이 없는 자리면
// 상자만 든 데이터가 된다. surfaces면 tile 표면도 담는다. 실패하면 비어 있다.
inline Array<uint8> StripNavigationIn(double height, const Box<double>& written,
                                      bool surfaces = false) noexcept {
    namespace geometry_test = rocks::test::nav_test_geometry;
    Array<uint8> none(NavigationAllocator());
    NavGeometry geometry;
    if (!geometry_test::AddFloor(geometry, 50.0, 100.0, StripLength, 900.0, height)) {
        return none;
    }

    geometry_test::AreaNames names;
    Result<NavAreaTable> areas = NavAreaTable::Create(&names.pool, Span<const NavAreaDefinition>());
    if (!names.ready || !areas) {
        return none;
    }

    const Box<double> bounds =
        geometry_test::Bounds(50.0, 100.0, height - 100.0, 5900.0, 900.0, height + 100.0);
    Result<NavMesh> built =
        NavMeshBuilder::Build(geometry, Span<const Box<double>>(&bounds, 1), NavAgentSettings{},
                              NavMeshGenerationSettings{}, areas.Value(), nullptr, surfaces);
    if (!built) {
        return none;
    }

    NavLevelDataWriter writer;
    if (!writer.AddAgent(built.Value(), StringView(), Span<const Box<double>>(&written, 1),
                         &names.pool, surfaces)) {
        return none;
    }

    Result<Array<uint8>> bytes = writer.Finish();
    return bytes ? Move(bytes.Value()) : Move(none);
}

inline Array<uint8> StripNavigation(double height, bool surfaces = false) noexcept {
    return StripNavigationIn(height,
                             rocks::test::nav_test_geometry::Bounds(50.0, 100.0, height - 100.0,
                                                                    5900.0, 900.0, height + 100.0),
                             surfaces);
}

// 상자만 있고 tile이 없는 데이터다(바닥이 끝난 자리).
inline Array<uint8> EmptyNavigation() noexcept {
    return StripNavigationIn(
        0.0, rocks::test::nav_test_geometry::Bounds(4500.0, 100.0, -100.0, 5500.0, 900.0, 100.0));
}

// navigation이 내보낼 데이터를 바꾼다.
inline bool ExportBytes(RecordingNavigation& navigation, Span<const uint8> bytes) noexcept {
    navigation.exportBytes.Clear();
    return navigation.exportBytes.TryAppend(bytes).IsOk();
}

// 묶음 칸을 시험 격자의 셀과 같게 한다. EnableStreaming 뒤에 부른다.
inline bool UseSmallChunks(level_streaming_test::DescriptorScene& scene) noexcept {
    return scene.Settings(
        [](WorldStreamingSettings& value) noexcept { value.navigationChunkSize = ChunkSize; });
}

// 칸 x에 놓일 셀 데이터다(그 칸에 tile이 없으면 비어 있다).
inline Array<uint8> ExpectedCell(Span<const uint8> whole, int64 x) noexcept {
    Array<uint8> none(NavigationAllocator());
    Result<NavLevelData> opened = NavLevelData::Open(whole);
    Array<NavTileChunk> chunks(NavigationAllocator());
    if (!opened || !BuildNavTileChunks(opened.Value(), ChunkSize, chunks)) {
        return none;
    }

    for (const NavTileChunk& chunk : chunks) {
        const double left = static_cast<double>(x) * ChunkSize;
        if (chunk.placement.min.x < left || chunk.placement.max.x > left + ChunkSize) {
            continue;
        }

        const NavTileChunk* const placed[] = {&chunk};
        Result<Array<uint8>> bytes = WriteNavCellData(opened.Value(), placed);
        return bytes ? Move(bytes.Value()) : Move(none);
    }

    return none;
}

inline Array<uint8> ExpectedMain(Span<const uint8> whole) noexcept {
    Result<NavLevelData> opened = NavLevelData::Open(whole);
    Result<Array<uint8>> bytes =
        opened ? WriteNavMainData(opened.Value()) : Result<Array<uint8>>::Failure(opened.Error());
    return bytes ? Move(bytes.Value()) : Array<uint8>(NavigationAllocator());
}

inline bool SameNavigation(Span<const uint8> a, Span<const uint8> b) noexcept {
    return a.Size() == b.Size() && (a.IsEmpty() || memcmp(a.Data(), b.Data(), a.Size()) == 0);
}

} // namespace rocks::level_navigation_test
