#include "AttributeSolver.h"

#include "AbilitySystemState.h"
#include "AttributeTable.h"

#include <Abilities/AbilitiesLog.h>
#include <Core/Diagnostics/Log.h>

namespace rocks::detail {

namespace {

constexpr usize CycleTextBytes = 512;

} // namespace

AttributeSolver::AttributeSolver(Allocator& allocator) noexcept
    : allocator_(&allocator), path_(allocator), children_(allocator), outputs_(allocator),
      finished_(allocator) {
}

Result<void> AttributeSolver::Push(const Vertex& vertex) noexcept {
    const usize begin = children_.Size();
    if (vertex.node != nullptr) {
        for (IAttributeDependent* const dependent : vertex.node->dependents) {
            if (auto pushed = children_.TryPushBack(Vertex{nullptr, dependent}); !pushed) {
                return pushed;
            }
        }
    } else {
        outputs_.Clear();
        if (auto collected = vertex.dependent->CollectOutputs(outputs_); !collected) {
            return collected;
        }

        for (AttributeNode* const node : outputs_) {
            if (auto pushed = children_.TryPushBack(Vertex{node, nullptr}); !pushed) {
                return pushed;
            }
        }
    }

    // 마칠 때 finished_에 넣는 것이 실패하지 않게 자리를 먼저 잡는다.
    if (auto reserved = finished_.TryReserve(finished_.Size() + path_.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto pushed = path_.TryPushBack(Frame{vertex, begin, begin}); !pushed) {
        return pushed;
    }

    vertex.Visit() = AttributeVisit::Open;
    return Result<void>::Success();
}

void AttributeSolver::Describe(const Vertex& vertex, StringBuilderBase& out) const noexcept {
    // 이름이 잘려도 Error는 남긴다.
    if (vertex.node != nullptr) {
        (void)vertex.node->table.DescribeAttribute(*vertex.node, out);
    } else {
        (void)vertex.dependent->Describe(out);
    }
}

void AttributeSolver::CloseCycle(const Vertex& from, const Vertex& to) noexcept {
    // 의존과 수치가 번갈아 이어지므로 끝의 둘 가운데 하나는 의존이다.
    IAttributeDependent* const closing = from.dependent != nullptr ? from.dependent : to.dependent;
    closing->frozen = true;

    usize first = path_.Size() - 1;
    while (!(path_[first].vertex == to)) {
        --first;
    }

    bool reported = false;
    for (usize index = first; index < path_.Size(); ++index) {
        if (IAttributeDependent* const dependent = path_[index].vertex.dependent) {
            dependent->inCycle = true;
            reported = reported || dependent->cycleReported;
        }
    }

    if (reported) {
        return;
    }

    StringBuilder<CycleTextBytes> text(*allocator_);
    for (usize index = first; index < path_.Size(); ++index) {
        Describe(path_[index].vertex, text);
        (void)text.TryAppend(" -> ");
    }

    Describe(to, text);
    Log::Error(LogAbilities,
               "Attributes depend on each other in a cycle: {Cycle}. The last link keeps its "
               "previous magnitude",
               text.View());
}

Result<void> AttributeSolver::Collect(Span<AttributeNode* const> start) noexcept {
    for (AttributeNode* const node : start) {
        if (node->visit != AttributeVisit::None) {
            continue;
        }

        if (auto pushed = Push(Vertex{node, nullptr}); !pushed) {
            return pushed;
        }

        while (!path_.IsEmpty()) {
            Frame& top = path_.Last();
            if (top.next == children_.Size()) {
                top.vertex.Visit() = AttributeVisit::Done;
                (void)finished_.TryPushBack(top.vertex);
                (void)children_.TryResize(top.begin);
                (void)path_.TryPopBack();
                continue;
            }

            const Vertex child = children_[top.next];
            ++top.next;
            if (child.Visit() == AttributeVisit::Open) {
                CloseCycle(top.vertex, child);
            } else if (child.Visit() == AttributeVisit::None) {
                // top은 여기서부터 무효다.
                if (auto pushed = Push(child); !pushed) {
                    return pushed;
                }
            }
        }
    }

    return Result<void>::Success();
}

Result<void>
AttributeSolver::CollectOthers(const AbilitySystemState& home,
                               Array<SharedPtr<AbilitySystemState>>& others) const noexcept {
    for (const Vertex& vertex : finished_) {
        if (vertex.node == nullptr || &vertex.node->table.Owner() == &home) {
            continue;
        }

        AbilitySystemState& other = vertex.node->table.Owner();
        bool known = false;
        for (const SharedPtr<AbilitySystemState>& found : others) {
            known = known || found.Get() == &other;
        }

        if (known) {
            continue;
        }

        if (auto pushed = others.TryPushBack(other.SharedFromThis()); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

void AttributeSolver::SetSolving(bool solving) noexcept {
    for (const Vertex& vertex : finished_) {
        if (vertex.node != nullptr) {
            vertex.node->table.SetSolving(solving);
        }
    }
}

void AttributeSolver::Finish() noexcept {
    const auto reset = [](const Vertex& vertex) noexcept {
        vertex.Visit() = AttributeVisit::None;
        if (IAttributeDependent* const dependent = vertex.dependent) {
            dependent->cycleReported = dependent->inCycle;
            dependent->inCycle = false;
            dependent->frozen = false;
            dependent->stale = false;
        }
    };
    for (const Vertex& vertex : finished_) {
        reset(vertex);
    }

    // 할당에 실패해 따라가다 만 것이다.
    for (const Frame& frame : path_) {
        reset(frame.vertex);
    }

    path_.Clear();
    children_.Clear();
    finished_.Clear();
}

Result<void> AttributeSolver::Solve(const AbilitySystemState& home,
                                    Span<AttributeNode* const> start,
                                    Array<SharedPtr<AbilitySystemState>>& others) noexcept {
    auto collected = Collect(start);
    if (collected) {
        collected = CollectOthers(home, others);
    }

    if (!collected) {
        Finish();
        return collected;
    }

    SetSolving(true);
    for (usize index = finished_.Size(); index > 0; --index) {
        const Vertex& vertex = finished_[index - 1];
        if (vertex.node != nullptr) {
            if (!vertex.node->dirty) {
                continue;
            }

            vertex.node->table.Evaluate(*vertex.node);
            // 묶음이 없는 동안에는 읽는 쪽이 마지막 값을 그대로 쓴다.
            if (!vertex.node->HasValue()) {
                continue;
            }

            for (IAttributeDependent* const dependent : vertex.node->dependents) {
                dependent->stale = true;
            }
        } else if (vertex.dependent->stale && !vertex.dependent->frozen) {
            vertex.dependent->Refresh();
        }
    }

    SetSolving(false);
    Finish();
    return Result<void>::Success();
}

} // namespace rocks::detail
