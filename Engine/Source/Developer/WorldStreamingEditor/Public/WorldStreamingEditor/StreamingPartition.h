#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <LevelAssets/StreamingActorDescriptor.h>
#include <LevelAssets/WorldLayerType.h>
#include <World/Streaming/WorldStreamingSettings.h>
#include <WorldStreamingEditor/StreamingCellPlan.h>
#include <WorldStreamingEditor/StreamingPartitionIssue.h>
#include <WorldStreamingEditor/StreamingRegion.h>

namespace rocks {

// 셀 나누기의 입력이다. 모두 빌린 값이며 호출 동안만 읽는다.
struct StreamingPartitionInput {
    // 맵 설정이다(ValidateLevelForSave를 통과한 값).
    const WorldStreamingSettings& settings;
    // settings 격자 이름의 pool이다. 주 격자의 이름이 비었으면 기본 이름을 넣는다.
    NamePool& names;
    // settings.layers와 같은 순서의 층 종류다(크기가 같아야 한다). 층 에셋을 여는 것은 부르는 쪽
    // 몫이다.
    Span<const WorldLayerType> layerTypes;
    // 레벨의 스트리밍 행이다(LevelAsset::streamingDescriptors). 순서는 결과에 영향이 없다.
    Span<const StreamingActorDescriptor> descriptors;
    // Actor가 아닌 공간 자료다(3.11절). 하나씩 주 격자의 층 없는 공간 셀에 든다.
    Span<const StreamingRegion> regions{};
    // 참이면 주 본문에 남을 행(공간 밖이고 층 없음)도 그 격자의 공간 밖 셀에 든다. HLOD 셀은 주
    // 본문을 바꾸지 않아야 해서 쓴다(Docs/Design/Hlod 5.1절).
    bool persistentRowsInCells = false;
};

// 셀 나누기의 결과다. 모든 입력 행은 persistentRows나 셀 하나에, 모든 공간 자료는 셀 하나에 정확히
// 한 번 든다.
struct StreamingPartition {
    explicit StreamingPartition(Allocator& allocator) noexcept
        : persistentRows(allocator), cells(allocator), issues(allocator) {
    }

    // 주 본문에 남는 행이다(공간 밖이고 층 없음 — 3.5절). StreamingDescriptorLess 순이다.
    Array<uint32> persistentRows;
    // 셀이다. (격자, 공간 셀 먼저, 단계, x, y, z, 층 목록) 순이다. 행도 공간 자료도 없는
    // 셀은 없다.
    Array<StreamingCellPlan> cells;
    // 경고와 오류다. 부르는 쪽이 로그로 적는다.
    Array<StreamingPartitionIssue> issues;
};

// 행을 참조로 묶고(3.2절) 묶음을 셀에 놓는다(3.3절). 전역 상태·로그·파일을 쓰지 않는 순수
// 계산이고 같은 입력(행 순서는 무관)에 같은 셀을 낸다.
//
// 규칙:
// - 참조(강한·weak)로 이어진 행은 방향과 무관하게 한 묶음이고 늘 같은 셀에 든다. 표에 없는
//   entity를 가리키는 참조는 무시한다.
// - 묶음 안에서 공간 로드·층·격자가 다르면 각각 공간 밖·층 없음·주 격자로 맞추고 issue를 남긴다.
// - 공간 자료는 행과 묶지 않는다. placement가 고른 셀에 들고 content만큼 셀 내용 상자를 넓힌다.
// - 층 조합이 다르면 같은 칸이어도 다른 셀이다. Editor 종류 층은 조용히 뺀다.
//
// 오류: InvalidArgument(layerTypes 크기 다름, 격자나 층이 uint16 번호를 넘음, issue 종류의 "오류"
// 다섯 — 어느 행이나 자료인지는 out.issues의 마지막에 남는다), 할당 실패와 격자 이름 읽기 실패는
// 그대로. 실패하면 out의 행과 셀은 비고 issues만 남는다.
//
// 사용 예:
//   StreamingPartition plan(allocator);
//   const StreamingPartitionInput input{settings.streaming, names, layerTypes.View(),
//                                       level.streamingDescriptors.View()};
//   if (auto built = BuildStreamingPartition(input, plan); !built) {
//       return built;
//   }
ROCKS_WORLDSTREAMINGEDITOR_API Result<void>
BuildStreamingPartition(const StreamingPartitionInput& input, StreamingPartition& out) noexcept;

} // namespace rocks
