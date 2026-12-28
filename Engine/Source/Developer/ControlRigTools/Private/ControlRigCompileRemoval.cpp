#include "ControlRigCompilation.h"

// 디버그 노드를 프로그램에서 뺀다(Docs/Design/ControlRig 9.11절).
//
// 값 노드는 블록에서 처음 쓰일 때 한 번 계산하고, 그 블록에서는 그 값을 다시 읽는다. 디버그 노드가
// 처음 읽던 값을 뒤의 노드도 읽으면, 그 값은 디버그 노드의 자리에서 계산해야 한다. 자리가 뒤로
// 밀리면 그 사이에 바뀐 계층과 변수를 읽어 결과가 달라진다.
namespace rocks {

bool ControlRigCompilation::IsRemoved(uint32 node) const noexcept {
    const ControlRigCatalogNode& type = *nodes_[node].type;
    return input_.debugNodes == ControlRigDebugNodes::Remove && type.flow == nullptr &&
           type.node.type.isDebug;
}

Result<void> ControlRigCompilation::MarkLive() noexcept {
    if (input_.debugNodes != ControlRigDebugNodes::Remove) {
        return Result<void>::Success();
    }

    for (const uint32 node : reached_) {
        if (nodes_[node].event == None || IsRemoved(node)) {
            continue;
        }

        if (auto marked = MarkLiveInputs(node); !marked) {
            return marked;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigCompilation::MarkLiveInputs(uint32 node) noexcept {
    const usize base = pending_.Size();
    if (auto pushed = pending_.TryPushBack(Pending{node, 0}); !pushed) {
        return pushed;
    }

    while (pending_.Size() > base) {
        const uint32 current = pending_.Last().node;
        (void)pending_.TryPopBack();
        const bool isOutput = IsFlow(current, Kind::FunctionOutput);
        for (const Connection& connection : InputsOf(current)) {
            if (!IsValueNode(connection.source) || nodes_[connection.source].isLive ||
                (isOutput && !IsCallPinRead(current, connection.pin))) {
                continue;
            }

            nodes_[connection.source].isLive = true;
            if (auto pushed = pending_.TryPushBack(Pending{connection.source, 0}); !pushed) {
                return pushed;
            }

            // 값 함수를 쓰면 그 안에서 결과를 만드는 노드도 쓴다.
            const uint32 callee = nodes_[connection.source].callee;
            if (callee == None || scopes_[callee].output == None) {
                continue;
            }

            if (auto pushed = pending_.TryPushBack(Pending{scopes_[callee].output, 0}); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Span<const ControlRigCompilation::Connection>
ControlRigCompilation::UnconditionalInputs(uint32 node) const noexcept {
    return IsFlow(node, Kind::If)       ? InputsOf(node, FindPinIndex(node, "Condition"))
           : IsFlow(node, Kind::Select) ? InputsOf(node, FindPinIndex(node, "Index"))
                                        : InputsOf(node);
}

Result<void> ControlRigCompilation::EnsureLiveInputs(uint32 node) noexcept {
    // EnsureValue와 같은 차례로 따라간다. 계산하지 않는 노드는 보이게 되지 않으므로 들른 것을 적어
    // 두지 않으면 갈라졌다 모이는 그래프에서 걷는 수가 매우 커진다.
    const usize base = pending_.Size();
    if (auto pushed = pending_.TryPushBack(Pending{node, 0}); !pushed) {
        return pushed;
    }

    while (pending_.Size() > base) {
        Pending& top = pending_.Last();
        const Span<const Connection> inputs = UnconditionalInputs(top.node);
        if (top.next == inputs.Size()) {
            (void)pending_.TryPopBack();
            continue;
        }

        const uint32 source = inputs[top.next++].source;
        const uint32 walked = nodes_[source].removedIn;
        if (!IsValueNode(source) || IsVisible(source) ||
            (walked != None && blocks_[walked].isOpen)) {
            continue;
        }

        // 남는 노드의 입력은 모두 남으므로 더 내려가지 않는다.
        if (nodes_[source].isLive) {
            if (auto ensured = EnsureValue(source); !ensured) {
                return ensured;
            }

            continue;
        }

        nodes_[source].removedIn = block_;
        if (auto pushed = pending_.TryPushBack(Pending{source, 0}); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
