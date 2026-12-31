#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <SkeletonView/MeshWire.h>

namespace rocks::editor {

class AnimationGraphPoseWatching;
class AnimationPreviewSkeleton;
class SceneViewElements;
class SkeletonPose;
struct AnimationGraphPoseWatch;
struct AnimationGraphWatchedPose;

// 지켜보는 노드들의 자세를 그래프 창의 viewport에 그린다(Docs/Design/AnimationGraph 28.6절). 보이는
// 캐릭터의 자리에 지켜보는 것의 색으로 뼈대를 얹는다. 뼈대와 소켓의 표시(AnimationPreviewSkeleton)
// 다음에 불리고, 고를 수 없다. UI 스레드 전용이다.
//
// 사용 예(창):
//   drawing_.Start(watching_, *preview_->Panel()->Skeleton());
//   if (drawing_.TakeChange()) { preview_->RequestRedraw(); }   // 프레임마다, watching_.Update 뒤
//   drawing_.Stop();                                            // 미리 보기를 놓기 전
class AnimationGraphPoseDrawing final {
public:
    explicit AnimationGraphPoseDrawing(Allocator& allocator) noexcept : lines_(allocator) {
    }

    ~AnimationGraphPoseDrawing() noexcept;

    AnimationGraphPoseDrawing(const AnimationGraphPoseDrawing&) = delete;
    AnimationGraphPoseDrawing& operator=(const AnimationGraphPoseDrawing&) = delete;

    // skeleton이 그릴 때마다 함께 그리게 한다. skeleton은 Stop까지 산다.
    void Start(const SharedPtr<AnimationGraphPoseWatching>& watching,
               AnimationPreviewSkeleton& skeleton) noexcept;
    // 여러 번 불러도 된다.
    void Stop() noexcept;

    // 마지막 TakeChange 뒤에 지켜보는 것이나 그 자세가 바뀌었는지다. 바뀌었으면 다시 그려야 한다.
    bool HasChanged() const noexcept;
    bool TakeChange() noexcept;

    // skeleton이 자세를 읽은 뒤에 부른다. pose는 World 자리의 지금 자세다. lines를 넘지 않는 데까지
    // 켠 차례로 그린다. Start 전이면 무동작이다. 오류: 할당 실패.
    Result<void> Draw(const SkeletonPose& pose, usize lines, SceneViewElements& out) noexcept;

private:
    // 보이는 캐릭터에 얹을 수 있는 자세면 그것이고 아니면 null이다.
    const AnimationGraphWatchedPose* DrawnPose(const AnimationGraphPoseWatch& watch,
                                               const SkeletonPose& pose) const noexcept;
    Result<void> DrawPose(const AnimationGraphWatchedPose& watched, uint32 color,
                          const SkeletonPose& pose, SceneViewElements& out) noexcept;

    SharedPtr<AnimationGraphPoseWatching> watching_;
    AnimationPreviewSkeleton* skeleton_ = nullptr;
    Array<MeshWireLine> lines_;
    uint64 shownWatches_ = 0;
    uint64 shownPoses_ = 0;
    // 선이 너무 많아 그리지 않은 것이 있다. 같은 까닭의 Warning을 되풀이하지 않는다.
    bool isLimited_ = false;
};

} // namespace rocks::editor
