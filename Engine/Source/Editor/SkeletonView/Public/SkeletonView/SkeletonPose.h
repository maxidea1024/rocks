#pragma once

#include <Animation/BoneHierarchy.h>
#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <SkeletonView/SkeletonItemRef.h>

namespace rocks::editor {

// 관절이 없음을 뜻하는 번호다.
inline constexpr uint32 NoSkeletonJoint = NumericLimits<uint32>::Max();

// 자세를 읽은 메시(SkinnedMeshShared::generation)와 LOD다. 같으면 관절도 같다.
struct SkeletonPoseKey {
    uint64 generation = 0;
    uint32 lod = 0;

    friend bool operator==(const SkeletonPoseKey&, const SkeletonPoseKey&) noexcept = default;
};

// 그리는 메시의 관절 하나다. 부모 번호는 언제나 자기 번호보다 작다.
struct SkeletonJoint {
    // 본이거나 가상 본이다. 편집기가 모르는 이름이면 None이다.
    SkeletonItemRef ref{};
    int32 parent = NoParentBone;
    // 지금 LOD가 자세를 구하는 본이거나 가상 본이다. 아니면 그리지 않는다.
    bool evaluated = false;
};

// 미리보기 메시의 지금 자세다(Docs/Design/MeshEditor 17.5절 2, 17.13절 2). 관절은 그리는 메시의 본
// 번호 차례이고 가상 본이 끝이다. 자리는 메시 공간(cm)이고, Place를 부르면 World다. 메시를 붙들지
// 않는다. 소유 스레드 전용이다.
//
// 사용 예:
//   SkeletonPose pose(allocator);
//   ROCKS_RETURN_IF_ERROR(source.Read(pose));
//   const uint32 joint = pose.Find({.kind = SkeletonItemKind::Bone, .name = hand});
//   if (joint != NoSkeletonJoint) { ... pose.Transforms()[joint].translation ... }
class ROCKS_SKELETONVIEW_API SkeletonPose final {
public:
    explicit SkeletonPose(Allocator& allocator) noexcept
        : joints_(allocator), transforms_(allocator), bases_(allocator), references_(allocator),
          byName_(allocator) {
    }

    SkeletonPose(const SkeletonPose&) = delete;
    SkeletonPose& operator=(const SkeletonPose&) = delete;

    Allocator& GetAllocator() const noexcept {
        return joints_.GetAllocator();
    }

    // 읽은 메시와 LOD다(그리는 것이 없으면 빈 값).
    const Optional<SkeletonPoseKey>& Key() const noexcept {
        return key_;
    }

    Span<const SkeletonJoint> Joints() const noexcept {
        return joints_.View();
    }

    // 관절과 같은 수다.
    Span<const Transform> Transforms() const noexcept {
        return transforms_.View();
    }

    // 관절에 자세를 더하지 않았을 때의 자리다. 부모에 더한 것은 들어 있다. 더한 것이 없는 관절은
    // Transforms와 같다. 관절과 같은 수다.
    Span<const Transform> Bases() const noexcept {
        return bases_.View();
    }

    // 메시의 기준 자세다. 부모 관절에서 본 값이다. 관절과 같은 수다.
    Span<const Transform> References() const noexcept {
        return references_.View();
    }

    // 본이나 가상 본의 관절 번호다. 소켓이거나 이 메시에 없으면 NoSkeletonJoint다.
    uint32 Find(const SkeletonItemRef& ref) const noexcept;

    // 관절을 바꾼다. 자세와 기준 자세는 정할 때까지 항등이다. 오류: 부모 번호가 자기보다 작지 않음
    // InvalidArgument, 할당 실패. 실패하면 비운다.
    Result<void> SetJoints(const SkeletonPoseKey& key, Array<SkeletonJoint>&& joints) noexcept;
    // 관절마다의 기준 자세다. 오류: 수가 다름 InvalidArgument(그대로다).
    Result<void> SetReferences(Span<const Transform3f> references) noexcept;
    // 관절마다의 메시 공간 변환이다. Bases도 같은 값이 되고 Origin은 항등이 된다. 오류: 수가 다름
    // InvalidArgument(그대로다).
    Result<void> SetTransforms(Span<const Transform3f> transforms) noexcept;
    // 자세를 더한 관절 joint의 Bases 값이다. SetTransforms 뒤에 부른다.
    void SetBase(uint32 joint, const Transform& base) noexcept {
        bases_[joint] = base;
    }
    // 메시 공간의 Transforms와 Bases를 component(컴포넌트의 World 변환) 자리로 옮긴다. 원점에 있지
    // 않은 캐릭터를 그릴 때 자세를 읽은 뒤 한 번 부른다. 다음 SetTransforms가 메시 공간으로
    // 되돌린다.
    //
    // 사용 예:
    //   ROCKS_RETURN_IF_ERROR(ReadSkeletonPose(component, names, pose));
    //   pose.Place(component.WorldTransformOrComponents());
    void Place(const Transform& component) noexcept;

    // 메시의 원점이다. root에서 원점까지의 선과 부모가 없는 소켓을 여기서 잰다. Place 전에는
    // 항등이다.
    const Transform& Origin() const noexcept {
        return origin_;
    }

    void Clear() noexcept;

private:
    Optional<SkeletonPoseKey> key_{};
    Array<SkeletonJoint> joints_;
    Array<Transform> transforms_;
    Array<Transform> bases_;
    Array<Transform> references_;
    HashMap<Name, uint32> byName_;
    Transform origin_{};
};

} // namespace rocks::editor
