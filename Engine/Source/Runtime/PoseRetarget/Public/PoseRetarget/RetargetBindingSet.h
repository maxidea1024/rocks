#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <IkRig/IkHierarchy.h>
#include <PoseRetarget/RetargetBindInput.h>
#include <PoseRetarget/RetargetBinding.h>
#include <PoseRetarget/RetargetTemplate.h>

namespace rocks {

// 메시 짝 하나에 리타깃의 실행 사본들을 연결해 둔다(Docs/Design/PoseRetarget 5.2절). 사본마다 한
// 번만 연결하고, 같은 IK rig의 연결을 함께 쓰게 한다. 그래서 프로필을 바꿔도 솔버의 기억이 이어진다
// (RetargetRunner::SwitchProfiles).
//
// 한 번에 한 스레드에서만 쓴다. 준 연결은 어느 스레드에서도 읽고, 이 객체보다 오래 살아도 된다.
//
//   RetargetBindingSet bindings(allocator);                          // 메시 짝마다
//   auto binding = bindings.Find(made.Value(), {source, target});    // 프로필이 바뀔 때만
//   if (!binding) { return binding.Error(); }
class ROCKS_POSERETARGET_API RetargetBindingSet {
public:
    // 갖고 있는 연결의 상한이다. 넘으면 가장 오래 찾지 않은 것을 놓는다.
    static constexpr usize MaxKept = 16;

    // allocator는 이 객체와 준 연결보다 오래 살아야 한다.
    explicit RetargetBindingSet(Allocator& allocator) noexcept;
    RetargetBindingSet(const RetargetBindingSet&) = delete;
    RetargetBindingSet& operator=(const RetargetBindingSet&) = delete;

    // retarget을 메시 짝에 연결한 것이다. retarget은 비어 있지 않아야 한다. input의 siblings는 보지
    // 않는다. 오류: 처음 준 것과 다른 메시면 InvalidArgument. BindRetarget의 것.
    Result<SharedPtr<const RetargetBinding>> Find(const SharedPtr<const RetargetTemplate>& retarget,
                                                  const RetargetBindInput& input) noexcept;

    // 모두 놓는다. 메시나 에셋이 바뀌었으면 부른다. 다음에는 다른 메시를 줄 수 있다.
    void Reset() noexcept;

    // 갖고 있는 연결의 수다.
    usize KeptCount() const noexcept {
        return bindings_.Size();
    }

private:
    Result<void> CheckMeshes(const RetargetBindInput& input) noexcept;

    Allocator& allocator_;
    // 처음 준 두 메시다. bindings_가 비었으면 쓰지 않는다.
    IkHierarchy source_;
    IkHierarchy target_;
    // 마지막으로 찾은 것이 맨 뒤다.
    Array<SharedPtr<const RetargetBinding>> bindings_;
};

} // namespace rocks
