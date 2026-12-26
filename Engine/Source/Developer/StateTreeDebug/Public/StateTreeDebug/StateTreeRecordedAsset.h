#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// 기록에 나온 StateTree 에셋 하나의 이름과 id다(Docs/Design/StateTree 14.5절의 정의 기록). 배열의
// 번호가 사건의 번호와 같다. 정의를 잃은 것은 defined가 거짓이고 이름이 비어 있거나 배열에 없다.
struct StateTreeRecordedAsset {
    struct State {
        explicit State(Allocator& allocator) noexcept : name(allocator) {
        }

        String name;
        Guid id;
        StateTreeStateHandle parent;
        bool defined = false;
    };

    struct Node {
        explicit Node(Allocator& allocator) noexcept : name(allocator), instanceType(allocator) {
        }

        String name;
        // instance 값의 형식 이름이다(없으면 빈 글).
        String instanceType;
        Guid id;
        // 노드를 가진 상태다(전역 노드와 property function은 무효).
        StateTreeStateHandle state;
        StateTreeNodeKind kind = StateTreeNodeKind::Task;
        bool defined = false;
    };

    struct Transition {
        Guid id;
        StateTreeStateHandle state;
        StateTreeTransitionTrigger trigger = StateTreeTransitionTrigger::None;
        StateTreeTransitionPriority priority = StateTreeTransitionPriority::None;
        bool defined = false;
    };

    explicit StateTreeRecordedAsset(Allocator& allocator) noexcept
        : name(allocator), states(allocator), nodes(allocator), transitions(allocator) {
    }

    // StateTreeTemplate::Number다. 같은 에셋이라도 다시 컴파일하면 다르다.
    uint32 number = 0;
    // 에셋이 가진 수다. 배열은 정의가 남은 데까지다.
    uint32 stateCount = 0;
    uint32 nodeCount = 0;
    uint32 transitionCount = 0;
    bool defined = false;
    String name;
    Array<State> states;
    Array<Node> nodes;
    Array<Transition> transitions;
};

} // namespace rocks
