// 지우기(Docs/Design/Foliage 9.7.2절). UE의 식은 FoliageEdMode.cpp의 RemoveInstancesForBrush에
// 있다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageStrokeState.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <FoliageTools/Placement/FoliagePaintType.h>
#include <FoliageTools/Search/FoliageInstanceSearch.h>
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
    auto thinned = Thin(found.View(), kept, brush.pressure, outcome);
    return thinned ? Out::Success(outcome) : Out::Failure(thinned.Error());
}

Result<void> FoliageStroke::State::Thin(Span<const FoliageFoundInstance> found, usize kept,
                                        float pressure, FoliageStrokeOutcome& outcome) noexcept {
    if (found.Size() <= kept) {
        return Result<void>::Success();
    }

    const double share = math::Clamp(static_cast<double>(pressure), 0.0, 1.0);
    const usize count =
        static_cast<usize>(math::Round(static_cast<double>(found.Size() - kept) * share));
    return RemoveRandom(found, count, outcome);
}

Result<FoliageStrokeOutcome> FoliageStroke::State::EraseOnActor(const FoliagePaintType& type,
                                                                ObjectHandle actor) noexcept {
    using Out = Result<FoliageStrokeOutcome>;
    FoliageStrokeOutcome outcome;
    const auto* foliage = world.GetSubsystem<FoliageWorldSubsystem>();
    if (foliage == nullptr) {
        return Out::Failure(ErrorCode::DependencyFailed);
    }

    Array<ObjectHandle> all(FoliageAllocator());
    if (auto listed = foliage->AppendCells(all); !listed) {
        return Out::Failure(listed.Error());
    }

    Array<FoliageInstanceKey> keys(FoliageAllocator());
    for (const ObjectHandle cell : all) {
        const usize first = keys.Size();
        auto read = Result<void>::Success();
        // 지우는 중인 칸은 With가 실패한다. 없는 것으로 본다.
        (void)world.With<FoliageCellComponent>(
            cell, [&](const FoliageCellComponent& value) noexcept {
                for (usize block = 0; block < value.Blocks().Size(); ++block) {
                    if (value.Types()[block] != type.Type()) {
                        continue;
                    }

                    const Array<FoliageInstance>& instances = value.Blocks()[block].instances;
                    read = keys.TryReserve(keys.Size() + instances.Size());
                    for (usize index = 0; read && index < instances.Size(); ++index) {
                        (void)keys.TryPushBack(FoliageInstanceKey{cell, static_cast<uint32>(block),
                                                                  instances[index].id});
                    }

                    break;
                }
            });
        if (!read) {
            return Out::Failure(read.Error());
        }

        usize kept = first;
        ObjectHandle known;
        bool isOnActor = false;
        for (usize index = first; index < keys.Size(); ++index) {
            auto base = bases.Find(keys[index]);
            if (!base) {
                return Out::Failure(base.Error());
            }

            if (base.Value() != known) {
                known = base.Value();
                auto owner = world.With<Component>(
                    known, [](const Component& value) noexcept { return value.GetOwner(); });
                isOnActor = owner && owner.Value() == actor;
            }

            if (isOnActor && !known.IsNull()) {
                keys[kept++] = keys[index];
            }
        }

        if (kept != first && !CanEditCell(cell)) {
            outcome.refusedByLevel += kept - first;
            kept = first;
        }

        // 줄이는 것이라 실패하지 않는다.
        (void)keys.TryResize(kept);
    }

    outcome.removed = keys.Size();
    auto removed = RemoveAll(keys.View());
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
            canEdit = CanEditCell(cell);
        }

        if (!canEdit) {
            ++outcome.refusedByLevel;
            continue;
        }

        auto base = bases.Find(instance.key);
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

    // 숨긴 Actor는 이제 면이 아니다.
    tracer.ForgetSurfaces();
    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
