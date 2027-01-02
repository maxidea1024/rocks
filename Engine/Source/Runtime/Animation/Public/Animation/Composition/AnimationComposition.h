#pragma once

#include <Animation/AnimationClip.h>
#include <Animation/Composition/AnimationCompositionBlend.h>
#include <Animation/Composition/AnimationCompositionSection.h>
#include <Animation/Composition/AnimationCompositionSlotTrack.h>
#include <Animation/Composition/AnimationCompositionSubstitution.h>
#include <Base/Compiler.h>
#include <Object/ObjectRefArray.h>
#include <Object/SoftObjectRef.h>
#include <Object/StructRefArray.h>

namespace rocks {

class NamePool;
class ObjectRegistry;

// 새 컴포지션의 첫 섹션 이름이다(UE와 같다).
inline constexpr StringView DefaultAnimationCompositionSectionName{"Default"};

// 애니메이션 컴포지션이다(UE UAnimMontage — Docs/Design/AnimationComposition 4장). 클립 여러 개를
// 슬롯 트랙 위에 이어 붙이고 이름 있는 섹션으로 나눈다. 게임 코드가 재생하고, 섹션을 옮기고,
// 정지한다.
//
// 사용 예(코드로 만들기):
//   AnimationComposition& attack = ...;                       // Registry가 만든 객체
//   InitializeAnimationComposition(attack, names);            // DefaultSlot 트랙과 Default 섹션
//   auto swing = AddAnimationCompositionClip(registry, access, attackHandle, swingClip);
//   AnimationCompositionSegment segment;
//   segment.clip = swing.Value();
//   segment.clipEndTime = 0.8f;
//   (void)attack.slotTracks[0].segments.TryPushBack(segment);
//   AnimationCompositionDiagnostic failure;
//   ValidateAnimationComposition(registry, access, attack, &failure);
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(ScriptType)
class AnimationComposition final : public AnimationAsset {
    ROCKS_GENERATED_BODY()

public:
    explicit AnimationComposition(Allocator& allocator) noexcept
        :
#if ROCKS_WITH_EDITOR_DATA
          substitutions(allocator), previewMesh(allocator), eventTracks(allocator),
#endif
          clips(allocator), slotTracks(allocator), sections(allocator), events(allocator),
          curves(allocator) {
    }

#if ROCKS_WITH_EDITOR_DATA
    // 구성을 가져오는 컴포지션이다(UE ParentAsset — 14장). 비어 있으면 독립된 컴포지션이다. 비어
    // 있지 않으면 이 컴포지션의 내용은 부모의 것이고, 이 객체에서는 skeleton, previewMesh,
    // substitutions만 뜻이 있다. 나머지 필드는 비어 있으므로 바로 읽지 않고
    // ReadMergedAnimationComposition(AnimationTools)으로 합친 것을 읽는다.
    ROCKS_PROPERTY(EditorOnly) ObjectRef<AnimationComposition> parent;
    // 부모의 클립 대신 쓸 클립이다. parent가 비어 있으면 쓰지 않는다.
    ROCKS_PROPERTY(EditorOnly) StructRefArray<AnimationCompositionSubstitution> substitutions;
    // 편집기가 미리 볼 때 쓰는 SkeletalMesh다. 비어 있으면 같은 스켈레톤의 메시에서 고른다.
    // Animation은 Mesh 모듈을 모르므로 타입을 좁히지 않는다.
    ROCKS_PROPERTY(EditorOnly) SoftObjectRef<Object> previewMesh;
    // 편집기가 보이는 이벤트 트랙 이름이다(UE AnimNotifyTracks). 비어 있지 않으면 이벤트의 track은
    // 이 배열의 번호여야 한다.
    ROCKS_PROPERTY(EditorOnly) Array<Name> eventTracks;
#endif

