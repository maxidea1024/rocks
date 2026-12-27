#pragma once

#include <AnimationRuntime/ClipEventFilterContext.h>
#include <AnimationRuntime/ClipEventHit.h>
#include <AnimationRuntime/QueuedClipEvent.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks {

struct ClipEvent;
class RandomStream;

// ExtractClipEvents가 뽑은 hits 가운데 이 인스턴스가 낼 것을 hits 순서로 queue 뒤에 덧붙인다
// (Docs/Design/AnimationRuntime 8.2절, UE FAnimNotifyQueue::AddAnimNotifiesToDest). 조건은
// 앞에서부터 본다: leader 또는 triggerOnFollower, triggerOnDedicatedServer 또는 전용 서버 아님,
// triggerWeightThreshold ≤ instanceWeight, 거르기(Lod면 filterLod > predictedLod), 확률(구간
// 이벤트는 늘 통과, 아니면 random.NextFloat01() < triggerChance — 앞 조건이 거짓이면 난수를 뽑지
// 않는다). 구간 이벤트는 같은 것(source·eventIndex)이 queue에 이미 있으면 넣지 않는다(먼저 들어간
// reachedEnd가 남고, fromInactive는 하나라도 활성이면 거짓이 된다).
//
// 사용 예:
//   if (auto queued = QueueClipEvents(clip.events.View(), &clip, hits.View(), context, random,
//                                     queue);
//       !queued) { return queued; }
//
// 인자: hits의 eventIndex는 events 범위 안이어야 한다(계약 — 어기면 assert). 결과: 할당 실패면 그
// 오류이고 queue 내용은 정하지 않는다. 스레드: random과 queue를 바꾼다.
ROCKS_ANIMATIONRUNTIME_API Result<void>
QueueClipEvents(Span<const ClipEvent> events, const void* source, Span<const ClipEventHit> hits,
                const ClipEventFilterContext& context, RandomStream& random,
                Array<QueuedClipEvent>& queue) noexcept;

} // namespace rocks
