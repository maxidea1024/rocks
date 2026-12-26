#pragma once

#include <Animation/AnimationClip.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

// 두 클립의 마커가 같은 순서의 되풀이인지 보는 함수다(Docs/Design/AnimationRuntime 8.5절). 그러면
// 마커 좌표의 덧셈으로 서로 맞출 수 있다.
//
// 사용 예:
//   AppendSyncMarkers(leader.syncMarkers.View(), length, common, names, seconds);
//   const uint32 period = FindSyncMarkerPeriod(names.View());
//   const Optional<uint32> phase = FindSyncMarkerPhase(names.View().Left(period), others.View());

// markers 가운데 이름이 common에 있는 것의 이름과 시간을 두 배열의 끝에 더한다. common이 비었으면
// 모두다. 이름이 같고 시간이 거의 같은 이웃은 하나로 본다. 클립의 처음과 끝에 놓인 같은 이름의 둘도
// 하나다. 반복하면 같은 순간이기 때문이다.
//
// 오류: 할당 실패. 이때 두 배열에 일부가 남을 수 있다.
// 계약: markers는 시간 순서이고 [0, playLength] 안이다.
ROCKS_ANIMATIONRUNTIME_API Result<void>
AppendSyncMarkers(Span<const ClipSyncMarker> markers, double playLength, Span<const Name> common,
                  Array<Name>& names, Array<double>& seconds) noexcept;

// 되풀이되는 가장 짧은 순서의 길이다. [L, R, L, R]이면 2다. names가 비었으면 0이다.
ROCKS_ANIMATIONRUNTIME_API uint32 FindSyncMarkerPeriod(Span<const Name> names) noexcept;

// names에서 edge와 edge + 1을 포함하고, common을 되풀이한 줄의 한 토막과 같은 가장 긴 부분이다.
// 반복하지 않는 재생이 쓴다. 앞뒤로 다른 동작이 이어져 있어도 가운데의 걸음만으로 맞출 수 있다.
struct SyncMarkerRun {
    uint32 first = 0;
    // 0이면 그런 부분이 없다. 있으면 2 이상이다.
    uint32 count = 0;
    // names[first]가 있는 common의 자리다.
    uint32 phase = 0;
};

// 길이가 같은 것이 여럿이면 phase가 가장 작은 것이다.
// 계약(ROCKS_ASSERT): common은 비어 있지 않고 edge + 1은 names의 번호다.
ROCKS_ANIMATIONRUNTIME_API SyncMarkerRun FindSyncMarkerRun(Span<const Name> common,
                                                           Span<const Name> names,
                                                           uint32 edge) noexcept;

// names가 common의 되풀이면 names[0]이 있는 common의 자리다. [L, R]과 [R, L, R, L]이면 1이다.
// 되풀이가 아니거나 names가 비었으면 비어 있다.
// 계약(ROCKS_ASSERT): common은 비어 있지 않고, 그 안에 되풀이가 없다(FindSyncMarkerPeriod가 구한
// 길이다). 그래서 자리는 하나뿐이다.
ROCKS_ANIMATIONRUNTIME_API Optional<uint32> FindSyncMarkerPhase(Span<const Name> common,
                                                                Span<const Name> names) noexcept;

} // namespace rocks
