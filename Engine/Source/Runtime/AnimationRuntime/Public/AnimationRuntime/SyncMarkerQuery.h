#pragma once

#include <AnimationRuntime/ClipMarkerPair.h>
#include <AnimationRuntime/MarkerSyncPosition.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

// 클립 동기 marker 질의다(Docs/Design/AnimationRuntime 8.4절, UE UAnimSequence marker 함수).
// markers는 검증된 클립의 syncMarkers(시간 순·[0, playLength] 안·이름 None 아님)이고 playLength > 0
// 이다(계약). 모두 입력을 읽기만 하고 스레드 안전성은 입력을 바꾸지 않는 한 보장된다.
//
// 사용 예(follower 시간 맞추기):
//   ClipMarkerPair previous, next;
//   float time = currentTime;
//   FindMarkersForPosition(clip.syncMarkers.View(), length, leaderPosition, clip.loop, previous,
//                          next, time);
namespace rocks {

struct ClipSyncMarker;

// out을 비우고 markers의 이름을 처음 나온 순서로 한 번씩 넣는다(UE UniqueMarkerNames). 결과: 할당
// 실패면 그 오류이고 out 내용은 정하지 않는다.
ROCKS_ANIMATIONRUNTIME_API Result<void> CollectUniqueMarkerNames(Span<const ClipSyncMarker> markers,
                                                                 Array<Name>& out) noexcept;

// time 앞·뒤의 validNames marker를 찾는다(UE GetMarkerIndicesForTime). 없으면 Boundary(앞
// timeToMarker = −time, 뒤 = playLength − time)다. loop면 앞·뒤 바퀴의 marker도 본다. marker와 같은
// 시간이면 뒤로 본다.
ROCKS_ANIMATIONRUNTIME_API void FindMarkersForTime(Span<const ClipSyncMarker> markers,
                                                   float playLength, float time, bool loop,
                                                   Span<const Name> validNames,
                                                   ClipMarkerPair& previous,
                                                   ClipMarkerPair& next) noexcept;

// 두 marker 번호와 time으로 marker 공간 위치를 만든다(UE GetMarkerSyncPositionFromMarkerIndicies).
// 번호는 ClipMarkerBoundary이거나 markers 범위 안이어야 한다(계약 — 어기면 assert).
ROCKS_ANIMATIONRUNTIME_API MarkerSyncPosition
MakeMarkerSyncPosition(Span<const ClipSyncMarker> markers, float playLength, int32 previousIndex,
                       int32 nextIndex, float time) noexcept;

// previous·next 번호와 위치 비율로 클립 시간([0, playLength])을 구하고 두 timeToMarker를 채운다(UE
// GetCurrentTimeFromMarkers). 번호는 Boundary이거나 범위 안이어야 한다(계약).
ROCKS_ANIMATIONRUNTIME_API float TimeFromMarkers(Span<const ClipSyncMarker> markers,
                                                 float playLength, ClipMarkerPair& previous,
                                                 ClipMarkerPair& next, float position) noexcept;

// marker 공간 위치를 이 클립의 marker 짝과 시간으로 바꾼다(UE GetMarkerIndicesForPosition). time은
// 입력(지금 시간 — 반복이면 가장 가까운 짝을 고르는 기준)이자 출력이다. 반복이 아니면 time은 그대로
// 두고 그 앞·뒤의 이름 맞는 marker만 찾는다. 위치의 이름이 markers에 없으면 계약 위반이다(assert).
ROCKS_ANIMATIONRUNTIME_API void FindMarkersForPosition(Span<const ClipSyncMarker> markers,
                                                       float playLength,
                                                       const MarkerSyncPosition& position,
                                                       bool loop, ClipMarkerPair& previous,
                                                       ClipMarkerPair& next, float& time) noexcept;

// 이름이 위치와 같은 이웃 marker 짝의 시간이다(UE
// Get{First,Next,Prev}MatchingPosFromMarkerSyncPos). First는 첫 짝(없으면 0), Next는 start 이후 첫
// 짝(없으면 start), Previous는 start 이전 마지막 짝(없으면 start)이다. 위치 이름이 None이면
// 0·start다.
ROCKS_ANIMATIONRUNTIME_API float FirstMatchingTime(Span<const ClipSyncMarker> markers,
                                                   const MarkerSyncPosition& position) noexcept;
ROCKS_ANIMATIONRUNTIME_API float NextMatchingTime(Span<const ClipSyncMarker> markers,
                                                  const MarkerSyncPosition& position,
                                                  float start) noexcept;
ROCKS_ANIMATIONRUNTIME_API float PreviousMatchingTime(Span<const ClipSyncMarker> markers,
                                                      const MarkerSyncPosition& position,
                                                      float start) noexcept;

} // namespace rocks
