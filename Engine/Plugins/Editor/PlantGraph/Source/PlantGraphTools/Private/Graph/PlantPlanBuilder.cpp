#include "PlantPlanBuilder.h"

#include "PlantHashPart.h"

#include <Core/Move.h>

// 계산의 차례를 만든다(Docs/Design/Foliage 15.5절).
namespace rocks::plant {

namespace {

// 문서의 잘못이 아니라 부른 쪽이나 메모리의 문제인 오류인지다.
bool IsCallerError(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory || error == ErrorCode::WrongThread;
}

} // namespace

PlantPlanBuilder::PlantPlanBuilder(const Settings& settings) noexcept
    : settings_(settings), nodes_(settings.allocator), byId_(settings.allocator),
      nextEdge_(settings.allocator), inputs_(settings.allocator), waitingEdges_(settings.allocator),
      passed_(settings.allocator), found_(settings.allocator), stack_(settings.allocator) {
}

Result<void> PlantPlanBuilder::Report(PlantGraphProblemKind kind, uint32 index, ErrorCode error,
                                      uint32 count) noexcept {
    NodeState& state = nodes_[index];
    if (state.isReported) {
        return Result<void>::Success();
    }

    state.isReported = true;
    return settings_.problems.TryPushBack({.kind = kind,
                                           .node = state.node->id,
                                           .graph = state.graph,
                                           .error = error,
                                           .count = count});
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

Result<void> PlantPlanBuilder::AddEdges(uint32 index, Name pin) noexcept {
    for (uint32 edge = nodes_[index].firstEdge; edge != None; edge = nextEdge_[edge]) {
        if (pin.IsNone() || settings_.graph.edges[edge].toPin == pin) {
            if (auto added = waitingEdges_.TryPushBack(edge); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> PlantPlanBuilder::Follow(uint32 consumer, Name pin, bool isOptional) noexcept {
    waitingEdges_.Clear();
    passed_.Clear();
    found_.Clear();
    isLooped_ = false;
    if (auto added = AddEdges(consumer, pin); !added) {
        return added;
    }

    for (usize next = 0; next < waitingEdges_.Size(); ++next) {
        const nodegraph::GraphEdge& edge = settings_.graph.edges[waitingEdges_[next]];
        if (auto followed = FollowEdge(edge, consumer, isOptional); !followed) {
            return followed;
        }
    }

    return isLooped_ ? Report(PlantGraphProblemKind::Cycle, consumer) : Result<void>::Success();
}

bool PlantPlanBuilder::IsRerouteLoop(uint32 index) const noexcept {
    uint32 at = index;
    for (usize step = 0; step <= passed_.Size(); ++step) {
        const uint32 edge = nodes_[at].firstEdge;
        const uint32* const before =
            edge == None ? nullptr : byId_.Find(settings_.graph.edges[edge].fromNode);
        if (before == nullptr || !passed_.Contains(*before)) {
            return false;
        }

        at = *before;
        if (at == index) {
            return true;
        }
    }

    return false;
}

Result<void> PlantPlanBuilder::FollowEdge(const nodegraph::GraphEdge& edge, uint32 consumer,
                                          bool isOptional) noexcept {
    const uint32* const index = byId_.Find(edge.fromNode);
    if (index == nullptr) {
        return Report(PlantGraphProblemKind::BadConnection, consumer);
    }

    const NodeState& state = nodes_[*index];
    if (state.type != nullptr) {
        if (edge.fromPin != settings_.nodes.Catalog().OutputKey()) {
            return Report(PlantGraphProblemKind::BadConnection, consumer);
        }

        return found_.Contains(*index) ? Result<void>::Success() : found_.TryPushBack(*index);
    }

    if (!settings_.nodes.Registry().IsReroute(state.node->type)) {
        return Report(PlantGraphProblemKind::UnknownNode, *index);
    }

    if (passed_.Contains(*index)) {
        isLooped_ |= IsRerouteLoop(*index);
        return Result<void>::Success();
    }

    if (state.firstEdge == None) {
        return isOptional ? Result<void>::Success()
                          : Report(PlantGraphProblemKind::MissingInput, consumer);
    }

    if (auto added = passed_.TryPushBack(*index); !added) {
        return added;
    }

    return AddEdges(*index, Name());
}

Result<void> PlantPlanBuilder::TakeInputs(uint32 consumer, uint32 pin) noexcept {
    const PlantNodePin& expected = nodes_[consumer].type->inputs[pin];
    if (found_.Size() > 1 && !expected.allowsMany) {
        return Report(PlantGraphProblemKind::ManyConnections, consumer);
    }

    for (const uint32 source : found_) {
        const PlantNodeType& given = *nodes_[source].type;
        auto taken = given.hasOutput && given.output == expected.type
                         ? inputs_.TryPushBack(Input{pin, source})
                         : Report(PlantGraphProblemKind::BadConnection, consumer);
        if (!taken) {
            return taken;
        }
    }

    return Result<void>::Success();
}

Result<void> PlantPlanBuilder::Open(uint32 index) noexcept {
    const PlantNodeType& type = *nodes_[index].type;
    nodes_[index].visit = Visit::Open;
    nodes_[index].firstInput = static_cast<uint32>(inputs_.Size());
    nodes_[index].nextInput = nodes_[index].firstInput;
    // 읽을 수 없는 설정은 Finish가 알린다.
    auto open = settings_.nodes.Catalog().OpenInputs(settings_.allocator, *nodes_[index].node);
    if (!open) {
        return Result<void>::Failure(open.Error());
    }

    for (uint32 pin = 0; pin < type.inputs.Size(); ++pin) {
        if ((open.Value() >> pin & 1) == 0) {
            continue;
        }

        const Name key = settings_.nodes.Catalog().InputKey(nodes_[index].node->type, pin);
        if (auto followed = Follow(index, key, type.inputs[pin].isOptional); !followed) {
            return followed;
        }

        if (waitingEdges_.IsEmpty() && !type.inputs[pin].isOptional) {
            if (auto reported = Report(PlantGraphProblemKind::MissingInput, index); !reported) {
                return reported;
            }
        }

        if (auto taken = TakeInputs(index, pin); !taken) {
            return taken;
        }
    }

    nodes_[index].inputEnd = static_cast<uint32>(inputs_.Size());
    return stack_.TryPushBack(index);
}

bool PlantPlanBuilder::HasSamePlace(const NodeState& state) const noexcept {
    uint32 taken = 0;
    for (uint32 at = state.firstInput; at < state.inputEnd; ++at) {
        const uint32 places = nodes_[inputs_[at].node].places;
        if (at == state.firstInput || inputs_[at].pin != inputs_[at - 1].pin) {
            taken = 0;
        }

        if ((taken & places) != 0) {
            return true;
        }

        taken |= places;
    }

    return false;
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
        if (state.nextInput == state.inputEnd) {
            const uint32 done = stack_.Last();
            (void)stack_.TryPopBack();
            if (auto finished = Finish(done, steps); !finished) {
                return finished;
            }

            continue;
        }

        const uint32 input = inputs_[state.nextInput++].node;
        if (nodes_[input].visit == Visit::Done) {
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
    PlantGraphProblem problem{.kind = PlantGraphProblemKind::BadSettings};
    uint32 connectedPins = 0;
    for (uint32 at = state.firstInput; at < state.inputEnd; ++at) {
        connectedPins |= 1u << inputs_[at].pin;
    }

    auto work = type.makeWork({.allocator = settings_.allocator,
                               .objects = settings_.objects,
                               .access = settings_.access,
                               .record = record,
                               .meshes = settings_.meshes,
                               .problem = &problem,
                               .surfaces = settings_.surfaces,
                               .connectedPins = connectedPins});
    if (!work) {
        return IsCallerError(work.Error())
                   ? Result<void>::Failure(work.Error())
                   : Report(problem.kind, index, work.Error(), problem.count);
    }

    state.places = work.Value()->Places();
    if (HasSamePlace(state)) {
        return Report(PlantGraphProblemKind::SamePlace, index);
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
    HashPlantPart(hasher, Span<const uint8>(reinterpret_cast<const uint8*>(type.type.Data()),
                                            type.type.ByteCount()));
    hasher.Update(
        Span<const uint8>(reinterpret_cast<const uint8*>(&type.revision), sizeof(type.revision)));
    HashPlantPart(hasher, record);
    for (uint32 at = state.firstInput; at < state.inputEnd; ++at) {
        const PlantGraphPlan::StepInput input{inputs_[at].pin, nodes_[inputs_[at].node].step};
        if (auto added = step.inputs.TryPushBack(input); !added) {
            return added;
        }

        // 잇지 않은 핀이 있으므로 어느 핀인지도 넣는다.
        hasher.Update(
            Span<const uint8>(reinterpret_cast<const uint8*>(&input.pin), sizeof(input.pin)));
        hasher.Update(Span<const uint8>(steps[input.step].fingerprint.bytes));
    }

    hasher.Update(Span<const uint8>(step.work->OutsideHash().bytes));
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

            if (auto followed = Follow(index, Name(), false); !followed) {
                return followed;
            }

            if (found_.Size() != 1) {
                const auto kind = found_.IsEmpty() ? PlantGraphProblemKind::MissingInput
                                                   : PlantGraphProblemKind::ManyConnections;
                if (auto reported = Report(kind, index); !reported) {
                    return reported;
                }

                continue;
            }

            index = found_[0];
        }

        if (IsPlantSettingsPin(nodes_[index].type->output)) {
            if (auto reported = Report(PlantGraphProblemKind::NoOutput, index); !reported) {
                return reported;
            }

            continue;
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
