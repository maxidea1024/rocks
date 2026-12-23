#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Core/TypeKey.h>
#include <StateTree/Runtime/StateTreeRuntimeNode.h>
#include <StateTree/StateTreeObjectService.h>
#include <StateTree/StateTreeStateTarget.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;
class StateTreeCompiler;
class StateTreeLinker;
class StateTreeNode;
class TypeRegistry;
struct StateTreePropertyBinding;
struct StateTreeStateLink;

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

    // 지금 만드는 노드의 instance 멤버 member에(또는 그 안에) 에셋 binding이 걸렸는지다. 걸리지
    // 않았으면 실행하는 동안 값이 바뀌지 않으므로, 노드가 Tick을 끄거나 값을 미리 바꿔 둘 때 본다.
    // 문맥 data에 저절로 이어지는 BindContext 멤버는 거짓이어도 바뀐다. 출력 멤버를 다른 자리로
    // 보내는 binding도 센다. 오류: 노드를 만드는 동안이 아니면 NotReady, instance에 그 멤버가
    // 없거나 instance 형식을 열지 못하면 NotFound.
    //
    // 사용 예:
    //   auto bound = context.HasBinding("destination");
    //   if (!bound) { return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(bound.Error()); }
    //   return context.MakeNode<MyMoveRuntime>(bound.Value());
    Result<bool> HasBinding(StringView member) const noexcept;

    // 매개변수 묶음 멤버 member의 속성 property에(또는 그 안에, 또는 묶음 통째에) 에셋 binding이
    // 걸렸는지다. 오류는 위와 같다. property가 묶음에 있는지는 보지 않는다.
    //
    // 사용 예:
    //   auto bound = context.HasBinding("inputs", instance.inputs.FindDescByName("Speed")->id);
    Result<bool> HasBinding(StringView member, const Guid& property) const noexcept;

    // struct 배열 멤버 member의 원소 element에서 필드 field 하나를 통째로 채우는 에셋 binding이
    // 있는지다. 배열이나 원소를 통째로, 또는 field의 안쪽만 채우는 것은 세지 않는다. 오류는 위와
    // 같다. element가 범위 안인지는 보지 않는다.
    //
    // 사용 예:
    //   auto bound = context.HasBinding("references", index, refFieldId);
    Result<bool> HasBinding(StringView member, usize element, const Guid& field) const noexcept;

    // 멤버 member에(또는 그 안에) 걸린 에셋 binding의 수다. 노드가 정한 모양의 binding만 받을 때,
    // 위의 HasBinding이 참인 수와 견준다. 오류는 위와 같다.
    Result<uint32> CountBindings(StringView member) const noexcept;

    // 노드가 요청할 전환의 대상 link를 푼다(13.8절). 전환의 대상과 규칙이 같고, 기준은 노드가 놓인
    // 상태다(전환 condition이면 전환을 가진 상태). 오류: 대상이 없거나 선택할 수 없으면 Error 뒤
    // InvalidArgument(evaluator와 전역 task의 Parent·Next*도 그렇다), 노드를 만드는 동안이 아니면
    // NotReady.
    //
    // 사용 예:
    //   auto target = context.ResolveStateLink(retreat);
    //   if (!target) { return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(target.Error()); }
    //   return context.MakeNode<MyGuardRuntime>(target.Value());
    Result<StateTreeStateTarget> ResolveStateLink(const StateTreeStateLink& link) const noexcept;

    // 지금 만드는 노드가 외부 data를 거는 linker다(6.4절). 핸들은 실행 노드에 보관한다.
    // 실패를 무시하고 실행 노드를 돌려주면 컴파일 Error다(6.4절).
    //
    // 사용 예:
    //   auto linked = context.Linker().LinkExternalData<MyComponent>(
    //       StateTreeExternalDataRequirement::Required);
    //   if (!linked) { return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(linked.Error()); }
    //   return context.MakeNode<MyRuntime>(linked.Value());
    StateTreeLinker& Linker() const noexcept {
        return *linker_;
    }

    // 이 노드가 태그 사전이나 객체 접근을 쓴다고 알린다(11.10·11.11절). 부르면 그것이 없는 실행
    // 문맥은 이 tree를 시작·Tick·멈추지 못하고 약한 문맥의 Run은 거짓이다. 그래서 실행 노드는 모든
    // 콜백에서 StateTreeExecutionContext::Tags()·ObjectAccess()를 확인 없이 쓴다.
    //
    // 사용 예:
    //   context.RequireTagDictionary();
    //   return context.MakeNode<MyTagRuntime>();
    void RequireTagDictionary() noexcept {
        needsTagDictionary_ = true;
    }

    void RequireObjectAccess() noexcept {
        needsObjectAccess_ = true;
    }

    // 객체 접근이 T 서비스까지 주어야 한다고 알린다(StateTreeObjectAccess::FindService — 12.2절).
    // 없으면 객체 접근이 없을 때처럼 실행이 거부된다. name은 로그에 쓰는 정적 문자열이다. 오류:
    // 할당 실패.
    //
    // 사용 예:
    //   auto required = context.RequireObjectService<MyAccess>("MyAccess");
    template <class T>
    Result<void> RequireObjectService(const char* name) noexcept {
        return RequireObjectService(StateTreeObjectService{TypeKeyOf<T>(), name});
    }

    Result<void> RequireObjectService(const StateTreeObjectService& service) noexcept;

private:
    friend class StateTreeCompiler;

    StateTreeBuildContext(ObjectRegistry& assets, const ObjectAccessContext& access,
                          Allocator& allocator) noexcept
        : assets_(assets), access_(access), allocator_(allocator) {
    }

    // member에 걸린 binding 가운데 대상 경로가 matches(경로)인 것의 수다.
    template <class Matches>
    Result<uint32> CountTargets(StringView member, Matches&& matches) const noexcept;

    ObjectRegistry& assets_;
    const ObjectAccessContext& access_;
    Allocator& allocator_;
    StringView treeName_;
    StringView nodeName_;
    StateTreeCompiler* compiler_ = nullptr;
    StateTreeLinker* linker_ = nullptr;
    // 지금 만드는 노드와, 에셋의 binding 목록이다.
    const StateTreeNode* node_ = nullptr;
    Span<const StateTreePropertyBinding> bindings_;
    // 만드는 template의 목록이다.
    Array<StateTreeObjectService>* objectServices_ = nullptr;
    bool needsTagDictionary_ = false;
    bool needsObjectAccess_ = false;
};

} // namespace rocks
