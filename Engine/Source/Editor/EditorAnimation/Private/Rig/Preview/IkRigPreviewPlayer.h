#pragma once

#include "../../Blend/Preview/AnimationBlendPlayState.h"

#include <Animation/Composition/AnimationCompositionHandle.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class SkeletalMeshComponent;
struct AnimationCompositionShared;

} // namespace rocks

namespace rocks::editor {

// 진행한 뒤의 재생이다.
struct IkRigPreviewPlayback {
    // 처음(0)부터 끝(1)까지의 비율이다.
    double position = 0.0;
    // 한 바퀴의 시간(초)이다. 로드하기 전이면 앞의 값이고, 한 장이면 0이다.
    double length = 0.0;
    // 캐릭터가 에셋의 자세를 보이고 있다.
    bool isShown = false;
    // 로드가 끝났는데 보이지 못한다.
    bool hasFailed = false;
    bool hasRootMotion = false;
    // 이번 진행에서 처음으로 돌아갔다.
    bool hasLooped = false;
    // 반복하지 않는 재생이 끝에 닿았다.
    bool hasEnded = false;
};

// IK Rig 창의 캐릭터가 애니메이션 하나를 재생하게 한다(Docs/Design/IkRig 6.8절): 클립과 블렌드는
// 단일 재생으로, 컴포지션은 첫 트랙의 슬롯을 온몸에 보인다. 고른 것이 없으면 기준 자세다. 진행은
// 부르는 쪽이 한다. UI 스레드 전용이다.
//
// 사용 예(AnimationPreview의 Drive):
//   player.Choose(walk, false);
//   ...프레임마다...
//   (void)player.Prepare(mesh);
//   const AnimationBlendPlayStep step = state.Take(seconds, true, seen.position, seen.length);
//   (void)player.Follow(mesh, step);
//   ...캐릭터를 진행...
//   const IkRigPreviewPlayback& seen = player.See(mesh, step);
class IkRigPreviewPlayer final {
public:
    explicit IkRigPreviewPlayer(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    IkRigPreviewPlayer(const IkRigPreviewPlayer&) = delete;
    IkRigPreviewPlayer& operator=(const IkRigPreviewPlayer&) = delete;

    // 다음 Prepare부터 처음부터 재생할 에셋이다. 같은 것을 다시 골라도 처음으로 간다. 빈 id면 기준
    // 자세로 돌아간다.
    void Choose(AssetId asset, bool isComposition) noexcept;

    AssetId Asset() const noexcept {
        return asset_;
    }

    // 고른 것이나 메시가 바뀌었으면 다시 넣는다. 메시만 바뀌었으면 보던 자리에서 잇는다. 자리가
    // 건너뛰었으면 참이다. 오류: 재생을 시작하거나 끝내는 오류. 실패한 것은 다시 고르거나 메시가
    // 바뀔 때까지 되풀이하지 않는다.
    Result<bool> Prepare(SkeletalMeshComponent& mesh) noexcept;

    // 자리, 방향, 반복, 멈춤을 준다. Asset이 비어 있으면 할 일이 없다. 오류: 컴포넌트의 오류.
    Result<void> Follow(SkeletalMeshComponent& mesh, const AnimationBlendPlayStep& step) noexcept;

    // 진행한 뒤의 상태를 읽는다. 반복하는 컴포지션이 끝에 닿았으면 처음으로 보낸다.
    const IkRigPreviewPlayback& See(SkeletalMeshComponent& mesh,
                                    const AnimationBlendPlayStep& step) noexcept;

    const IkRigPreviewPlayback& Seen() const noexcept {
        return seen_;
    }

private:
    // 재생하던 것을 놓는다.
    Result<void> Clear(SkeletalMeshComponent& mesh) noexcept;
    Result<void> Put(SkeletalMeshComponent& mesh) noexcept;
    // 로드가 끝난 컴포지션을 시작한다. 새 판이 로드되었으면 그것으로 다시 시작한다.
    Result<bool> StartComposition(SkeletalMeshComponent& mesh) noexcept;
    void SeeSingle(const SkeletalMeshComponent& mesh, const AnimationBlendPlayStep& step,
                   IkRigPreviewPlayback& out) noexcept;
    void SeeComposition(SkeletalMeshComponent& mesh, const AnimationBlendPlayStep& step,
                        IkRigPreviewPlayback& out) noexcept;

    Allocator& allocator_;
    AssetId asset_{};
    bool isComposition_ = false;
    // 고른 뒤 아직 넣지 않았다.
    bool isChosen_ = false;

    // 캐릭터에 넣은 것이다.
    AssetId putMesh_{};
    bool isPut_ = false;
    bool isPutComposition_ = false;
    AnimationCompositionHandle handle_{};
    SharedPtr<const AnimationCompositionShared> composition_;
    bool hasPlayFailed_ = false;
    // 마지막으로 보인 것이 클립이다. 자리의 단위가 다르다(클립은 초, 블렌드는 비율).
    bool isClip_ = false;
    IkRigPreviewPlayback seen_{};
};

} // namespace rocks::editor
