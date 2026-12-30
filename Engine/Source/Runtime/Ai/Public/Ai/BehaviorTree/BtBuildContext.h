#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeNode.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class BlackboardLayout;
class EnvQueryTemplate;
struct BlackboardKeySelector;
struct ObjectAccessContext;
class ObjectRegistry;
class TypeRegistry;

// 에셋 노드가 실행 노드를 만들 때 받는 값이다(Docs/Design/AiRuntime 3.2절·3.7절 4). template
// 만들기가 노드마다 준다. 에셋 범위 안에서만 산다(보관하지 않는다).
//
// 사용 예(key 선택자를 푸는 decorator):
//   Result<UniquePtr<BtRuntimeNode>>
//   MyCheck::CreateRuntimeNode(BtBuildContext& context) const noexcept {
//       BlackboardKeySelector resolved(context.NodeAllocator());
//       ... resolved.TryCopyFrom(key) 뒤 context.Blackboard()가 있으면
//       resolved.ResolveSelectedKey(*context.Blackboard(), context.Types());
//       return context.MakeNode<MyCheckRuntime>(resolved.SelectedKeyId());
//   }
class ROCKS_AI_API BtBuildContext {
public:
    BtBuildContext(const BtBuildContext&) = delete;
    BtBuildContext& operator=(const BtBuildContext&) = delete;

    // 실행 노드를 만들 allocator다(template 묶음 allocator).
    Allocator& NodeAllocator() const noexcept {
        return allocator_;
    }

    // T 실행 노드를 NodeAllocator로 만든다(T는 BtRuntimeNode 파생). 오류: 할당 실패.
    template <class T, class... Args>
    Result<UniquePtr<BtRuntimeNode>> MakeNode(Args&&... args) const noexcept {
        auto made = UniquePtr<T>::TryMake(allocator_, Forward<Args>(args)...);
        if (!made) {
            return Result<UniquePtr<BtRuntimeNode>>::Failure(made.Error());
        }

        return Result<UniquePtr<BtRuntimeNode>>::Success(
            UniquePtr<BtRuntimeNode>(Move(made.Value())));
    }

    // 노드가 key를 푸는 blackboard 사본이다(트리 blackboardAsset — 주입 decorator는 부모 트리의
    // 것, UE InitializeFromAsset). 트리에 blackboard가 없으면 null이다.
    const BlackboardLayout* Blackboard() const noexcept {
        return blackboard_;
    }

    // 에셋 Registry·타입 Registry다(key 선택자 baseClass 판단 등).
    ObjectRegistry& Assets() const noexcept {
        return assets_;
    }

    const ObjectAccessContext& Access() const noexcept {
        return access_;
    }

    TypeRegistry& Types() const noexcept;

    // tree(정적 하위 트리 에셋)의 묶음 안 template 번호다(없거나 null이면 InvalidBtTemplateIndex).
    // 만들기가 하위 트리 task의 StaticSubtree를 먼저 묶음에 넣는다.
    BtTemplateIndex TemplateIndex(ObjectHandle tree) const noexcept;

    // 노드를 가진 트리 에셋 이름이다(로그 — 주입 decorator는 부모 트리).
    StringView TreeName() const noexcept {
        return treeName_;
    }

    // selector를 resolved에 복사하고 트리 blackboard로 푼다(UE InitializeFromAsset의
    // ResolveSelectedKey — Docs/Design/AiRuntime 8.3절). 트리에 blackboard가 없으면 Warning 뒤
    // 번호가 무효다. 오류: 할당 실패.
    Result<void> ResolveKeySelector(const BlackboardKeySelector& selector,
                                    BlackboardKeySelector& resolved) const noexcept;

    // 지금 만드는 노드 이름이다(에셋 nodeName, 비면 클래스 이름 — 설정 오류 로그).
    StringView NodeName() const noexcept {
        return nodeName_;
    }

    // 질의 에셋의 template이다(Docs/Design/AiRuntime 13.4절). 한 묶음 만들기 안에서 질의마다 한
    // 번 BuildEnvQueryTemplate(Assets, Access, query, NodeAllocator)로 만들어 캐시한다 — 같은
    // 질의를 쓰는 노드는 template 하나를 함께 쥔다. 실행 노드가 SharedPtr로 쥐고 묶음과 같이 산다.
    // 오류(앞에 원인 로그 `{Node}: EQS query {Query} can't be built: {Error}`): template 만들기
    // 오류, 할당 실패. query가 null이면 InvalidArgument다(부르는 쪽이 먼저 거른다).
    Result<SharedPtr<const EnvQueryTemplate>> AcquireEnvQueryTemplate(ObjectHandle query) noexcept;

private:
    // template 만들기가 만든다(Private/BehaviorTree/BehaviorTreeTemplateBuild.cpp).
    friend class BehaviorTreeTemplateBuilder;

    // 묶음 만들기 안 질의 template 캐시 원소다(13.4절).
    struct BuiltQuery {
        ObjectHandle query;
        SharedPtr<const EnvQueryTemplate> made;
    };

    BtBuildContext(ObjectRegistry& assets, const ObjectAccessContext& access, Allocator& allocator,
                   const Array<ObjectHandle>& trees, Array<BuiltQuery>& queries) noexcept
        : assets_(assets), access_(access), allocator_(allocator), trees_(trees),
          queries_(queries) {
    }

    ObjectRegistry& assets_;
    const ObjectAccessContext& access_;
    Allocator& allocator_;
    // 묶음 template 번호 순 트리 에셋이다(만드는 동안 자란다).
    const Array<ObjectHandle>& trees_;
    // 묶음 만들기의 질의 template 캐시다(만들기가 소유한다).
    Array<BuiltQuery>& queries_;
    const BlackboardLayout* blackboard_ = nullptr;
    StringView treeName_;
    StringView nodeName_;
};

} // namespace rocks
