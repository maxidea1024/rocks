#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <LevelAssets/HlodGridRecord.h>
#include <Object/AssetId.h>
#include <World/Streaming/WorldStreamingSettings.h>

// HLOD 층의 결과를 담을 격자를 레벨 설정으로 정한다(Docs/Design/Hlod 2.2절). 굽기가 격자를 정하고,
// 쿠킹이 다시 정해 보아 설정이 바뀌었는지 안다.
namespace rocks {

// 격자가 필요한 결과 하나다. 대신이 하나라도 나온 것만 적는다.
struct HlodGridUse {
    // settings의 보통 격자 번호다(WorldStreamingSettings::Grid).
    uint32 sourceGrid = 0;
    uint8 stage = 0;
    AssetId layer;
};

// 격자를 정하지 못한 까닭이다.
enum class HlodGridProblem : uint8 {
    None,
    // 사용자 격자 하나에 두 단계의 결과가 든다.
    TwoStages,
    // 자동 격자의 셀 크기나 범위가 int32를 넘는다.
    TooLarge
};

struct HlodGridPlan {
    explicit HlodGridPlan(Allocator& allocator) noexcept : grids(allocator), gridOfUse(allocator) {
    }

    // 쓴 격자다. 단계 순, 그 안에서 이름 순이고 겹치지 않는다(LevelHlodData::grids의 차례).
    Array<HlodGridRecord> grids;
    // uses와 같은 차례의 grids 번호다.
    Array<uint16> gridOfUse;
    // None이 아니면 problemUse가 첫 문제의 uses 번호이고 두 배열은 비어 있다.
    HlodGridProblem problem = HlodGridProblem::None;
    uint32 problemUse = 0;
};

// uses마다 격자를 정한다. 소스 격자와 층이 맞는 settings.hlodGrids의 원소가 있으면 그것이고, 없으면
// 단계마다 하나인 자동 격자다. 자동 격자의 크기와 범위는 같은 소스 격자에서 앞 단계가 쓴 공간 격자
// 가운데 가장 큰 값의 두 배다(단계 0은 소스 격자의 두 배). 단계 n의 답은 n보다 앞 단계의 uses에만
// 달려 있어, 굽기는 단계마다 uses를 늘려 가며 부를 수 있다. names에는 격자 이름을 등록한다.
//
// 오류: InvalidArgument(격자 번호나 단계가 범위 밖), CapacityExceeded(격자가 uint16을 넘음), 이름
// 등록과 읽기 실패, 할당 실패. 설정의 문제는 오류가 아니라 out.problem이다.
//
// 사용 예:
//   HlodGridPlan plan(allocator);
//   const HlodGridUse uses[] = {{0, 0, layer}};
//   if (auto planned = PlanHlodGrids(settings, names, uses, plan); !planned) {
//       return planned;
//   }
ROCKS_WORLDSTREAMINGEDITOR_API Result<void> PlanHlodGrids(const WorldStreamingSettings& settings,
                                                          NamePool& names,
                                                          Span<const HlodGridUse> uses,
                                                          HlodGridPlan& out) noexcept;

} // namespace rocks
