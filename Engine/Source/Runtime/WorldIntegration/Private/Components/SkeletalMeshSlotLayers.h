#pragma once

#include <AnimationRuntime/Attributes/AnimationAttributeBlender.h>
#include <AnimationRuntime/BoneMaskWeight.h>
#include <AnimationRuntime/Composition/AnimationSlotPlayback.h>
#include <AnimationRuntime/Composition/AnimationSlotScratch.h>
#include <AnimationRuntime/PerBoneBlendScratch.h>
#include <AnimationRuntime/PoseChannels.h>
#include <AnimationRuntime/RequiredBones.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

class AnimationCompositionPlayer;
class RootMotionAccumulator;
struct AnimationSlotLayer;
struct AnimationSlotOptions;
struct SkinnedMeshShared;

// 컴포지션 재생을 슬롯 레이어 순서로 pose에 덮는다(Docs/Design/AnimationComposition 7.2절). 본
// 마스크와 작업 버퍼를 갖고 있어 프레임마다 할당하지 않는다. WorldIntegration 비공개 타입이다.
//
// 사용 예(pose 평가 한 번):
//   if (auto ready = layers.Prepare(mesh, component.SlotLayers()); !ready) { return ready; }
//   auto covered = layers.SkipCovered(player);
//   if (!covered) { return ...; }
//   if (!covered.Value()) { /* local과 channels에 바탕을 계산한다 */ }
//   if (auto done = layers.Evaluate(mesh, required, player, options, local, channels); !done) {
//       // covered였으면 바탕을 계산해 쓴다.
//   }
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: World의 게임 스레드 전용이다.
class SkeletalMeshSlotLayers {
public:
    explicit SkeletalMeshSlotLayers(Allocator& allocator) noexcept;

    SkeletalMeshSlotLayers(const SkeletalMeshSlotLayers&) = delete;
    SkeletalMeshSlotLayers& operator=(const SkeletalMeshSlotLayers&) = delete;

    // 레이어 설정이 바뀌었다. 다음 Prepare가 마스크를 다시 만든다.
    void Invalidate() noexcept;

    // mesh와 layers에 맞는 마스크가 있게 한다. 바뀐 것이 없으면 바로 돌아온다. layers가 비어 있으면
    // 온몸을 덮는 DefaultSlot 하나로 본다. 스켈레톤에 없는 본은 Warning을 내고 건너뛴다. 다음
    // Evaluate는 SkipCovered를 부르기 전까지 모든 레이어를 평가한다.
    // 오류: 할당 실패. 다음 호출이 다시 만든다.
    Result<void> Prepare(const SkinnedMeshShared& mesh,
                         Span<const AnimationSlotLayer> layers) noexcept;

    // slot을 덮는 레이어가 있는지다. Prepare가 성공한 뒤에 부른다.
    bool Covers(Name slot) const noexcept;

    // 뒤의 레이어가 온몸을 모두 덮어 보이지 않는 앞 레이어를 찾는다. 다음 Evaluate는 보이는
    // 레이어부터 평가한다. 바탕까지 모두 가려졌으면 참이고, 그때 Evaluate는 local과 커브의 앞선
    // 내용을 쓰지 않는다. 속성은 평가하지 않는 본의 것이 남으므로 부르는 쪽이 비운다. 오류: 할당
    // 실패.
    //
    // 계약(ROCKS_ASSERT): Prepare가 성공했다.
    Result<bool> SkipCovered(const AnimationCompositionPlayer& player) noexcept;

    // player의 재생을 레이어 순서로 local과 channels에 덮는다. required의 평가 목록 칸만
    // 바꾼다. SkipCovered를 부른 뒤 player를 바꾸지 않고 부른다. options는 클립을 평가하는
    // 방식이다.
    // 오류: 할당 실패. 그때 local과 channels는 끝난 레이어까지의 결과다. SkipCovered가 참이었으면
    // 정해지지 않으므로 부르는 쪽이 바탕을 계산한다.
    //
    // 계약(ROCKS_ASSERT): 같은 mesh로 Prepare가 성공했고 local의 길이는 메시 본 수다.
    Result<void> Evaluate(const SkinnedMeshShared& mesh, const RequiredBones& required,
                          const AnimationCompositionPlayer& player,
                          const AnimationSlotOptions& options, Span<Transform3f> local,
                          PoseChannels& channels) noexcept;

