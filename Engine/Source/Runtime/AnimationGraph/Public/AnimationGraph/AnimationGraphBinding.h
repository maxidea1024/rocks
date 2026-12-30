#pragma once

#include <AnimationGraph/AnimationGraphData.h>
#include <AnimationGraph/AnimationGraphMesh.h>
#include <AnimationGraph/AnimationGraphWarning.h>
#include <AnimationGraph/AnimationNodeMemory.h>
#include <AnimationGraph/AnimationPoseFunctions.h>
#include <AnimationRuntime/ClipBinding.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks {

class AnimationGraphBinder;

// 그래프 자료 하나와 메시 하나를 묶은 것이다(Docs/Design/AnimationGraph 14.2절). 클립의 트랙과 메시
// 본의 대응, 본별 가중처럼 메시마다 한 번만 구하면 되는 것을 갖는다. 같은 메시와 그래프를 쓰는
// 캐릭터가 하나를 함께 쓴다.
//
// 스레드: 만든 뒤 바꾸지 않으므로 여러 스레드가 함께 읽는다. 만들고 놓는 것은 게임 스레드에서 한다.
class ROCKS_ANIMATIONGRAPH_API AnimationGraphBinding {
public:
    explicit AnimationGraphBinding(Allocator& allocator) noexcept
        : clips_(allocator), blends_(allocator), graphs_(allocator), warnings_(allocator),
          slots_(allocator), shared_(allocator) {
    }

    AnimationGraphBinding(const AnimationGraphBinding&) = delete;
    AnimationGraphBinding& operator=(const AnimationGraphBinding&) = delete;
    ~AnimationGraphBinding() noexcept;

    const SharedPtr<const AnimationGraphData>& SharedData() const noexcept {
        return data_;
    }

    const AnimationGraphData& Data() const noexcept {
        return *data_;
    }

    const PoseSkeleton& Bones() const noexcept {
        return *bones_;
    }

    const SkeletonBoneTable& SkeletonBones() const noexcept {
        return *skeletonBones_;
    }

    // Data().clips와 같은 순서다.
    Span<const ClipBinding> Clips() const noexcept {
        return clips_.View();
    }

    // Data().blends[blend]의 clips와 같은 순서다.
    Span<const ClipBinding> BlendClips(uint32 blend) const noexcept {
        return blends_[blend].View();
    }

    // Data().graphs와 같은 순서다. 자료가 같은 그래프는 연결 하나를 함께 쓴다.
    Span<const SharedPtr<const AnimationGraphBinding>> Graphs() const noexcept {
        return graphs_.View();
    }

    // 이 그래프에서 부르는 깊이다. 부르지 않으면 0이다.
    uint32 CallDepth() const noexcept {
        return callDepth_;
    }

    // 부르는 그래프를 끝까지 폈을 때의 그래프 수다. 자기도 센다. AnimationMaxGraphUnits보다 많으면
    // 그보다 하나 큰 값이다.
    uint32 UnitCount() const noexcept {
        return unitCount_;
    }

    // 이 연결과, 여기에서 부르는 연결을 out에 한 번씩 더한다. 오류: 할당 실패.
    Result<void> CollectGraphs(Array<const AnimationGraphBinding*>& out) const noexcept;

    // 연결하면서 생긴 경고다. 불린 그래프의 것은 그 연결에 있다. 받는 쪽이 한 번 로그로 낸다.
    Span<const AnimationGraphWarning> Warnings() const noexcept {
        return warnings_.View();
    }

    // 컴포지션을 보이는 슬롯이다. 여기에 없는 슬롯의 컴포지션은 자세를 바꾸지 않는다. 같은 이름은
    // 한 번만 있다. 불린 그래프의 것은 그 연결에 있다.
    Span<const Name> Slots() const noexcept {
        return slots_.View();
    }

    // pose 노드 node의 함수에 넘길 자료다.
    AnimationPoseNodeData NodeData(uint32 node) const noexcept;

private:
    friend class AnimationGraphBinder;

    Result<void> Bind(const AnimationGraphMesh& mesh) noexcept;
    Result<void> BindClips(const AnimationGraphMesh& mesh) noexcept;
    Result<void> BindNodes(const AnimationGraphMesh& mesh) noexcept;

    SharedPtr<const AnimationGraphData> data_;
    SharedPtr<const PoseSkeleton> bones_;
    SharedPtr<const SkeletonBoneTable> skeletonBones_;
    Array<ClipBinding> clips_;
    Array<Array<ClipBinding>> blends_;
    Array<SharedPtr<const AnimationGraphBinding>> graphs_;
    uint32 callDepth_ = 0;
    uint32 unitCount_ = 1;
    Array<AnimationGraphWarning> warnings_;
    Array<Name> slots_;
    AnimationNodeMemory shared_;
    // 공유 자료를 만든 노드의 수다. 이 앞의 것만 지운다.
    uint32 boundNodes_ = 0;
};

// data와 그것이 부르는 그래프를 mesh와 연결한다. 컴포넌트가 그래프를 시작할 때 부른다.
//
// 사용 예:
//   auto binding = BindAnimationGraph(data, mesh, allocator);
//   if (!binding) { return Result<void>::Failure(binding.Error()); }
//   AnimationGraphInstance instance(allocator);
//   if (auto ready = instance.Initialize(binding.Value()); !ready) { return ready; }
//
// 오류: 그래프와 메시의 스켈레톤이 다르거나, 부르는 노드의 입력과 파라미터가 불린 그래프와 맞지
// 않거나(로그로 알린다), AnimationMaxCallDepth보다 깊이 부름 InvalidArgument, 클립을 연결하지
// 못하면 그 오류, 할당 실패. 계약(ROCKS_ASSERT): data와 mesh의 두 포인터가 있다. 스레드: 게임
// 스레드.
ROCKS_ANIMATIONGRAPH_API Result<SharedPtr<const AnimationGraphBinding>>
BindAnimationGraph(SharedPtr<const AnimationGraphData> data, const AnimationGraphMesh& mesh,
                   Allocator& allocator) noexcept;

} // namespace rocks
