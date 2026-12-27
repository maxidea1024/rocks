#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Platform/Sync.h>
#include <PoseRetarget/RetargetBinding.h>
#include <PoseRetarget/RetargetBindingSet.h>
#include <PoseRetarget/RetargetTemplate.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

namespace rocks {

class NamePool;
class PoseSkeleton;

// 대상 메시 하나와 원본 메시들의 연결이다(Docs/Design/PoseRetarget 5.3절). 같은 그래프와 메시를
// 쓰는 캐릭터가 함께 쓴다. 원본은 평가할 때 처음 알게 되므로 그때 만든다.
//
// 여러 스레드가 함께 불러도 된다. 준 연결은 이 객체보다 오래 살아도 된다.
class RetargetMeshBindings {
public:
    // 갖고 있는 원본 메시 수의 상한이다. 넘으면 가장 오래 찾지 않은 것을 놓는다.
    static constexpr usize MaxMeshes = 16;

    explicit RetargetMeshBindings(Allocator& allocator) noexcept
        : allocator_(allocator), sources_(allocator) {
    }

    // retarget을 source와 target에 연결한 것이다. source가 비어 있으면 target이 원본이기도 하다
    // (자기 자세를 고칠 때). target은 언제나 같은 메시여야 한다. 새로 만들면 쓰지 못하는 사슬과
    // step을 로그로 알리고, 본 이름은 names에서 찾는다. 오류: RetargetBindingSet::Find와 같다.
    Result<SharedPtr<const RetargetBinding>> Find(const SharedPtr<const RetargetTemplate>& retarget,
                                                  const SharedPtr<const SkinnedMeshShared>& source,
                                                  const PoseSkeleton& target,
                                                  NamePool& names) noexcept;

private:
    struct Source {
        // 메시를 붙들어 두므로 주소로 비교해도 된다.
        SharedPtr<const SkinnedMeshShared> mesh;
        UniquePtr<RetargetBindingSet> bindings;
    };

    Result<RetargetBindingSet*> Open(const SharedPtr<const SkinnedMeshShared>& mesh) noexcept;

    Allocator& allocator_;
    platform::Mutex lock_;
    // 마지막으로 찾은 것이 맨 뒤다.
    Array<Source> sources_;
};

} // namespace rocks
