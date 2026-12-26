#pragma once

#include "GameplayInteractionTestSupport.h"

#include <Base/TypeTraits.h>

// 상호작용 노드 시험의 공용 도움이다(Docs/Design/SmartObject 6.5·6.6절).
namespace rocks::interaction_test {

inline constexpr const char* EmptySlotError =
    "State Tree ({Asset}) node ({Node}) has no slot to use";
inline constexpr const char* GoneSlotWarning =
    "State Tree ({Asset}) node ({Node}) can't use its slot: the smart object is gone";
inline constexpr const char* NodeFailureError =
    "State Tree ({Asset}) node ({Node}) could not {Action}: {Error}";

// Root[T, N]인 tree다. N은 task Node다. 입력은 시험이 잇는다.
template <class Node>
struct NodeScene : InteractionScene {
    using Data = RemoveCvT<decltype(Node::instance)>;

    NodeScene() noexcept : node(tree.Add<Node>(tree.root, "N")) {
    }

    // 입력 name을 쥔 예약의 자리에 잇는다.
    bool OnOwnSlot(StringView name = "targetSlot") noexcept {
        return tree.BindOwnSlot<Data>(node.id, name);
    }

    // 태그가 tag인 event를 받으면 tree가 성공으로 끝나게 한다.
    bool SucceedsOn(const tags::Tag& tag, const Guid& payloadType = Guid{}) noexcept {
        auto* const transition = tree.Get<StateTreeTransition>(tree.Link(
            tree.root, StateTreeTransitionTrigger::OnEvent, StateTreeTransitionType::Succeeded));
        if (transition == nullptr) {
            return false;
        }

        transition->requiredEvent.tag = tag;
        transition->requiredEvent.payloadType = payloadType;
        return true;
    }

    // 다음 Tick에서 노드 id의 instance로 read(Other&)를 부른다. instance가 없으면 거짓이다.
    template <class Other, class Fn>
    bool ReadNode(InteractionUser& user, const Guid& id, Fn&& read) noexcept {
        bool found = false;
        hook.Once(TestCall::Tick,
                  [&](StateTreeExecutionContext& context, const StateTreeRuntimeNode&) noexcept {
                      if (Other* const data = InstanceIn<Other>(context, id)) {
                          read(*data);
                          found = true;
                      }
                  });
        return user.Tick() == StateTreeRunStatus::Running && found;
    }

    // 다음 Tick에서 N의 instance로 read(Data&)를 부른다.
    template <class Fn>
    bool Read(InteractionUser& user, Fn&& read) noexcept {
        return ReadNode<Data>(user, node.id, read);
    }

    Node& node;
};

} // namespace rocks::interaction_test