    // player가 이번 프레임에 모은 root motion을 화면에 보이는 비율로 motion에 섞는다(8.3절). 뒤의
    // 레이어가 덮은 만큼 앞 레이어의 몫이 줄고, 가지만 덮는 레이어는 root 본의 가중만큼만 덮는다.
    // 돌려주는 값은 모든 레이어를 지나 단일 클립에 남는 비율(0–1)이다. 오류: 할당 실패.
    //
    // 계약(ROCKS_ASSERT): Prepare가 성공했다.
    Result<float> BlendRootMotion(const AnimationCompositionPlayer& player,
                                  RootMotionAccumulator& motion) noexcept;

private:
    // 준비한 레이어 하나다.
    struct Layer {
        Name slot;
        bool isWholeBody = true;
        // isWholeBody가 아니면 masks_와 boneMarks_에서 시작하는 칸이다. 길이는 메시 본 수다.
        usize firstMask = 0;
    };

    Result<void> Build(const SkinnedMeshShared& mesh,
                       Span<const AnimationSlotLayer> layers) noexcept;
    // mask의 가중이 있는 본과 그 조상, 가상 본의 대상을 marks에 표시한다.
    Result<void> MarkMaskBones(const SkinnedMeshShared& mesh, Span<const BoneMaskWeight> mask,
                               Span<uint8> marks) noexcept;
    // 마스크를 쓰는 레이어의 pose_와 channels_를 local과 channels에 본별로 블렌드한다. required는
    // 그 레이어에 필요한 본이다.
    Result<void> BlendMasked(const SkinnedMeshShared& mesh, const RequiredBones& required,
                             const Layer& layer, Span<Transform3f> local,
                             PoseChannels& channels) noexcept;
    // 속성의 몫이다. required 밖의 본은 channels의 속성을 그대로 둔다.
    Result<void> BlendMaskedAttributes(const RequiredBones& required,
                                       Span<const BoneMaskWeight> mask,
                                       const AnimationAttributeSet& base) noexcept;

    Array<Layer> layers_;
    // 마스크를 쓰는 레이어마다 메시 본 수만큼 이어 둔다.
    Array<BoneMaskWeight> masks_;
    Array<BoneMaskWeight> skeletonMask_;
    // masks_와 같은 칸이다. 가지를 계산할 때 필요한 본이면 1이다.
    Array<uint8> boneMarks_;
    // 표시를 만드는 작업 버퍼와, 평가할 본에서 지금 레이어에 필요한 것만 남긴 목록이다.
    Array<uint16> maskBones_;
    RequiredBones layerRequired_;
    // 준비한 메시 사본의 번호다. 0이면 준비하지 않았다.
    uint64 meshGeneration_ = 0;
    // 설정이 비어 있어 DefaultSlot 하나를 쓰는지다.
    bool usesDefault_ = false;
    // Evaluate가 시작할 레이어다(SkipCovered).
    usize firstVisible_ = 0;

    Array<AnimationSlotPlayback> playbacks_;
    // 슬롯 하나의 결과와, 그것을 본별로 블렌드한 결과다.
    Array<Transform3f> pose_;
    Array<Transform3f> blended_;
    PoseChannels channels_;
    PoseChannels blendedChannels_;
    AnimationAttributeBlender attributeBlender_;
    AnimationSlotScratch scratch_;
    PerBoneBlendScratch blendScratch_;
};

// 슬롯 하나를 쓰는 재생(playbacks)이 player의 마지막 프레임에 낸 움직임을 motion에 섞는다. share는
// 이 슬롯이 결과에서 차지하는 비율이다. 움직임은 컴포지션의 첫 트랙이 쓰는 슬롯에서만
// 나온다(AnimationComposition 8.3절). 돌려주는 값은 슬롯이 덮고 바탕에 남는 비율(0–1)이다.
float BlendSlotRootMotion(const AnimationCompositionPlayer& player,
                          Span<const AnimationSlotPlayback> playbacks, float share,
                          RootMotionAccumulator& motion) noexcept;

} // namespace rocks
