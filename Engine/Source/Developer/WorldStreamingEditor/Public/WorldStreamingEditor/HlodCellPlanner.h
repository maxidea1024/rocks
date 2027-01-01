#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <LevelAssets/HlodActorRecord.h>
#include <LevelAssets/HlodGridRecord.h>
#include <LevelAssets/WorldLayerType.h>
#include <World/Streaming/WorldStreamingSettings.h>
#include <WorldStreamingEditor/HlodCellPlan.h>
#include <WorldStreamingEditor/StreamingPartitionIssue.h>

// 구운 HlodActor를 HLOD 셀로 나눈다(Docs/Design/Hlod 5.1절). 쿠킹, 굽기, Tryout이 함께 쓴다.
namespace rocks {

// 나누기의 입력이다. 모두 빌린 값이며 호출 동안만 읽는다.
struct HlodCellPlanInput {
    // 맵 설정이다. 월드 층만 읽는다.
    const WorldStreamingSettings& settings;
    // 격자 이름의 pool이다.
    NamePool& names;
    // settings.layers와 같은 순서의 층 종류다(크기가 같아야 한다).
    Span<const WorldLayerType> layerTypes;
    // 보통 셀의 id다. 셀 번호 순이다.
    Span<const Guid> sourceCells;
    // LevelHlodData::grids와 actors다. LevelHlodData::Validate의 규칙을 따라야 한다.
    Span<const HlodGridRecord> grids;
    Span<const HlodActorRecord> actors;
};

// 나누기의 결과다. 모든 actors는 셀 하나나 dropped에 정확히 한 번 든다.
struct HlodCellPlanSet {
    explicit HlodCellPlanSet(Allocator& allocator) noexcept
        : cells(allocator), dropped(allocator), issues(allocator) {
    }

    // 셀이다. 단계 순, 그 안에서 격자 번호 순이고 격자 안의 차례는 보통 나누기와 같다. i번째
    // 셀의 번호는 sourceCells.Size() + i다.
    Array<HlodCellPlan> cells;
    // 대신할 셀이 없어 뺀 actors의 번호다(오름차순).
    Array<uint32> dropped;
    // 보통 나누기가 알린 일이다. row는 actors의 번호다.
    Array<StreamingPartitionIssue> issues;
};

// actors를 단계 0부터 나눈다. 단계 n의 소스는 단계 n - 1에서 나온 셀이므로, 앞 단계의 셀이
// 없어지면 그것을 대신하던 뒤 단계의 Actor도 빠진다. 공간 로드가 아닌 격자의 Actor는 층이 없어도
// 그 격자의 위치 없는 셀에 든다. 전역 상태·로그·파일을 쓰지 않는 순수 계산이다.
//
// 오류: InvalidArgument(layerTypes 크기 다름, 셀로 놓을 수 없는 상자 — 어느 Actor인지는
// out.issues의 마지막에 남는다), CorruptData(같은 id의 셀이 둘, 격자 번호가 범위 밖이거나 단계가
// Actor와 다름), 할당 실패와 격자 이름 읽기 실패는 그대로. 실패하면 out의 cells와 dropped는 빈다.
//
// 사용 예:
//   HlodCellPlanSet plan(allocator);
//   const HlodCellPlanInput input{streaming, names, layerTypes.View(), cellIds.View(),
//                                 data.grids.View(), data.actors.View()};
//   if (auto planned = PlanHlodCells(input, plan); !planned) {
//       return planned;
//   }
ROCKS_WORLDSTREAMINGEDITOR_API Result<void> PlanHlodCells(const HlodCellPlanInput& input,
                                                          HlodCellPlanSet& out) noexcept;

} // namespace rocks
