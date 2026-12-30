#pragma once

#include <AnimationRuntime/ClipEventHit.h>
#include <AnimationRuntime/ClipTravel.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks {

struct ClipEvent;

// startTime에서 deltaTime만큼 재생한 구간에 걸린 이벤트를 out 뒤에 덧붙인다(Docs/Design/
// AnimationRuntime 8.1절, UE UAnimSequenceBase::GetAnimNotifies). 끝을 넘으면 loop일 때
// 처음(역재생이면 끝)부터 이어서 뽑는다. 시간 0·playLength에 놓인 이벤트는 1e-4 안쪽으로 옮겨
// 판정한다(UE trigger offset). 구간 이벤트(duration > 0)는 구간과 겹치면 걸리고, 이동이 0이면 구간
// 이벤트만 걸린다.
//
// 사용 예:
//   hits.Clear();
//   if (auto found = ExtractClipEvents(clip.events.View(), length, previousTime, delta, clip.loop,
//                                      hits);
//       !found) { return found; }
//
// 결과: 할당 실패면 그 오류이고 out 내용은 정하지 않는다. 스레드: 입력을 읽기만 한다.
ROCKS_ANIMATIONRUNTIME_API Result<void> ExtractClipEvents(Span<const ClipEvent> events,
                                                          float playLength, float startTime,
                                                          float deltaTime, bool loop,
                                                          Array<ClipEventHit>& out) noexcept;

// 위와 같되 지나간 구간을 시작과 끝 시간으로 받는다. 다음 진행의 시작이 이번 진행의 끝과 같은
// 값이면 두 진행의 경계에 놓인 이벤트도 꼭 한 번 걸린다. 비용은 travel.loops에 비례하므로 부르는
// 쪽이 상한을 둔다. 두 시간은 0에서 playLength까지다.
ROCKS_ANIMATIONRUNTIME_API Result<void> ExtractClipEvents(Span<const ClipEvent> events,
                                                          float playLength,
                                                          const ClipTravel& travel,
                                                          Array<ClipEventHit>& out) noexcept;

} // namespace rocks
