#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <StateTree/Runtime/StateTreeRuntimeNode.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;
class TypeRegistry;

// 에셋 노드가 실행 노드를 만들 때 받는 값이다(Docs/Design/StateTree 3.6절). 컴파일이 노드마다
// 준다. 컴파일 동안만 산다(보관하지 않는다).
//
// 사용 예:
//   Result<UniquePtr<StateTreeRuntimeNode>>
//   MyWait::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
//       return context.MakeNode<MyWaitRuntime>(duration);
//   }
class ROCKS_STATETREE_API StateTreeBuildContext {
public:
    StateTreeBuildContext(const StateTreeBuildContext&) = delete;
    StateTreeBuildContext& operator=(const StateTreeBuildContext&) = delete;

    // 실행 노드를 만들 allocator다(template allocator).
    Allocator& NodeAllocator() const noexcept {
        return allocator_;
    }

    // T 실행 노드를 NodeAllocator로 만든다(T는 StateTreeRuntimeNode 파생). 오류: 할당 실패.
    template <class T, class... Args>
    Result<UniquePtr<StateTreeRuntimeNode>> MakeNode(Args&&... args) const noexcept {
        auto made = UniquePtr<T>::TryMake(allocator_, Forward<Args>(args)...);
        if (!made) {
            return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(made.Error());
        }

        return Result<UniquePtr<StateTreeRuntimeNode>>::Success(
            UniquePtr<StateTreeRuntimeNode>(Move(made.Value())));
    }

    // 에셋 Registry와 접근 문맥이다.
    ObjectRegistry& Assets() const noexcept {
        return assets_;
    }

    const ObjectAccessContext& Access() const noexcept {
        return access_;
    }

    TypeRegistry& Types() const noexcept;

    // 노드를 가진 StateTree 에셋 이름이다(로그).
    StringView TreeName() const noexcept {
        return treeName_;
    }

    // 지금 만드는 노드 이름이다(에셋 name, 비면 클래스 도구 이름 — 설정 오류 로그).
    StringView NodeName() const noexcept {
        return nodeName_;
    }

private:
    friend class StateTreeCompiler;

    StateTreeBuildContext(ObjectRegistry& assets, const ObjectAccessContext& access,
                          Allocator& allocator) noexcept
        : assets_(assets), access_(access), allocator_(allocator) {
    }

    ObjectRegistry& assets_;
    const ObjectAccessContext& access_;
    Allocator& allocator_;
    StringView treeName_;
    StringView nodeName_;
};

} // namespace rocks
