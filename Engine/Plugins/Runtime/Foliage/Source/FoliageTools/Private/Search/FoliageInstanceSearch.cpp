// 자리로 놓은 식생 찾기(Docs/Design/Foliage 9.6절).
#include <FoliageTools/Search/FoliageInstanceSearch.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <Foliage/FoliageAllocator.h>
#include <World/World.h>

namespace rocks {

namespace {

// 기억한 묶음이 이보다 많아지면 없어진 칸의 것을 지운다. 칸 하나에 종류가 여럿이라 칸 수의 몇
// 배까지 둔다.
constexpr usize FoliageRememberedBlocksPerCell = 64;

double FoliageAxisReach(double x, double y, double z, double radius) noexcept {
    return Vec3d(x, y, z).Length() * radius;
}

} // namespace

FoliageInstanceSearch::FoliageInstanceSearch(World& world) noexcept
    : world_(&world), blocks_(FoliageAllocator()), cells_(FoliageAllocator()),
      near_(FoliageAllocator()) {
}

FoliageInstanceSearch::~FoliageInstanceSearch() noexcept = default;

FoliageInstanceSearch::CellBox
FoliageInstanceSearch::BoxOf(const Mat4d& toCell, const Vec3d& center, double radius) noexcept {
    const Vec3d middle = toCell.TransformPoint(center);
    // 구가 옮겨진 타원체의 축마다 가장 먼 거리다.
    const Vec3d x = toCell.TransformVector(Vec3d(1.0, 0.0, 0.0));
    const Vec3d y = toCell.TransformVector(Vec3d(0.0, 1.0, 0.0));
    const Vec3d z = toCell.TransformVector(Vec3d(0.0, 0.0, 1.0));
    // 경계의 것을 반올림으로 놓치지 않게 조금 키운다. 정확한 거리는 월드에서 다시 본다.
    const double grown = radius * 1.000001 + 0.01;
    const Vec3d reach(FoliageAxisReach(x.x, y.x, z.x, grown),
                      FoliageAxisReach(x.y, y.y, z.y, grown),
                      FoliageAxisReach(x.z, y.z, z.z, grown));
    return CellBox{middle - reach, middle + reach};
}

Result<void> FoliageInstanceSearch::Focus(const SoftObjectRef<FoliageType>& type,
                                          const Vec3d& center, double radius) noexcept {
    near_.Clear();
    cells_.Clear();
    const auto* foliage = world_->GetSubsystem<FoliageWorldSubsystem>();
    if (foliage == nullptr) {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    if (auto listed = foliage->AppendCells(cells_); !listed) {
        return listed;
    }

    if (blocks_.Count() > (cells_.Size() + 1) * FoliageRememberedBlocksPerCell) {
        ForgetGoneCells();
    }

    for (const ObjectHandle handle : cells_) {
        auto focused = Result<void>::Success();
        // 지우는 중인 칸은 With가 실패한다. 없는 것으로 본다.
        (void)world_->With<FoliageCellComponent>(
            handle, [&](const FoliageCellComponent& cell) noexcept {
                focused = FocusCell(cell, type, center, radius);
            });
        if (!focused) {
            near_.Clear();
            return focused;
        }
    }

    return Result<void>::Success();
}

Result<void> FoliageInstanceSearch::FocusCell(const FoliageCellComponent& cell,
                                              const SoftObjectRef<FoliageType>& type,
                                              const Vec3d& center, double radius) noexcept {
    const Span<const SoftObjectRef<FoliageType>> types = cell.Types();
    const Span<const FoliageEditBlock> blocks = cell.Blocks();
    usize index = 0;
    while (index < types.Size() && types[index] != type) {
        ++index;
    }

    if (index >= types.Size() || index >= blocks.Size() || blocks[index].instances.IsEmpty()) {
        return Result<void>::Success();
    }

    const uint32 number = static_cast<uint32>(index);
    auto found = FindBlock(cell, number);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    Block& block = *found.Value();
    Near near;
    near.key = BlockKey{cell.Handle(), number};
    near.block = &block;
    near.toWorld = cell.WorldMatrix();
    auto toCell = near.toWorld.TryInverse();
    if (!toCell) {
        // 크기가 0인 칸의 식생은 보이지 않는다.
        return Result<void>::Success();
    }

    near.toCell = toCell.Value();
    const CellBox box = BoxOf(near.toCell, center, radius);
    if (box.high.x < block.low.x || box.low.x > block.high.x || box.high.y < block.low.y ||
        box.low.y > block.high.y || box.high.z < block.low.z || box.low.z > block.high.z) {
        return Result<void>::Success();
    }

    if (!block.isGridFilled) {
        block.grid.Clear();
        for (const FoliageInstance& instance : blocks[index].instances) {
            if (auto added = block.grid.Add(instance.id, instance.position); !added) {
                return added;
            }
        }

        block.isGridFilled = true;
    }

    return near_.TryPushBack(near);
}

Result<FoliageInstanceSearch::Block*>
FoliageInstanceSearch::FindBlock(const FoliageCellComponent& cell, uint32 block) noexcept {
    using Out = Result<Block*>;
    const BlockKey key{cell.Handle(), block};
    UniquePtr<Block>* known = blocks_.Find(key);
    if (known == nullptr) {
        auto made = UniquePtr<Block>::TryMake(FoliageAllocator());
        if (!made) {
            return Out::Failure(made.Error());
        }

        if (auto added = blocks_.Insert(key, Move(made.Value())); !added) {
            return Out::Failure(added.Error());
        }

        known = blocks_.Find(key);
    }

    Block& remembered = **known;
    const uint64 revision = cell.BlockRevision(block);
    if (remembered.revision == revision) {
        return Out::Success(&remembered);
    }

    const Array<FoliageInstance>& instances = cell.Blocks()[block].instances;
    remembered.isGridFilled = false;
    remembered.low = Vec3d(instances[0].position);
    remembered.high = remembered.low;
    for (const FoliageInstance& instance : instances) {
        const Vec3d at(instance.position);
        remembered.low = Vec3d(math::Min(remembered.low.x, at.x), math::Min(remembered.low.y, at.y),
                               math::Min(remembered.low.z, at.z));
        remembered.high =
            Vec3d(math::Max(remembered.high.x, at.x), math::Max(remembered.high.y, at.y),
                  math::Max(remembered.high.z, at.z));
    }

    remembered.revision = revision;
    return Out::Success(&remembered);
}

Result<void> FoliageInstanceSearch::Collect(const Vec3d& center, double radius,
                                            Array<FoliageFoundInstance>& out) const noexcept {
    const double limit = radius * radius;
    for (const Near& near : near_) {
        const CellBox box = BoxOf(near.toCell, center, radius);
        const usize first = out.Size();
        auto added = Result<void>::Success();
        near.block->grid.VisitInBox(
            box.low, box.high, [&](uint32 id, const Vector3<float>& position) noexcept {
                const Vec3d world = near.toWorld.TransformPoint(Vec3d(position));
                if ((world - center).LengthSquared() <= limit) {
                    added = out.TryPushBack(FoliageFoundInstance{
                        FoliageInstanceKey{near.key.cell, near.key.block, id}, world});
                }

                return added.IsOk();
            });
        if (!added) {
            return added;
        }

        algo::Sort(
            out.View().Slice(first, out.Size() - first),
            [](const FoliageFoundInstance& left, const FoliageFoundInstance& right) noexcept {
                return left.key.id < right.key.id;
            });
    }

    return Result<void>::Success();
}

bool FoliageInstanceSearch::HasAny(const Vec3d& center, double radius,
                                   const HashSet<FoliageInstanceKey>* except) const noexcept {
    const double limit = radius * radius;
    for (const Near& near : near_) {
        const CellBox box = BoxOf(near.toCell, center, radius);
        const bool finished = near.block->grid.VisitInBox(
            box.low, box.high, [&](uint32 id, const Vector3<float>& position) noexcept {
                const Vec3d world = near.toWorld.TransformPoint(Vec3d(position));
                return (world - center).LengthSquared() > limit ||
                       (except != nullptr &&
                        except->Contains(FoliageInstanceKey{near.key.cell, near.key.block, id}));
            });
        if (!finished) {
            return true;
        }
    }

    return false;
}

void FoliageInstanceSearch::NoteChange(ObjectHandle cell, uint32 block, uint64 before, uint64 after,
                                       Span<const FoliageInstance> removed,
                                       Span<const FoliageInstance> added) noexcept {
    UniquePtr<Block>* found = blocks_.Find(BlockKey{cell, block});
    if (found == nullptr) {
        return;
    }

    Block& remembered = **found;
    if (remembered.revision != before) {
        remembered.revision = 0;
        return;
    }

    bool isCurrent = true;
    if (remembered.isGridFilled) {
        for (const FoliageInstance& instance : removed) {
            isCurrent = remembered.grid.Remove(instance.id, instance.position) && isCurrent;
        }
    }

    for (const FoliageInstance& instance : added) {
        const Vec3d at(instance.position);
        remembered.low = Vec3d(math::Min(remembered.low.x, at.x), math::Min(remembered.low.y, at.y),
                               math::Min(remembered.low.z, at.z));
        remembered.high =
            Vec3d(math::Max(remembered.high.x, at.x), math::Max(remembered.high.y, at.y),
                  math::Max(remembered.high.z, at.z));
        if (remembered.isGridFilled && isCurrent) {
            isCurrent = remembered.grid.Add(instance.id, instance.position).IsOk();
        }
    }

    // 다 고치지 못했으면 다음 Focus가 다시 읽는다.
    remembered.revision = isCurrent ? after : 0;
}

void FoliageInstanceSearch::ForgetGoneCells() noexcept {
    (void)blocks_.EraseIf([this](const BlockKey& key, const UniquePtr<Block>&) noexcept {
        return !world_->With<FoliageCellComponent>(key.cell, [](FoliageCellComponent&) noexcept {})
                    .IsOk();
    });
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
