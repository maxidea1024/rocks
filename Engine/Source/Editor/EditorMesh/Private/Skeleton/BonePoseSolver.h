#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <ToolElements/Inputs/TransformRow.h>
#include <WorldIntegration/Components/PreviewBoneOffset.h>

namespace rocks::editor {

class SkeletonPose;

// 함께 고른 본에 정할 변환 한 행이다. 성분의 차례는 ui::TransformRow와 같다.
struct BonePoseEdit {
    ui::TransformRow row = ui::TransformRow::Location;
    // 메시 공간의 값이다. 아니면 부모에서 본 값이다.
    bool world = false;
    // 배율에서, 정한 성분 하나가 바뀐 비율을 나머지 축에 곱한다.
    bool keepRatio = false;
    // 고른 여러 본이 이미 함께 보이는 값이면 아무것도 바꾸지 않는다. 함께 보이는 값은 본마다 조금
    // 다를 수 있어, 그 값을 다시 정하는 것만으로 자세가 바뀌지 않게 한다.
    bool unlessShared = false;
    // 비어 있는 성분은 그대로 둔다.
    Optional<double> components[ui::TransformComponentCount]{};
};

// 변환 한 행의 세 성분이다. 회전은 도(Roll, Pitch, Yaw)다.
struct TransformRowNumbers {
    double components[ui::TransformComponentCount]{};
};

TransformRowNumbers ReadTransformRow(const Transform& transform, ui::TransformRow row) noexcept;

// 여러 본의 같은 행을 함께 보일 값이다. 서로 다른 성분은 비어 있다. 첫 본부터 차례로 Add한다.
class SharedRowNumbers final {
public:
    void Add(const TransformRowNumbers& numbers, ui::TransformRow row) noexcept;

    const Optional<double> (&Components() const noexcept)[ui::TransformComponentCount] {
        return components_;
    }

private:
    Optional<double> components_[ui::TransformComponentCount]{};
    bool any_ = false;
};

// 본에 더한 자세(offset)와 보이는 값 사이를 셈한다(Docs/Design/MeshEditor 17.13절 3·4). 컴포넌트가
// 새 목록을 아직 반영하지 않았어도 목록대로의 값을 낸다. World를 읽지 않는다.
//
// 사용 예(고른 본의 X 자리를 정한다):
//   BonePoseSolver solver(allocator);
//   ROCKS_RETURN_IF_ERROR(solver.Build(pose, state.CommittedOffsets()));
//   BonePoseEdit edit{.row = ui::TransformRow::Location};
//   edit.components[0] = 12.0;
//   ROCKS_RETURN_IF_ERROR(solver.Edit(joints, {&edit, 1}, changes));
//   return state.Set("Set Location", changes.View());
class BonePoseSolver final {
public:
    explicit BonePoseSolver(Allocator& allocator) noexcept
        : animated_(allocator), offsets_(allocator), locals_(allocator), places_(allocator) {
    }

    BonePoseSolver(const BonePoseSolver&) = delete;
    BonePoseSolver& operator=(const BonePoseSolver&) = delete;

    // pose의 재생 중인 자세에 offsets를 더한다. pose는 이 객체보다 오래 산다. 오류: 할당 실패.
    Result<void> Build(const SkeletonPose& pose, Span<const PreviewBoneOffset> offsets) noexcept;

    // 부모에서 본 값과 메시 공간의 값이다. joint는 pose의 관절 번호다.
    const Transform& Local(uint32 joint) const noexcept {
        return locals_[joint];
    }

    const Transform& Place(uint32 joint) const noexcept {
        return places_[joint];
    }

    // joints에 edits를 차례로 적용한 offset을 changes에 더한다. 부모와 자식이 함께 있으면 부모부터
    // 고치고 자식은 고친 부모 위에서 셈한다. 바꾼 행의 offset만 바뀐다. 배율이 0인 축으로는
    // 옮기거나 키우지 못한다. 가상 본과 이름을 모르는 본은 건너뛴다. 이 객체의 값도 고친 것이
    // 된다. 오류: 할당 실패.
    Result<void> Edit(Span<const uint32> joints, Span<const BonePoseEdit> edits,
                      Array<PreviewBoneOffset>& changes) noexcept;

private:
    // edit이 정하는 성분을 joints가 이미 그 값으로 함께 보이는지다.
    bool IsShared(Span<const uint32> joints, const BonePoseEdit& edit) const noexcept;
    // joint의 offset에서 local과 자리를 다시 셈한다. 부모는 이미 맞아 있다.
    void Resolve(uint32 joint) noexcept;
    Transform ParentPlace(uint32 joint) const noexcept;
    void Apply(uint32 joint, const BonePoseEdit& edit) noexcept;

    const SkeletonPose* pose_ = nullptr;
    // 관절마다 offset이 없을 때 부모에서 본 값이다.
    Array<Transform> animated_;
    Array<Transform> offsets_;
    Array<Transform> locals_;
    Array<Transform> places_;
};

} // namespace rocks::editor
