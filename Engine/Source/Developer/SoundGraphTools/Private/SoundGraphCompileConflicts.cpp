#include "SoundGraphCompilation.h"
#include "SoundGraphMemberNames.h"

#include <Core/Algorithms.h>
#include <Core/Graph/StrongComponents.h>

// SoundGraph 컴파일 — 노드 여럿이 함께 만드는 오류(Docs/Design/AudioSystem 3.68.1절): 출력 노드 둘,
// 겹친 이름, 어긋난 변수, 순환. 관련된 노드 모두에 낸다. 하나만 고르면 노드 id 순서가 자리를
// 정하는데 id는 노드를 만들 때마다 임의라, 같은 그래프를 만들어도 표시되는 노드가 달라진다.
namespace rocks::soundgraph::compile {

namespace {

// 이름이 겹치면 안 되는 노드 하나다. name은 노드 속성 byte를 빌린다.
struct ProgramName {
    // order_ 안 자리다(진단은 이 순서로 낸다).
    uint32 position = 0;
    bool output = false;
    StringView name;
};

// 입력 먼저, 같은 쪽은 이름 byte 순이다.
int32 CompareProgramNames(const ProgramName& left, const ProgramName& right) noexcept {
    if (left.output != right.output) {
        return left.output ? 1 : -1;
    }

    return StringView::CompareBytes(left.name, right.name);
}

} // namespace

Result<void> SoundGraphCompilation::ReportDuplicateOutputs(Span<const uint32> outputs) noexcept {
    for (usize at = 0; outputs.Size() > 1 && at < outputs.Size(); ++at) {
        if (auto reported = Report(SoundGraphDiagnosticCode::DuplicateOutput, outputs[at], Name(),
                                   "The sound graph has more than one output node");
            !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

Result<void> SoundGraphCompilation::ReportVariableConflicts() noexcept {
    for (const uint32 index : order_) {
        const CompileNode& node = nodes_[index];
        if (node.variable == NoSoundSlot) {
            continue;
        }

        const CompileVariable& variable = variables_[node.variable];
        if (variable.mismatch) {
            if (auto reported =
                    Report(SoundGraphDiagnosticCode::VariableMismatch, index, Name(),
                           "The nodes of this variable have different types or initial values");
                !reported) {
                return reported;
            }
        }

        if (variable.setCount > 1 && node.document->role == SoundDocumentRole::VariableSet) {
            if (auto reported = Report(SoundGraphDiagnosticCode::VariableMultipleSet, index, Name(),
                                       "The variable has more than one set node");
                !reported) {
                return reported;
            }
        }
    }

    return Result<void>::Success();
}

// 프로그램의 그래프 입력끼리, 값 출력끼리 이름이 같으면 안 된다(빌더의 규칙과 같다). Patch의 핀
// 이름은 interface 모으기가 본다.
Result<void> SoundGraphCompilation::ReportNameConflicts() noexcept {
    if (patchMode_) {
        return Result<void>::Success();
    }

    Array<ProgramName> names(allocator_);
    for (uint32 position = 0; position < order_.Size(); ++position) {
        const CompileNode& node = nodes_[order_[position]];
        if (node.scope != NoCompileNode || node.document == nullptr ||
            (node.document->role != SoundDocumentRole::Input &&
             node.document->role != SoundDocumentRole::ValueOutput)) {
            continue;
        }

        auto name = ReadSoundMemberName(*node.node, *node.document, allocator_);
        if (!name && name.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(name.Error());
        }

        // 읽을 수 없거나 빈 이름은 그 노드를 넣을 때 진단한다.
        if (!name || name.Value().IsEmpty()) {
            continue;
        }

        const bool output = node.document->role == SoundDocumentRole::ValueOutput;
        if (!names.TryPushBack(ProgramName{position, output, name.Value()})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 같은 이름을 붙여 놓고 겹친 것만 남긴 다음 다시 노드 순서로 낸다.
    algo::Sort(names.View(), [](const ProgramName& left, const ProgramName& right) noexcept {
        const int32 order = CompareProgramNames(left, right);
        return order != 0 ? order < 0 : left.position < right.position;
    });
    Array<ProgramName> shared(allocator_);
    for (usize at = 0; at < names.Size(); ++at) {
        const bool before = at > 0 && CompareProgramNames(names[at - 1], names[at]) == 0;
        const bool after =
            at + 1 < names.Size() && CompareProgramNames(names[at], names[at + 1]) == 0;
        if ((before || after) && !shared.TryPushBack(names[at])) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    algo::Sort(shared.View(), [](const ProgramName& left, const ProgramName& right) noexcept {
        return left.position < right.position;
    });
    for (const ProgramName& each : shared) {
        const SoundGraphBuildCode code = each.output ? SoundGraphBuildCode::DuplicateOutputName
                                                     : SoundGraphBuildCode::DuplicateInputName;
        if (auto reported = Report(BuildDiagnosticCode(code), order_[each.position], Name(),
                                   BuildDiagnosticMessage(code));
            !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

// 노드 출력 핀의 값이 나오는 정점이다. 호출 노드의 출력과 사본 입력 노드는 핀마다 출처가 다르므로
// 그 핀의 경계가 정점이다(노드로 묶으면 서로 다른 핀이 고리로 보인다). 가지치기로 뺀 노드와 이미
// 진단한 핀은 정점이 아니다.
uint32 SoundGraphCompilation::DependencyVertex(const nodegraph::GraphEdge& edge) const noexcept {
    const uint32 index = IndexOf(edge.fromNode);
    if (index == NoCompileNode) {
        return NoCompileNode;
    }

    const auto nodeCount = static_cast<uint32>(nodes_.Size());
    const CompileNode& node = nodes_[index];
    if (node.reroute) {
        return index;
    }

    if (node.call != NoCompileNode) {
        const uint32 at = calls_[node.call].document != nullptr
                              ? FindCallBoundary(node.call, edge.fromPin, true)
                              : NoCompileNode;
        return at != NoCompileNode ? nodeCount + at : NoCompileNode;
    }

    if (!node.kept) {
        return NoCompileNode;
    }

    if (node.scope != NoCompileNode && IsPatchInput(index)) {
        const uint32 at = FindBoundary(node.scope, index, edge.fromPin);
        return at != NoCompileNode ? nodeCount + at : NoCompileNode;
    }

    return index;
}

// 문서 그래프에서 고리를 찾아 고리 위의 노드 모두에 Cycle을 낸다. 정점은 노드와 Patch 경계 핀이고
// 간선은 "값을 받는 쪽 → 주는 쪽"이다. Get은 같은 변수의 Set을 따르고 Get Delayed는 직전 블록
// 값이라 따르지 않는다.
Result<void> SoundGraphCompilation::ReportCycles() noexcept {
    const auto nodeCount = static_cast<uint32>(nodes_.Size());
    const uint32 vertexCount = nodeCount + static_cast<uint32>(boundaries_.Size());
    Array<uint32> first(allocator_);
    Array<uint32> targets(allocator_);
    if (!first.TryReserve(static_cast<usize>(vertexCount) + 1)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const auto depend = [&](uint32 vertex) noexcept {
        return vertex == NoCompileNode || targets.TryPushBack(vertex).IsOk();
    };
    const auto dependOnEdge = [&](const nodegraph::GraphEdge* edge) noexcept {
        return edge == nullptr || depend(DependencyVertex(*edge));
    };
    bool stored = true;
    (void)first.TryPushBack(0);
    for (uint32 vertex = 0; vertex < vertexCount && stored; ++vertex) {
        if (vertex >= nodeCount) {
            const PatchBoundary& boundary = boundaries_[vertex - nodeCount];
            const uint32 scope =
                boundary.node != NoCompileNode ? nodes_[boundary.node].scope : NoCompileNode;
            // Patch 검사의 주 그래프 경계는 밖이 없다.
            if (scope != NoCompileNode) {
                stored =
                    dependOnEdge(boundary.output ? FindIncoming(boundary.node, boundary.pin)
                                                 : FindIncoming(calls_[scope].node, boundary.key));
            }
        } else if (nodes_[vertex].reroute || nodes_[vertex].kept) {
            const CompileNode& node = nodes_[vertex];
            // 호출 노드의 입력은 경계가 잇는다.
            for (uint32 edge = 0; edge < node.edgeCount && node.call == NoCompileNode; ++edge) {
                stored = stored && dependOnEdge(incoming_[node.firstEdge + edge]);
            }

            if (node.variable != NoSoundSlot &&
                node.document->role == SoundDocumentRole::VariableGet) {
                stored = stored && depend(variables_[node.variable].setNode);
            }
        }

        (void)first.TryPushBack(static_cast<uint32>(targets.Size()));
    }

    Array<uint8> onCycle(allocator_);
    if (!stored || !onCycle.TryResize(nodeCount)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint8& marked : onCycle) {
        marked = 0;
    }

    // 경계 핀의 자리는 그 호출 노드다.
    const auto nodeOf = [&](uint32 vertex) noexcept {
        return vertex < nodeCount ? vertex
                                  : calls_[nodes_[boundaries_[vertex - nodeCount].node].scope].node;
    };
    auto found = algo::ForEachStrongComponent(
        allocator_, vertexCount, first.View(), targets.View(),
        [&](Span<const uint32> members, bool cyclic) noexcept -> Result<void> {
            // 고리가 주 그래프를 지나면 거기서 보이는 노드만 표시한다. Patch 안에서만 돌면 안의
            // 노드를 표시하고, 진단은 접두를 붙여 바깥 호출 노드에 놓인다.
            bool outside = false;
            for (usize at = 0; cyclic && at < members.Size(); ++at) {
                outside = outside || nodes_[nodeOf(members[at])].scope == NoCompileNode;
            }

            for (usize at = 0; cyclic && at < members.Size(); ++at) {
                const uint32 node = nodeOf(members[at]);
                if (!outside || nodes_[node].scope == NoCompileNode) {
                    onCycle[node] = 1;
                }
            }

            return Result<void>::Success();
        });
    if (!found) {
        return found;
    }

    for (const uint32 index : order_) {
        if (onCycle[index] == 0) {
            continue;
        }

        if (auto reported = Report(SoundGraphDiagnosticCode::Cycle, index, Name(),
                                   BuildDiagnosticMessage(SoundGraphBuildCode::Cycle));
            !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::soundgraph::compile
