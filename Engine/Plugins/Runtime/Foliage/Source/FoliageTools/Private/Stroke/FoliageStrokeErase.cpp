// 지우기(Docs/Design/Foliage 9.7.2절). UE의 식은 FoliageEdMode.cpp의 RemoveInstancesForBrush에
// 있다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageStrokeState.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <FoliageTools/Placement/FoliagePaintType.h>
#include <FoliageTools/Search/FoliageInstanceSearch.h>
#include <FoliageTools/Stroke/FoliageChangeSink.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/World.h>

namespace rocks {

Result<FoliageStrokeOutcome> FoliageStroke::State::Erase(const FoliagePaintType& type,
                                                         const FoliageBrush& brush) noexcept {
    using Out = Result<FoliageStrokeOutcome>;
    FoliageStrokeOutcome outcome;
    if (auto focused = search.Focus(type.Type(), brush.center, brush.radius); !focused) {
        return Out::Failure(focused.Error());
    }

    Array<FoliageFoundInstance> found(FoliageAllocator());
    if (auto collected = search.Collect(brush.center, brush.radius, found); !collected) {
        return Out::Failure(collected.Error());
    }

    const double area = math::Pi<double> * brush.radius * brush.radius;
    const usize kept = type.Rules().KeptCount(area, settings.eraseDensity);
    if (found.Size() <= kept) {
        return Out::Success(outcome);
    }

    const double pressure = math::Clamp(static_cast<double>(brush.pressure), 0.0, 1.0);
    const usize count =
        static_cast<usize>(math::Round(static_cast<double>(found.Size() - kept) * pressure));
    auto removed = RemoveRandom(found.View(), count, outcome);
    return removed ? Out::Success(outcome) : Out::Failure(removed.Error());
}

Result<void> FoliageStroke::State::RemoveRandom(Span<const FoliageFoundInstance> found, usize count,
                                                FoliageStrokeOutcome& outcome) noexcept {
    if (count == 0) {
        return Result<void>::Success();
    }

    Array<FoliageInstanceKey> allowed(FoliageAllocator());
    // 칸마다 이어져 있으므로 앞의 답을 다시 쓴다.
    ObjectHandle cell;
    bool canEdit = false;
    for (const FoliageFoundInstance& instance : found) {
        if (instance.key.cell != cell) {
            cell = instance.key.cell;
            auto owner = world.With<Component>(
                cell, [](const Component& component) noexcept { return component.GetOwner(); });
            auto level = owner ? world.GetActorLevel(owner.Value())
                               : Result<ObjectHandle>::Failure(owner.Error());
            canEdit = level && sink.CanEdit(world, level.Value());
        }

        if (!canEdit) {
            ++outcome.refusedByLevel;
            continue;
        }

        auto base = BaseOf(instance.key);
        if (!base) {
            return Result<void>::Failure(base.Error());
        }

        // 바닥이 없는 식생은 필터와 상관없이 지울 수 있다.
        auto accepted = base.Value().IsNull() ? Result<bool>::Success(true)
                                              : tracer.Accepts(base.Value(), settings.filter);
        if (!accepted) {
            return Result<void>::Failure(accepted.Error());
        }

        if (accepted.Value()) {
            if (auto pushed = allowed.TryPushBack(instance.key); !pushed) {
                return pushed;
            }
        }
    }

    // 앞의 chosen개를 고르게 뽑는다.
    const usize chosen = math::Min(count, allowed.Size());
    for (usize index = 0; index < chosen; ++index) {
        const usize pick =
            index + random.NextUInt32Below(static_cast<uint32>(allowed.Size() - index));
        const FoliageInstanceKey swapped = allowed[index];
        allowed[index] = allowed[pick];
        allowed[pick] = swapped;
    }

    if (auto removed = RemoveAll(allowed.View().Slice(0, chosen)); !removed) {
        return removed;
    }

    outcome.removed += chosen;
    return Result<void>::Success();
}

Result<void> FoliageStroke::State::RemoveAll(Span<const FoliageInstanceKey> keys) noexcept {
    Array<FoliageInstanceKey> sorted(FoliageAllocator());
    if (auto copied = sorted.TryAppend(keys); !copied) {
        return copied;
    }

    algo::Sort(sorted.View(),
               [](const FoliageInstanceKey& left, const FoliageInstanceKey& right) noexcept {
                   if (left.cell != right.cell) {
                       return ObjectHandleLess(left.cell, right.cell);
                   }

                   return left.block != right.block ? left.block < right.block : left.id < right.id;
               });
    Array<uint32> ids(FoliageAllocator());
    usize first = 0;
    while (first < sorted.Size()) {
        const FoliageInstanceKey& key = sorted[first];
        ids.Clear();
        usize last = first;
        while (last < sorted.Size() && sorted[last].cell == key.cell &&
               sorted[last].block == key.block) {
            if (auto pushed = ids.TryPushBack(sorted[last].id); !pushed) {
                return pushed;
            }

            ++last;
        }

        if (auto removed = edits.Remove(key.cell, key.block, ids.View()); !removed) {
            return removed;
        }

        first = last;
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
