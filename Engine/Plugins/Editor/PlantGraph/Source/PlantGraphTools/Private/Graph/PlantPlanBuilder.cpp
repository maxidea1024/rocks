#include "PlantPlanBuilder.h"

#include <ContentHashing/ContentHasher.h>
#include <Core/Move.h>

// 계산의 차례를 만든다(Docs/Design/Foliage 15.5절).
namespace rocks::plant {

namespace {

// 길이를 먼저 넣어 이어 붙인 두 값이 섞이지 않게 한다.
void HashPart(ContentHasher& hasher, Span<const uint8> bytes) noexcept {
    const auto size = static_cast<uint64>(bytes.Size());
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(&size), sizeof(size)));
    hasher.Update(bytes);
}

// 문서의 잘못이 아니라 부른 쪽이나 메모리의 문제인 오류인지다.
bool IsCallerError(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory || error == ErrorCode::WrongThread;
}

} // namespace

PlantPlanBuilder::PlantPlanBuilder(const Settings& settings) noexcept
    : settings_(settings), nodes_(settings.allocator), byId_(settings.allocator),
      nextEdge_(settings.allocator), stack_(settings.allocator) {
}

Result<void> PlantPlanBuilder::Report(PlantGraphProblemKind kind, uint32 index,
                                      ErrorCode error) noexcept {
    NodeState& state = nodes_[index];
    if (state.isReported) {
        return Result<void>::Success();
    }

    state.isReported = true;
    return settings_.problems.TryPushBack(
        {.kind = kind, .node = state.node->id, .graph = state.graph, .error = error});
}

