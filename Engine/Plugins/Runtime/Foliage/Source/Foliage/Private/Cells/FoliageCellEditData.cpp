#include <Foliage/Cells/FoliageCellEditData.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Move.h>

namespace rocks {

namespace {

// 번호표에서 빼는 줄이다.
constexpr uint32 FoliageRowUnused = FoliageInstance::NoBase;

// rows에서 numbers가 FoliageRowUnused인 줄을 빼고 당긴다. numbers에는 남은 줄의 새 번호를 적는다.
// 뺀 수를 돌려준다.
template <class Row>
usize CompactFoliageRows(Array<Row>& rows, Array<uint32>& numbers) noexcept {
    uint32 kept = 0;
    for (usize index = 0; index < rows.Size(); ++index) {
        if (numbers[index] == FoliageRowUnused) {
            continue;
        }

        if (kept != index) {
            rows[kept] = Move(rows[index]);
        }

        numbers[index] = kept;
        ++kept;
    }

    const usize removed = rows.Size() - kept;
    (void)rows.TryRemoveAt(kept, removed);
    return removed;
}

Result<void> ResetFoliageNumbers(Array<uint32>& numbers, usize count) noexcept {
    if (auto resized = numbers.TryResize(count); !resized) {
        return resized;
    }

    for (uint32& number : numbers) {
        number = FoliageRowUnused;
    }

    return Result<void>::Success();
}

} // namespace

bool FoliageCellEditData::IsEmpty() const noexcept {
    for (const FoliageEditBlock& block : blocks) {
        if (!block.instances.IsEmpty()) {
            return false;
        }
    }

    return true;
}

usize FoliageCellEditData::ByteSize() const noexcept {
    usize size = types.Size() * sizeof(SoftObjectRef<FoliageType>) +
                 bases.Size() * sizeof(FoliageBaseRef) + volumes.Size() * sizeof(SoftEntityId) +
                 actors.Size() * sizeof(FoliageActorRef) + blocks.Size() * sizeof(FoliageEditBlock);
    for (const FoliageEditBlock& block : blocks) {
        size += block.instances.Size() * sizeof(FoliageInstance);
    }

    return size;
}

void FoliageCellEditData::ForgetVolumes(Span<const bool> isGone) noexcept {
    for (FoliageEditBlock& block : blocks) {
        for (FoliageInstance& instance : block.instances) {
            if (instance.volume < isGone.Size() && isGone[instance.volume]) {
                instance.volume = FoliageInstance::NoVolume;
            }
        }
    }
}

Result<usize> FoliageCellEditData::RemoveUnused() noexcept {
    using Out = Result<usize>;
    if (blocks.Size() != types.Size()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    // 옛 번호 → 새 번호다. 실패할 수 있는 일은 여기까지다.
    Array<uint32> blockNumbers(FoliageAllocator());
    Array<uint32> baseNumbers(FoliageAllocator());
    Array<uint32> volumeNumbers(FoliageAllocator());
    if (auto reset = ResetFoliageNumbers(blockNumbers, blocks.Size()); !reset) {
        return Out::Failure(reset.Error());
    }

    if (auto reset = ResetFoliageNumbers(baseNumbers, bases.Size()); !reset) {
        return Out::Failure(reset.Error());
    }

    if (auto reset = ResetFoliageNumbers(volumeNumbers, volumes.Size()); !reset) {
        return Out::Failure(reset.Error());
    }

    for (usize index = 0; index < blocks.Size(); ++index) {
        for (const FoliageInstance& instance : blocks[index].instances) {
            blockNumbers[index] = 0;
            if (instance.base < baseNumbers.Size()) {
                baseNumbers[instance.base] = 0;
            }

            if (instance.volume < volumeNumbers.Size()) {
                volumeNumbers[instance.volume] = 0;
            }
        }
    }

    const usize removedBases = CompactFoliageRows(bases, baseNumbers);
    const usize removedVolumes = CompactFoliageRows(volumes, volumeNumbers);
    if (removedBases != 0 || removedVolumes != 0) {
        for (FoliageEditBlock& block : blocks) {
            for (FoliageInstance& instance : block.instances) {
                if (instance.base < baseNumbers.Size()) {
                    instance.base = baseNumbers[instance.base];
                }

                if (instance.volume < volumeNumbers.Size()) {
                    instance.volume = volumeNumbers[instance.volume];
                }
            }
        }
    }

    (void)CompactFoliageRows(types, blockNumbers);
    // 앞에서 새 번호로 바뀌었어도 뺀 줄은 그대로 FoliageRowUnused다.
    const usize removedTypes = CompactFoliageRows(blocks, blockNumbers);
    usize kept = 0;
    for (usize index = 0; index < actors.Size(); ++index) {
        const uint32 block = actors[index].block;
        // 식생이 없는 줄은 손상된 레벨에만 있다. 함께 뺀다.
        if (block >= blockNumbers.Size() || blockNumbers[block] == FoliageRowUnused) {
            continue;
        }

        if (kept != index) {
            actors[kept] = Move(actors[index]);
        }

        actors[kept].block = blockNumbers[block];
        ++kept;
    }

    (void)actors.TryRemoveAt(kept, actors.Size() - kept);
    return Out::Success(removedTypes + removedBases + removedVolumes);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
