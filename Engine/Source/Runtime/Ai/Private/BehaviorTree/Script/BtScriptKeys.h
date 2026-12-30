#pragma once

#include <Ai/Blackboard/BlackboardTypes.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class BlackboardLayout;
class BtRuntimeNode;
class TypeLease;
class World;

// 스크립트 노드 객체의 BlackboardScriptKey 필드를 다룬다(Docs/Design/AiRuntime 14.9절 AI7c2).
// 배열 안의 key는 보지 않는다(UE도 selector 배열은 찾지 않는다).
//
// 사용 예(객체를 만드는 단계):
//   BtScriptKeys::Resolve(world, object, type, node);
//
// 스레드: World 게임 스레드 전용이다.
class BtScriptKeys {
public:
    // key 필드를 모두 node의 트리 blackboard로 푼다(UE ResolveBlackboardSelectors). 이름이 비었고
    // None이 허용되지 않으면 고른 이름을 필드에 쓴다. 없는 이름은 Warning이다. 트리에 blackboard가
    // 없으면 할 일이 없다. 읽거나 쓰지 못한 필드는 Error 뒤 건너뛴다.
    static void Resolve(World& world, ObjectHandle object, const TypeLease& type,
                        const BtRuntimeNode& node) noexcept;

    // 관찰할(`@edit`) key 필드가 있는 클래스인지다(UE HasAnyBlackboardSelectors).
    static bool HasObserved(const TypeLease& type) noexcept;

    // 관찰할 필드들이 가리키는 layout의 key를 겹치지 않게 keys에 더한다(UE
    // CollectBlackboardSelectors). 비었거나 없는 이름은 뺀다. 오류: 필드 읽기·할당의 오류.
    static Result<void> CollectObserved(World& world, ObjectHandle object, const TypeLease& type,
                                        const BlackboardLayout& layout,
                                        Array<BlackboardKey>& keys) noexcept;
};

} // namespace rocks
