#pragma once

#include "../AnimationObjectAccess.h"

#include <Animation/Composition/AnimationCompositionSlotTrack.h>
#include <Animation/Composition/AnimationCompositionValidation.h>
#include <AnimationRuntime/SharedAnimationClip.h>
#include <AnimationRuntime/Composition/AnimationCompositionTrack.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/ObjectRegistry.h>

// 에셋에서 재생 자료를 읽는 데 함께 쓰는 조각이다(Docs/Design/AnimationComposition 4.5, 6.10절).
namespace rocks::animation_composition_detail {

using animation_runtime_detail::WithObject;

// 규칙 위반이 아닌 오류(할당, 참조)를 진단에 옮긴다.
Result<void> FailAnimationCompositionRead(AnimationCompositionDiagnostic* failure,
                                          ErrorCode error) noexcept;

// handles의 클립을 순서대로 읽어 clips에 붙이고, 목록에 없는 가산 기준 클립을 그 뒤에 붙인다.
// 진단의 index는 handles의 번호다. 기준 클립이면 그것을 쓰는 가산 클립의 번호다.
//
// 계약: clips는 비어 있다. 실패하면 clips의 내용은 정하지 않는다.
Result<void> ReadAnimationCompositionClips(ObjectRegistry& registry,
                                           const ObjectAccessContext& access,
                                           const Skeleton& skeleton,
                                           Span<const ObjectHandle> handles,
                                           Array<SharedAnimationClip>& clips,
                                           AnimationCompositionDiagnostic* failure) noexcept;

// segments를 앞에서부터 빈틈 없이 out에 놓는다. 길이는 검증과 같은 순서로 더해 같은 값이 나온다.
//
// 계약: out에는 세그먼트가 없다. 세그먼트의 clip은 clips의 번호이고 배율의 곱은 0이 아니다.
Result<void> PlaceAnimationCompositionSegments(Span<const AnimationCompositionSegment> segments,
                                               Span<const SharedAnimationClip> clips,
                                               AnimationCompositionTrack& out) noexcept;

// 자체 이벤트에서 허용 오차만큼 길이를 넘은 시간과 끝을 길이로 맞춘다. 재생 위치는 길이에서 멈춘다.
void FitAnimationCompositionEvents(Span<ClipEvent> events, float length) noexcept;

// 컴포지션 하나가 가질 수 있는 동기 마커의 수다. 짧은 클립을 아주 많이 반복한 세그먼트가 메모리를
// 다 쓰지 않게 한다.
inline constexpr usize MaxAnimationCompositionSyncMarkers = 4096;

// track의 세그먼트가 쓰는 범위 안의 동기 마커를 반복마다 하나씩 타임라인 시간으로 out에 담는다.
// 시간 순서이고 length를 넘지 않는다.
//
// 오류: 할당 실패, 마커가 MaxAnimationCompositionSyncMarkers개를 넘으면 CapacityExceeded다. 계약:
// out은 비어 있다. 세그먼트의 clip은 clips의 번호다.
Result<void> CollectAnimationCompositionSyncMarkers(const AnimationCompositionTrack& track,
                                                    Span<const SharedAnimationClip> clips,
                                                    float length,
                                                    Array<ClipSyncMarker>& out) noexcept;

} // namespace rocks::animation_composition_detail
