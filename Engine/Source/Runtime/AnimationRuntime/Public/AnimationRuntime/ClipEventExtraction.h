#pragma once

#include <AnimationRuntime/ClipEventHit.h>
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

} // namespace rocks
