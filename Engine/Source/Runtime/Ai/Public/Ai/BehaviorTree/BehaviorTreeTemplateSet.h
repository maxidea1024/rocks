#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/BehaviorTreeTypes.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;

// 한 번에 만든 behavior tree template 묶음이다(Docs/Design/AiRuntime 3.6절, AID13). 0번은 요청한
// 트리이고, 나머지는 거기서 닿는 정적 하위 트리다. 하위 트리 실행 노드는 묶음 안 번호로 template을
// 가리키므로 하위 트리 순환도 SharedPtr 순환 없이 담긴다. component·실행 instance는
// SharedPtr<const BehaviorTreeTemplateSet>과 번호를 쥔다.
//
// 스레드: 불변이라 어느 스레드에서나 읽는다.
class ROCKS_AI_API BehaviorTreeTemplateSet {
public:
    explicit BehaviorTreeTemplateSet(Allocator& allocator) noexcept : templates_(allocator) {
    }

    BehaviorTreeTemplateSet(const BehaviorTreeTemplateSet&) = delete;
    BehaviorTreeTemplateSet& operator=(const BehaviorTreeTemplateSet&) = delete;

    usize TemplateCount() const noexcept {
        return templates_.Size();
    }

    // index번 template이다(범위 밖은 null).
    const BehaviorTreeTemplate* Template(usize index) const noexcept {
        return index < templates_.Size() ? templates_[index].Get() : nullptr;
    }

    // 트리 에셋의 template 번호다(없으면 InvalidBtTemplateIndex).
    BtTemplateIndex Find(ObjectHandle tree) const noexcept;

private:
    friend class BehaviorTreeTemplateBuilder;

    Array<UniquePtr<BehaviorTreeTemplate>> templates_;
};

// behavior tree 에셋과 정적 하위 트리의 template 묶음을 만든다(UE LoadTree — Docs/Design/AiRuntime
// 3.7절). 에셋 범위에서 부르고 만드는 동안만 에셋을 빌린다. 실행 노드·blackboard 사본은
// allocator로 만든다(묶음보다 오래 살아야 한다). 빈 자식·decorator·service 참조는 Warning 뒤
// 건너뛰고, 부모 composite가 못 하는 decorator 중단 모드는 Warning 뒤 고친다. 오류(앞에 원인
// 로그): 뿌리 없음 InvalidArgument, 하위 트리 수·노드 수·깊이·자식 수·memory 크기 초과
// CapacityExceeded, 노드 만들기 오류·blackboard 사본 오류·Borrow 오류는 그 오류, 할당 실패.
// 실패하면 만든 것을 모두 소멸한다.
//
// 사용 예:
//   auto set = BuildBehaviorTreeTemplates(assets, access, treeHandle, allocator);
//   if (!set) { return set.Error(); }
//   const BehaviorTreeTemplate* tree = set.Value()->Template(0);
ROCKS_AI_API Result<SharedPtr<const BehaviorTreeTemplateSet>>
BuildBehaviorTreeTemplates(ObjectRegistry& assets, const ObjectAccessContext& access,
                           ObjectHandle tree, Allocator& allocator) noexcept;

} // namespace rocks
