#pragma once

#include <AnimationGraph/AnimationGraphMesh.h>
#include <AnimationGraph/AnimationGraphWarning.h>
#include <AnimationGraph/AnimationNodeAsset.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

// pose 노드가 공유 자료를 만들 때 받는 문맥이다(Docs/Design/AnimationGraph 14.3절).
class ROCKS_ANIMATIONGRAPH_API AnimationBindContext {
public:
    using NodeAssets = Span<const SharedPtr<const AnimationNodeAsset>>;

    // node는 pose 노드의 번호이고 경고에 적는다. nodeAssets는 그래프 자료의 것이다. 연결을 만드는
    // 쪽과 시험이 쓴다.
    AnimationBindContext(const AnimationGraphMesh& mesh, uint32 node,
                         Array<AnimationGraphWarning>& warnings, Array<Name>& slots,
                         NodeAssets nodeAssets = {}) noexcept
        : mesh_(mesh), warnings_(warnings), slots_(slots), nodeAssets_(nodeAssets), node_(node) {
    }

    // 메시의 본이다.
    const PoseSkeleton& Bones() const noexcept {
        return *mesh_.bones;
    }

    // 스켈레톤의 본 표다. 본별 가중은 스켈레톤에서 계산해 메시로 옮긴다.
    const SkeletonBoneTable& SkeletonBones() const noexcept {
        return *mesh_.skeletonBones;
    }

    // 본에 연결한 커브다. 문맥보다 오래 쓰려면 복사한다.
    Span<const AnimationBoneCurve> BoneCurves() const noexcept {
        return mesh_.boneCurves;
    }

    // 스켈레톤의 커브 이름이다. 문맥보다 오래 쓰려면 복사한다.
    Span<const Name> CurveNames() const noexcept {
        return mesh_.curveNames;
    }

    // ReadReference(field, NodeAsset)가 준 번호의 실행 자료다. T로 만든 것이 아니면 nullptr이다.
    // 컴파일한 뒤 에셋이 다른 타입으로 바뀌면 생긴다. 노드는 InvalidArgument로 끝낸다. 그래프
    // 자료가 갖고 있어 연결보다 오래 산다.
    template <class T>
    const T* NodeAsset(uint32 index) const noexcept {
        return index < nodeAssets_.Size() ? nodeAssets_[index]->template As<T>() : nullptr;
    }

    // 이름이 같은 블렌드 마스크다. 없으면 nullptr이다. 문맥보다 오래 쓰려면 복사한다.
    const AnimationBoneMask* FindMask(Name name) const noexcept;

    // slot이 속한 그룹이다. 없으면 nullptr이다. 문맥보다 오래 쓰려면 복사한다.
    const Name* FindSlotGroup(Name slot) const noexcept;

    // 이 노드가 slot의 컴포지션을 보인다고 적는다(AnimationGraphBinding::Slots). 오류: 할당 실패.
    Result<void> AddSlot(Name slot) noexcept;

    // 노드에 적은 것이 스켈레톤에 없다고 알린다. 연결은 그대로 이어 간다. 오류: 할당 실패.
    Result<void> WarnMissingBone(Name name) noexcept;
    Result<void> WarnMissingMask(Name name) noexcept;
    Result<void> WarnMissingSlot(Name name) noexcept;
    Result<void> WarnMissingBlendProfile(Name name) noexcept;

    // 위의 종류에 없는, 이 노드만의 경고다. 연결은 그대로 이어 간다. problem은 영어의 정적 글자다
    // (모듈이 갖는 상수). name과 item은 있으면 함께 적는다. 오류: 할당 실패.
    //
    //   return context.WarnProblem("the goal is not in the IK rig", goal);
    Result<void> WarnProblem(const char* problem, Name name = {},
                             uint32 item = AnimationGraphWarning::NoItem) noexcept;

private:
    Result<void> Warn(AnimationGraphWarningKind kind, Name name) noexcept;

    const AnimationGraphMesh& mesh_;
    Array<AnimationGraphWarning>& warnings_;
    Array<Name>& slots_;
    NodeAssets nodeAssets_;
    uint32 node_;
};

} // namespace rocks
