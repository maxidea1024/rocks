#include <Core/Assert.h>
#include <Core/Move.h>
#include <IkRig/IkRigRunner.h>

namespace rocks {

IkRigRunner::IkRigRunner(Allocator& allocator) noexcept
    : allocator_(&allocator), state_(allocator), pose_(allocator) {
}

// pose가 연결의 뼈대를 가리키므로 먼저 옮긴다.
IkRigRunner& IkRigRunner::operator=(IkRigRunner&& other) noexcept {
    if (this != &other) {
        pose_ = Move(other.pose_);
        state_ = Move(other.state_);
        allocator_ = other.allocator_;
    }

    return *this;
}

Result<void> IkRigRunner::Bind(SharedPtr<const IkRigBinding> binding) noexcept {
    ROCKS_ASSERT(binding.Get() != nullptr);
    if (binding.Get() == state_.Binding()) {
        return Result<void>::Success();
    }

    // 실패하면 앞의 연결이 남도록 pose를 따로 만들고, 상태까지 바꾼 뒤에 옮긴다. 앞의 pose가
    // 가리키는 뼈대는 상태가 바뀔 때 사라질 수 있지만, 옮겨 넣기만 하고 읽지 않는다.
    IkPose pose(*allocator_);
    if (auto prepared = pose.Prepare(binding->Hierarchy()); !prepared) {
        return prepared;
    }

    if (auto bound = state_.Bind(Move(binding)); !bound) {
        return bound;
    }

    pose_ = Move(pose);
    return Result<void>::Success();
}

IkRigSolveResult IkRigRunner::Solve(const IkRigSolveInput& input,
                                    Span<Transform3f> local) noexcept {
    pose_.Load(local);
    return SolveLoaded(input, local);
}

IkRigSolveResult IkRigRunner::Solve(const IkRigSolveInput& input, Span<Transform3f> local,
                                    Span<const uint16> evaluated) noexcept {
    pose_.Load(local, evaluated);
    return SolveLoaded(input, local);
}

IkRigSolveResult IkRigRunner::SolveLoaded(const IkRigSolveInput& input,
                                          Span<Transform3f> local) noexcept {
    const IkRigSolveResult result = state_.Solve(input, pose_);
    if (result.isChanged) {
        pose_.Store(local);
    }

    return result;
}

} // namespace rocks
