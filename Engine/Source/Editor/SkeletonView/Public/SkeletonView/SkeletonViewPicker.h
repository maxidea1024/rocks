#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <SkeletonView/SkeletonItemRef.h>
#include <SkeletonView/SkeletonPose.h>
#include <SkeletonView/SkeletonViewPick.h>

namespace rocks::editor {

class EditorViewportProjection;
class SkeletonModel;
class SkeletonSelection;
struct EditorPreviewPick;
struct EditorViewportMarquee;
struct SkeletonViewFrame;

// 뼈대를 그린 viewport에서 클릭과 사각형으로 본과 소켓을 고른다(Docs/Design/MeshEditor 17.5절 7–8).
// 클릭의 답은 몇 프레임 뒤에 오므로 클릭한 순간의 메시와 LOD를 기억하고, 그사이 바뀌었으면 답을
// 버린다. 메시 편집기와 애니메이션 미리 보기의 도구가 하나씩 갖는다. 소유 스레드 전용이다.
//
// 사용 예(도구):
//   OnClick:        picker_.Remember(pose_);
//   모델이 바뀔 때: picker_.Forget();
//   답이 올 때:     const SkeletonViewPick answer = picker_.Answer(pick, pose_, model);
//                   auto picked = SkeletonViewPicker::Apply(answer, selection);
class ROCKS_SKELETONVIEW_API SkeletonViewPicker final {
public:
    // 클릭한 순간에 그려 둔 자세다. 앞의 클릭은 잊는다.
    void Remember(const SkeletonPose& pose) noexcept {
        click_ = Click{.key = pose.Key()};
    }

    // 기다리는 답을 버린다. 그린 번호가 다른 것을 가리키게 될 때 부른다.
    void Forget() noexcept {
        click_ = {};
    }

    // 기억한 클릭의 답을 읽고 클릭을 잊는다. pose와 model은 지금 것이다. 기억한 클릭이 없거나
    // 그사이 메시나 LOD가 바뀌었거나, 이름을 모르는 본이거나, 없는 번호면 Ignored다.
    SkeletonViewPick Answer(const EditorPreviewPick& pick, const SkeletonPose& pose,
                            const SkeletonModel& model) noexcept;

    // 답대로 고른다. Ctrl은 더하고 빼기만 하므로 빈 곳을 눌러도 고른 것을 지우지 않는다. 오류: 할당
    // 실패(고른 것은 그대로다).
    static Result<void> Apply(const SkeletonViewPick& pick, SkeletonSelection& selection) noexcept;

    // 사각형에 닿은 본이다. 본을 그리지 않는 보기(BoneDrawMode::None)거나 자세가 없으면 비어 있다.
    // 비어 있으면 고른 것을 그대로 둔다(UE FrustumSelect). 오류: 할당 실패.
    static Result<Array<SkeletonItemRef>>
    JointsIn(Allocator& allocator, const EditorViewportMarquee& marquee,
             const SkeletonViewFrame& frame, const EditorViewportProjection& projection) noexcept;

private:
    struct Click {
        Optional<SkeletonPoseKey> key{};
    };

    Optional<Click> click_{};
};

} // namespace rocks::editor
