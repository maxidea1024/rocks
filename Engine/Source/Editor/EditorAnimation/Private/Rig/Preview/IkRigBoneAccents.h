#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <SkeletonView/SkeletonPose.h>

namespace rocks {

class IkHierarchy;

} // namespace rocks

namespace rocks::editor {

class IkRigState;

// 마지막에 만진 목록이 가리키는 본의 색이다(Docs/Design/IkRig 6.9절 — UE
// FIKRigEditMode::GetBoneColors). 솔버 목록이면 처음 고른 솔버가 움직이는 본이 파랑이다. 사슬
// 목록이면 고른 사슬의 본이 파랑이고, 이을 수 없는 사슬은 찾은 본이 빨강이다. 바뀐 것이 없으면 앞의
// 것을 그대로 준다. 소유 스레드 전용이다.
//
// 사용 예:
//   frame.accents = accents.Find(state, pose);
class IkRigBoneAccents final {
public:
    explicit IkRigBoneAccents(Allocator& allocator) noexcept
        : allocator_(allocator), colors_(allocator) {
    }

    // 관절마다의 색이다(SkeletonJointDrawOptions::accents). 칠할 것이 없으면 비어 있다. 다음
    // 부름까지 유효하다. 솔버를 읽지 못하거나 할당에 실패하면 로그에 한 번 적고 비운다.
    Span<const uint32> Find(const IkRigState& state, const SkeletonPose& pose) noexcept;
    void Clear() noexcept;

private:
    Result<void> Read(const IkRigState& state, const SkeletonPose& pose) noexcept;
    Result<void> ReadSolver(const IkRigState& state, Array<uint32>& bones) const noexcept;
    Result<void> ReadChains(const IkRigState& state, Array<uint32>& bones) const noexcept;

    Allocator& allocator_;
    Array<uint32> colors_;
    // 마지막으로 읽은 때다.
    uint64 rig_ = 0;
    uint64 selection_ = 0;
    Optional<SkeletonPoseKey> pose_{};
};

} // namespace rocks::editor
