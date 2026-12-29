#include "AnimationGraphCompilation.h"

#include <AnimationGraphTools/AnimationGraphSourceMap.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Core/Text/String.h>

// 프로그램의 번호와 문서의 노드를 잇는 부분이다(Docs/Design/AnimationGraph 21.6절).
namespace rocks {

AnimationSourceNode AnimationGraphCompilation::SourceOf(uint32 index) const noexcept {
    const Guid id = nodes_[index].graph->id;
    // 접힌 그래프에서 온 노드는 원래 그래프로 적는다.
    const usize at =
        algo::LowerBound(owners_.View(), id,
                         [](const nodegraph::FlattenedNodeOwner& owner, const Guid& key) noexcept {
                             return GuidLess(owner.node, key);
                         });
    const bool isFlattened = at < owners_.Size() && owners_[at].node == id;
    return {isFlattened ? owners_[at].graph : scopes_[nodes_[index].scope].source->id, id};
}

Optional<uint32> AnimationGraphCompilation::BlendOf(uint32 index) const noexcept {
    const uint32 asset = nodes_[index].asset;
    if (asset == None || references_[asset].kind != AnimationReferenceKind::Blend) {
        return Optional<uint32>();
    }

    // 에셋의 번호는 종류 안에서 센다.
    uint32 blend = 0;
    for (const AnimationReference& reference : references_.View().Slice(0, asset)) {
        blend += reference.kind == AnimationReferenceKind::Blend ? 1 : 0;
    }

    return Optional<uint32>(blend);
}

Result<void> AnimationGraphCompilation::AddInputNames(uint32 index,
                                                      AnimationGraphSourceMap& out) const noexcept {
    const auto first = static_cast<uint32>(out.inputNames.Size());
    if (auto added = out.firstInputNames.TryPushBack(uint32(first)); !added) {
        return added;
    }

    uint32 count = 0;
    for (const Input& input : InputsOf(index)) {
        // 상태 기계가 상태의 자세를 가리키는 숨은 입력에는 핀이 없다.
        count += input.pin != None && IsPoseInput(index, input) ? 1 : 0;
    }

    if (count < 2) {
        return Result<void>::Success();
    }

    for (const Input& input : InputsOf(index)) {
        if (input.pin == None || !IsPoseInput(index, input)) {
            continue;
        }

        const AnimationNodePin& pin = PinsOf(index)[input.pin].type;
        String name(out.inputNames.GetAllocator());
        if (auto copied = name.TryAssign(pin.displayName.IsEmpty() ? pin.key : pin.displayName);
            !copied) {
            return copied;
        }

        if (auto added = out.inputNames.TryPushBack(Move(name)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// Run이 성공한 뒤에 부른다.
Result<void> AnimationGraphCompilation::FillSourceMap(Span<const uint8> program,
                                                      AnimationGraphSourceMap& out) const noexcept {
    out.Clear();
    for (const uint32 index : poseOrder_) {
        if (auto added = out.poses.TryPushBack(SourceOf(index)); !added) {
            return added;
        }

        if (auto added = out.blends.TryPushBack(BlendOf(index)); !added) {
            return added;
        }

        if (auto added = AddInputNames(index, out); !added) {
            return added;
        }
    }

    for (const Machine& machine : machines_) {
        if (auto added = AddMachineSources(machine, out); !added) {
            return added;
        }
    }

    // 노드의 id 순서다.
    for (const uint32 index : byId_) {
        if (auto added = AddValueSources(index, out); !added) {
            return added;
        }
    }

    out.program = ContentHasher::Hash(program);
    return Result<void>::Success();
}

Result<void>
AnimationGraphCompilation::AddMachineSources(const Machine& machine,
                                             AnimationGraphSourceMap& out) const noexcept {
    AnimationSourceMachine entry;
    entry.source = SourceOf(machine.node);
    entry.firstState = static_cast<uint32>(out.states.Size());
    entry.stateCount = machine.states.count;
    entry.firstTransition = static_cast<uint32>(out.transitions.Size());
    entry.transitionCount = machine.transitions.count;
    for (const MachineState& state :
         machineStates_.View().Slice(machine.states.first, machine.states.count)) {
        if (auto added = out.states.TryPushBack(SourceOf(state.node)); !added) {
            return added;
        }
    }

    for (const MachineTransition& transition :
         machineTransitions_.View().Slice(machine.transitions.first, machine.transitions.count)) {
        if (auto added = out.transitions.TryPushBack(SourceOf(transition.node)); !added) {
            return added;
        }
    }

    return out.machines.TryPushBack(entry);
}

Result<void>
AnimationGraphCompilation::AddValueSources(uint32 index,
                                           AnimationGraphSourceMap& out) const noexcept {
    const Node& node = nodes_[index];
    const bool isParameter = node.reached && node.parameter != None;
    if (!isParameter && node.command == None) {
        return Result<void>::Success();
    }

    uint32 output = 0;
    for (const Pin& pin : PinsOf(index)) {
        if (pin.type.input) {
            continue;
        }

        const AnimationValueRef value =
            isParameter
                ? AnimationValueRef::Make(AnimationValueTable::Parameter, node.parameter)
                : AnimationValueRef::Make(AnimationValueTable::Result, node.firstResult + output);
        ++output;
        if (auto added = out.values.TryPushBack(AnimationSourceValue{
                SourceOf(index), pin.name, value, ToAnimationValueType(pin.type.type)});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
