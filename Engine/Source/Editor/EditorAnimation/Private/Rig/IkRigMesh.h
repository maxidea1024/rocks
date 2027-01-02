#pragma once

#include <Animation/BoneHierarchy.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <IkRig/IkHierarchy.h>
#include <IkRigAnimation/SkeletonHierarchy.h>
#include <Object/AssetId.h>
#include <SkeletonView/SkeletonModel.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

// rig를 맞춰 볼 메시의 본이다(Docs/Design/IkRig 6.6절). 자동 만들기, 사슬 찾기, 연결 검사가 쓴다.
// 본은 복사한 것이라 메시를 붙들지 않는다. 만든 뒤에는 바뀌지 않는다.
//
// 사용 예:
//   auto mesh = IkRigMesh::Read(packages, rig.previewMesh.asset, allocator);
//   if (!mesh) { ... 메시가 없다고 알린다 ... }
//   auto match = MatchRigTemplate(mesh.Value()->Hierarchy(), names, allocator);
class IkRigMesh final {
public:
    explicit IkRigMesh(Allocator& allocator) noexcept
        : bones_(allocator), input_(allocator), hierarchy_(allocator), source_(allocator),
          model_(allocator) {
    }

    // input_이 bones_를 가리킨다.
    IkRigMesh(const IkRigMesh&) = delete;
    IkRigMesh& operator=(const IkRigMesh&) = delete;

    // mesh를 열어 읽는다. 오류: 빈 id이거나 없는 에셋 NotFound, 스켈레탈 메시가 아님 TypeMismatch,
    // 메시에 스켈레톤이 없음 NotReady, 본이 스켈레톤과 맞지 않음(로그에 까닭이 남는다), 할당 실패.
    static Result<SharedPtr<const IkRigMesh>> Read(EditorPackageSet& packages, AssetId mesh,
                                                   Allocator& allocator) noexcept;

    const PoseSkeleton& Bones() const noexcept {
        return bones_;
    }

    const IkHierarchy& Hierarchy() const noexcept {
        return hierarchy_;
    }

    // 화면에 보일 본이다. 메시의 본만 있다. 솔버와 사슬이 쓸 수 없는 가상 본은 없다.
    const SkeletonModel& Model() const noexcept {
        return model_;
    }

    // Model과 같은 본으로 out을 다시 짓는다. 본 아래에 행을 더할 쪽이 자기 모델을 만들 때 쓴다.
    // names는 메시의 이름을 발급한 pool이다. 오류: pool의 오류, 할당 실패(빈 모델이 된다).
    Result<void> BuildModel(SkeletonModel& out, NamePool& names) const noexcept {
        return out.Build({.meshBones = &source_, .names = &names});
    }

    // 메시의 스켈레톤 에셋이다. 대표 에셋이 아니면 빈 id다.
    AssetId SkeletonAsset() const noexcept {
        return skeleton_;
    }

    // BindIkRig와 리타깃이 받는 모양이다. 이 객체가 사는 동안 유효하다.
    IkHierarchyInput Input() const noexcept {
        return input_.Input();
    }

private:
    PoseSkeleton bones_;
    SkeletonHierarchy input_;
    IkHierarchy hierarchy_;
    // 본의 이름과 부모만 있다.
    BoneHierarchy source_;
    SkeletonModel model_;
    AssetId skeleton_{};
};

} // namespace rocks::editor