Result<void> PlantPlanBuilder::Index() noexcept {
    const nodegraph::Graph& graph = settings_.graph;
    if (auto sized = nodes_.TryResize(graph.nodes.Size()); !sized) {
        return sized;
    }

    for (uint32 index = 0; index < nodes_.Size(); ++index) {
        NodeState& state = nodes_[index];
        state.node = &graph.nodes[index];
        state.type = settings_.nodes.Catalog().Find(state.node->type);
        state.graph = graph.id;
        if (auto added = byId_.Insert(state.node->id, index); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    for (const nodegraph::FlattenedNodeOwner& owner : settings_.owners) {
        if (const uint32* const index = byId_.Find(owner.node); index != nullptr) {
            nodes_[*index].graph = owner.graph;
        }
    }

    if (auto sized = nextEdge_.TryResize(graph.edges.Size()); !sized) {
        return sized;
    }

    // 뒤에서부터 넣어 앞의 간선이 먼저 나온다.
    for (usize left = graph.edges.Size(); left > 0; --left) {
        const usize edge = left - 1;
        if (const uint32* const index = byId_.Find(graph.edges[edge].toNode); index != nullptr) {
            nextEdge_[edge] = nodes_[*index].firstEdge;
            nodes_[*index].firstEdge = static_cast<uint32>(edge);
        }
    }

    return Result<void>::Success();
}

const nodegraph::GraphEdge* PlantPlanBuilder::FindEdge(const NodeState& state,
                                                       Name pin) const noexcept {
    for (uint32 edge = state.firstEdge; edge != None; edge = nextEdge_[edge]) {
        const nodegraph::GraphEdge& found = settings_.graph.edges[edge];
        if (pin.IsNone() || found.toPin == pin) {
            return &found;
        }
    }

    return nullptr;
}

Result<uint32> PlantPlanBuilder::Follow(const nodegraph::GraphEdge* edge,
                                        uint32 consumer) noexcept {
    using Found = Result<uint32>;
    const auto fail = [this](PlantGraphProblemKind kind, uint32 index) noexcept {
        auto reported = Report(kind, index);
        return reported ? Found::Success(None) : Found::Failure(reported.Error());
    };
    // 재경유만으로 된 순환에서 끝나게 노드 수까지만 간다.
    for (usize step = 0; step <= nodes_.Size(); ++step) {
        if (edge == nullptr) {
            return fail(PlantGraphProblemKind::MissingInput, consumer);
        }

        const uint32* const index = byId_.Find(edge->fromNode);
        if (index == nullptr) {
            return fail(PlantGraphProblemKind::BadConnection, consumer);
        }

        const NodeState& state = nodes_[*index];
        if (state.type != nullptr) {
            return edge->fromPin == settings_.nodes.Catalog().OutputKey()
                       ? Found::Success(*index)
                       : fail(PlantGraphProblemKind::BadConnection, consumer);
        }

        if (!settings_.nodes.Registry().IsReroute(state.node->type)) {
            return fail(PlantGraphProblemKind::UnknownNode, *index);
        }

        // 재경유의 입력은 하나다.
        edge = FindEdge(state, Name());
    }

    return fail(PlantGraphProblemKind::Cycle, consumer);
}

Result<void> PlantPlanBuilder::Open(uint32 index) noexcept {
    const PlantNodeType& type = *nodes_[index].type;
    nodes_[index].visit = Visit::Open;
    for (usize pin = 0; pin < type.inputs.Size(); ++pin) {
        const Name key = settings_.nodes.Catalog().InputKey(nodes_[index].node->type, pin);
        auto source = Follow(FindEdge(nodes_[index], key), index);
        if (!source) {
            return Result<void>::Failure(source.Error());
        }

        uint32 input = source.Value();
        if (input != None && nodes_[input].type->output != type.inputs[pin].type) {
            input = None;
            if (auto reported = Report(PlantGraphProblemKind::BadConnection, index); !reported) {
                return reported;
            }
        }

        nodes_[index].inputs[pin] = input;
    }

    return stack_.TryPushBack(index);
}

Result<void> PlantPlanBuilder::Collect(uint32 index, Array<PlantGraphPlan::Step>& steps) noexcept {
    if (nodes_[index].visit == Visit::Done) {
        return Result<void>::Success();
    }

    // 깊은 그래프에서 호출 스택이 넘치지 않게 쌓기를 직접 한다.
    if (auto opened = Open(index); !opened) {
        return opened;
    }

    while (!stack_.IsEmpty()) {
        NodeState& state = nodes_[stack_.Last()];
        if (state.nextInput == state.type->inputs.Size()) {
            const uint32 done = stack_.Last();
            (void)stack_.TryPopBack();
            if (auto finished = Finish(done, steps); !finished) {
                return finished;
            }

            continue;
        }

        const uint32 input = state.inputs[state.nextInput++];
        if (input == None || nodes_[input].visit == Visit::Done) {
            continue;
        }

        auto next = nodes_[input].visit == Visit::Open ? Report(PlantGraphProblemKind::Cycle, input)
                                                       : Open(input);
        if (!next) {
            return next;
        }
    }

    return Result<void>::Success();
}

Result<void> PlantPlanBuilder::Finish(uint32 index, Array<PlantGraphPlan::Step>& steps) noexcept {
    NodeState& state = nodes_[index];
    state.visit = Visit::Done;
    const PlantNodeType& type = *state.type;
    const Span<const uint8> record = state.node->properties.bytes.View();
    auto work = type.makeWork({settings_.allocator, settings_.objects, settings_.access, record});
    if (!work) {
        return IsCallerError(work.Error())
                   ? Result<void>::Failure(work.Error())
                   : Report(PlantGraphProblemKind::BadSettings, index, work.Error());
    }

    // 문제가 하나라도 있으면 계획은 버려진다. 남은 노드의 문제만 마저 찾는다.
    if (!settings_.problems.IsEmpty()) {
        return Result<void>::Success();
    }

    PlantGraphPlan::Step step(settings_.allocator);
    step.node = state.node->id;
    step.graph = state.graph;
    step.work = Move(work.Value());

    ContentHasher hasher;
    HashPart(hasher, Span<const uint8>(reinterpret_cast<const uint8*>(type.type.Data()),
                                       type.type.ByteCount()));
    hasher.Update(
        Span<const uint8>(reinterpret_cast<const uint8*>(&type.revision), sizeof(type.revision)));
    HashPart(hasher, record);
    for (usize pin = 0; pin < type.inputs.Size(); ++pin) {
        const uint32 input = nodes_[state.inputs[pin]].step;
        if (auto added = step.inputs.TryPushBack(input); !added) {
            return added;
        }

        hasher.Update(Span<const uint8>(steps[input].fingerprint.bytes));
    }

    step.fingerprint = hasher.Finish();
    state.step = static_cast<uint32>(steps.Size());
    return steps.TryPushBack(Move(step));
}

Result<void> PlantPlanBuilder::Run(Span<const Guid> targets, Array<PlantGraphPlan::Step>& steps,
                                   Array<uint32>& targetSteps) noexcept {
    if (auto indexed = Index(); !indexed) {
        return indexed;
    }

    for (const Guid& target : targets) {
        const uint32* const found = byId_.Find(target);
        if (found == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        uint32 index = *found;
        const NodeState& state = nodes_[index];
        if (state.type == nullptr) {
            if (!settings_.nodes.Registry().IsReroute(state.node->type)) {
                if (auto reported = Report(PlantGraphProblemKind::UnknownNode, index); !reported) {
                    return reported;
                }

                continue;
            }

            auto source = Follow(FindEdge(state, Name()), index);
            if (!source) {
                return Result<void>::Failure(source.Error());
            }

            index = source.Value();
            if (index == None) {
                continue;
            }
        }

        if (auto collected = Collect(index, steps); !collected) {
            return collected;
        }

        if (auto added = targetSteps.TryPushBack(nodes_[index].step); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::plant