    // 세그먼트가 쓰는 클립이다(Hard). 비어 있는 원소와 같은 클립을 두지 않는다. 세그먼트가 번호로
    // 가리키므로 순서를 바꾸면 세그먼트도 고쳐야 한다.
    ROCKS_PROPERTY() ObjectRefArray<AnimationClip> clips;
    // 슬롯 트랙이다. 첫 트랙이 root motion을 낸다.
    ROCKS_PROPERTY() Array<AnimationCompositionSlotTrack> slotTracks;
    // 시작 시간 순서의 섹션이다. 첫 섹션은 0초에 시작한다.
    ROCKS_PROPERTY() Array<AnimationCompositionSection> sections;
    // 컴포지션 자체의 이벤트다((시간, track) 순). 시간은 타임라인 기준 초다. 즉시 이벤트
    // (ClipEvent::immediate)는 여기에서만 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Events") Array<ClipEvent> events;
    // 컴포지션 자체의 커브다.
    ROCKS_PROPERTY() Array<ClipCurve> curves;
    ROCKS_PROPERTY(Edit, Category = "Blend Option") AnimationCompositionBlend blendIn;
    ROCKS_PROPERTY(Edit, Category = "Blend Option") AnimationCompositionBlend blendOut;
    // 끝에서 몇 초 앞에 블렌드 아웃을 시작할지다. 음수면 블렌드 아웃이 컴포지션 끝과 함께 끝난다.
    ROCKS_PROPERTY(Edit, Category = "Blend Option") float blendOutTriggerTime = -1.0f;
    // 거짓이면 끝 pose를 유지하며 정지 요청을 기다린다.
    ROCKS_PROPERTY(Edit, Category = "Blend Option", DisplayName = "Enable Auto Blend Out")
    bool autoBlendOut = true;
    // 재생 배율에 곱한다(유한).
    ROCKS_PROPERTY(Edit, Category = "Animation") float rateScale = 1.0f;
    // 배율이 1이 아닐 때 구간마다 빠르기를 달리할 커브다(5.5절). curves에 있는 이름이어야 한다.
    // 값이 큰 구간이 더 많이 빨라지거나 느려진다. 비어 있으면 모든 구간의 빠르기가 같다.
    ROCKS_PROPERTY(Edit, Category = "Time Stretch") Name timeStretchCurve;
    // 블렌드 아웃하는 동안 애니메이션 그래프의 재생을 이끌 동기 그룹이다(UE SyncGroup —
    // Docs/Design/AnimationGraph 18.9절). 비어 있으면 이끌지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Sync") Name syncGroup;
    // 동기 마커를 뽑을 트랙의 슬롯이다. slotTracks에 있어야 한다. 비어 있으면 첫 트랙이다.
    // syncGroup이 있을 때만 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Sync") Name syncSlot;
};

// 새 컴포지션에 기본 트랙(DefaultSlot, 세그먼트 없음)과 기본 섹션(Default, 0초)을 넣는다. 에셋을
// 새로 만드는 쪽이 한 번 부른다. 생성자는 이름을 만들 수 없어 비워 둔다(4.1절).
//
// 오류: 트랙이나 섹션이 이미 있으면 AlreadyExists, 이름·할당 실패는 그 오류다. 실패하면
// composition은 그대로다.
ROCKS_ANIMATION_API Result<void> InitializeAnimationComposition(AnimationComposition& composition,
                                                                NamePool& names) noexcept;

// composition의 clips에서 clip의 번호를 돌려준다. 없으면 끝에 더한다.
//
// 오류: null clip InvalidArgument, 풀기·참조 쓰기의 오류(ObjectRegistry::AddReference — clip이
// AnimationClip이 아니면 TypeMismatch), 할당 실패. 실패하면 clips는 그대로다.
ROCKS_ANIMATION_API Result<uint32> AddAnimationCompositionClip(ObjectRegistry& registry,
                                                               const ObjectAccessContext& access,
                                                               ObjectHandle composition,
                                                               ObjectHandle clip) noexcept;

} // namespace rocks
