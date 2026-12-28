#pragma once

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Ignis/BakeDiagnostic.h>
#include <Ignis/BakePublishLevelResult.h>
#include <Ignis/LightBakeLevelStatistics.h>
#include <Ignis/LightBakeResult.h>
#include <Ignis/LightBakeVolumeStatistics.h>
#include <Progress/ProgressTypes.h>

namespace rocks {

// 끝난 굽기의 보고다(Docs/Design/Ignis 14.16.4절). 배열은 모듈 기본 allocator를 쓴다.
struct ROCKS_IGNIS_API LightBakeOutcome {
    LightBakeOutcome() noexcept;
    LightBakeOutcome(LightBakeOutcome&&) noexcept = default;
    LightBakeOutcome& operator=(LightBakeOutcome&&) noexcept = default;

    LightBakeResult result = LightBakeResult::Cancelled;
    // 추출·worker·만들기·게시의 진단이다. 앞의 셋은 (code, objectKey, detail) 순이고 게시의 것이
    // 뒤에 온다.
    Array<BakeDiagnostic> diagnostics;
    // 게시한 Level마다의 결과다(에셋 id 순). 게시를 시작하지 않았으면 빈다.
    Array<BakePublishLevelResult> levels;
    // 계산을 마친 Level마다의 통계다(에셋 id 순). 게시하지 않고 쓰기만 한 때도 있다.
    Array<LightBakeLevelStatistics> statistics;
    // 볼륨 라이트맵 전체의 통계다. statistics와 같은 때에 있다.
    LightBakeVolumeStatistics volume;
    // 이번에 굽지 않았는데 구운 조명이 지금 장면과 맞지 않는 Level이다(에셋 id 순). 다시 구워야
    // 한다. 구울 때와 World에 있는 Level이 다르면 견줄 수 없으므로 넣지 않는다.
    Array<AssetId> staleLevels;
    // 진단으로 나타낼 수 없는 실패다: 메모리 부족, 폴더를 만들 수 없음 등. 없으면 None이다.
    ErrorCode error = ErrorCode::None;
    // 실패로 끝낸 진행 작업이다(ProgressHub). 진행을 보이는 쪽이 이 실패를 이미 알리므로, 결과를
    // 따로 알리는 쪽은 같은 실패를 다시 알리지 않는다. 진행 작업이 없었으면 NoProgressTask다.
    ProgressTaskId failedTask = NoProgressTask;
    // 라이트맵을 구운 물체(컴포넌트)와 만든 atlas의 수다.
    uint32 bakedObjects = 0;
    uint32 atlases = 0;
    // 단계마다 걸린 시간이다.
    uint64 extractNanoseconds = 0;
    uint64 bakeNanoseconds = 0;
    uint64 publishNanoseconds = 0;
};

} // namespace rocks
