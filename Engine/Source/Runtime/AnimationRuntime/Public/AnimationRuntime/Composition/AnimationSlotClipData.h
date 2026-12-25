#pragma once

#include <Animation/Composition/AnimationCompositionValidation.h>
#include <AnimationRuntime/Composition/AnimationCompositionClip.h>
#include <AnimationRuntime/Composition/AnimationSlotClipSettings.h>
#include <AnimationRuntime/Composition/AnimationSlotGroupMember.h>
#include <Core/Containers/Array.h>
#include <Object/AssetId.h>

namespace rocks {

struct AnimationCompositionData;

// 에셋 없이 슬롯에 재생할 클립 하나의 자료다(Docs/Design/AnimationComposition 6.10절 — UE Play
// Slot Animation as Dynamic Montage의 클립). 에셋 객체를 쥐지 않는다. ReadAnimationSlotClipData로
// 한 번 만들고, 재생할 때마다 BuildAnimationSlotClipComposition으로 그 재생의 컴포지션 자료를
// 만든다.
//
// 수명: 할당기는 이 값과 이것으로 만든 컴포지션 자료보다 오래 살아야 한다. 스레드: 만든 뒤에는 여러
// 스레드가 동시에 읽어도 된다.
struct AnimationSlotClipData {
    explicit AnimationSlotClipData(Allocator& allocator) noexcept
        : slots(allocator), clips(allocator) {
    }

    // 클립 스켈레톤의 대표 에셋 id다.
    AssetId skeleton;
    // 재생 자료의 하나뿐인 섹션 이름이다(DefaultAnimationCompositionSectionName).
    Name section;
    // 스켈레톤의 모든 슬롯이다. DefaultSlot은 늘 있다.
    Array<AnimationSlotGroupMember> slots;
    // 0번이 재생할 클립이다. 가산 기준 클립이 있으면 1번이다.
    Array<AnimationCompositionClip> clips;
};

// clip과 그 스켈레톤, 가산 기준 클립에서 out을 만든다.
//
// 사용 예(로드가 끝났을 때, 에셋 범위 안):
//   AnimationSlotClipData data(allocator);
//   AnimationCompositionDiagnostic failure;
//   if (auto read = ReadAnimationSlotClipData(registry, access, clip, data, &failure); !read) {
//       Log::Error(..., AnimationCompositionIssueName(failure.issue));
//   }
//
// 인자: clip은 registry의 AnimationClip이다. registry에 Name pool이 있어야 한다.
// 오류: 클립이나 스켈레톤이 풀리지 않으면 Resolve의 오류(MissingClip, MissingSkeleton), 기준 클립이
// 풀리지 않거나 스켈레톤이 다르면 BaseClip, 클립의 rateScale이 0이거나 유한하지 않으면 SegmentRate,
// 길이가 0이면 Length, 재생 데이터를 읽지 못하면 ClipPlayback, 할당 실패다. 규칙 위반의 오류 코드는
// InvalidArgument다. 실패하면 out은 그대로다.
// 스레드: registry의 소유 스레드.
ROCKS_ANIMATIONRUNTIME_API Result<void>
ReadAnimationSlotClipData(ObjectRegistry& registry, const ObjectAccessContext& access,
                          ObjectHandle clip, AnimationSlotClipData& out,
                          AnimationCompositionDiagnostic* failure = nullptr) noexcept;

// settings의 값이 쓸 수 있는지다. 스켈레톤에 슬롯이 있는지와 재생 길이는 클립을 읽어야 안다.
ROCKS_ANIMATIONRUNTIME_API bool
IsValidAnimationSlotClipSettings(const AnimationSlotClipSettings& settings) noexcept;

// clip을 settings대로 재생하는 컴포지션 자료를 out에 만든다. 섹션 하나, 트랙 하나다. 클립 데이터는
// 복사하지 않고 함께 쥔다.
//
// 오류: IsValidAnimationSlotClipSettings가 거짓이거나 재생 길이를 float로 나타낼 수 없으면
// InvalidArgument, 스켈레톤에 없는 슬롯이면 NotFound, 할당 실패다. 실패하면 out은 그대로다.
ROCKS_ANIMATIONRUNTIME_API Result<void>
BuildAnimationSlotClipComposition(const AnimationSlotClipData& clip,
                                  const AnimationSlotClipSettings& settings,
                                  AnimationCompositionData& out) noexcept;

} // namespace rocks
