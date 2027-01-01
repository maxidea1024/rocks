#include "FoliageToolTypes.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"
#include "../Palette/FoliagePalette.h"
#include "../Types/FoliageActorTraitsReader.h"
#include "FoliageTypeOpener.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <FoliageTools/Actors/FoliageActorEdits.h>
#include <World/World.h>

namespace rocks {

FoliageToolTypes::FoliageToolTypes(World& world, FoliageTypeOpener& sources) noexcept
    : world_(world), sources_(sources) {
}

Result<void> FoliageToolTypes::Refresh() noexcept {
    for (UniquePtr<FoliageToolType>& each : types_) {
        each->isListed = false;
        each->placed = 0;
        each->grown = 0;
        each->checksActors = true;
    }

    Array<SoftObjectRef<FoliageType>> palette(FoliageAllocator());
    auto listed = AppendFoliagePalette(world_, palette);
    for (usize index = 0; listed && index < palette.Size(); ++index) {
        auto entry = Ensure(palette[index]);
        if (entry) {
            entry.Value()->isListed = true;
        } else {
            listed = Result<void>::Failure(entry.Error());
        }
    }

    if (listed && !pinned_.IsNull()) {
        auto entry = Ensure(pinned_);
        if (entry) {
            entry.Value()->isListed = true;
        } else {
            listed = Result<void>::Failure(entry.Error());
        }
    }

    if (listed) {
        listed = ListPlaced();
    }

    if (!listed) {
        return listed;
    }

    for (usize index = types_.Size(); index-- > 0;) {
        if (!types_[index]->isListed) {
            (void)types_.TryRemoveAt(index);
        }
    }

    ++revision_;
    return Result<void>::Success();
}

Result<void> FoliageToolTypes::RecountPlaced() noexcept {
    Array<usize> before(FoliageAllocator());
    if (auto reserved = before.TryReserve(types_.Size()); !reserved) {
        return reserved;
    }

    for (const UniquePtr<FoliageToolType>& each : types_) {
        (void)before.TryPushBack(each->placed);
    }

    for (UniquePtr<FoliageToolType>& each : types_) {
        each->placed = 0;
    }

    auto listed = ListPlaced();
    bool isSame = before.Size() == types_.Size();
    for (usize index = 0; isSame && index < before.Size(); ++index) {
        isSame = types_[index]->placed == before[index];
    }

    revision_ += isSame ? 0 : 1;
    return listed;
}

Result<void> FoliageToolTypes::ListPlaced() noexcept {
    const auto* foliage = world_.GetSubsystem<FoliageWorldSubsystem>();
    if (foliage == nullptr) {
        return Result<void>::Success();
    }

    HashMap<FoliageRowKey, Grown> grown(FoliageAllocator());
    Array<ObjectHandle> cells(FoliageAllocator());
    auto listed = foliage->AppendCells(cells);
    for (usize index = 0; listed && index < cells.Size(); ++index) {
        (void)world_.With<FoliageCellComponent>(
            cells[index], [&](const FoliageCellComponent& cell) noexcept {
                const usize blocks = math::Min(cell.Types().Size(), cell.Blocks().Size());
                for (usize block = 0; listed && block < blocks; ++block) {
                    // 모두 지운 타입의 줄은 정리할 때까지 남는다.
                    const usize count = cell.Blocks()[block].instances.Size();
                    if (count == 0 || cell.Types()[block].IsNull()) {
                        continue;
                    }

                    auto entry = Ensure(cell.Types()[block]);
                    if (entry) {
                        entry.Value()->isListed = true;
                        entry.Value()->placed += count;
                        entry.Value()->grown += CountGrown(
                            cell, {cells[index], static_cast<uint32>(block)}, grown_, grown);
                    } else {
                        listed = Result<void>::Failure(entry.Error());
                    }
                }
            });
    }

    grown_ = Move(grown);
    return listed;
}

usize FoliageToolTypes::CountGrown(const FoliageCellComponent& cell, const FoliageRowKey& key,
                                   const HashMap<FoliageRowKey, Grown>& known,
                                   HashMap<FoliageRowKey, Grown>& next) noexcept {
    // 손으로만 칠한 칸이 대부분이다.
    if (cell.Volumes().IsEmpty()) {
        return 0;
    }

    Grown grown;
    grown.revision = cell.BlockRevision(key.row);
    const Grown* const before = known.Find(key);
    if (before != nullptr && before->revision == grown.revision) {
        grown.count = before->count;
    } else {
        for (const FoliageInstance& plant : cell.Blocks()[key.row].instances) {
            grown.count += plant.volume != FoliageInstance::NoVolume ? 1 : 0;
        }
    }

    // 적지 못하면 다음에 다시 센다.
    (void)next.Insert(key, grown);
    return grown.count;
}

Result<FoliageToolType*> FoliageToolTypes::Ensure(const SoftObjectRef<FoliageType>& type) noexcept {
    using Out = Result<FoliageToolType*>;
    for (UniquePtr<FoliageToolType>& each : types_) {
        if (each->type.asset == type.asset) {
            return Out::Success(each.Get());
        }
    }

    auto made = UniquePtr<FoliageToolType>::TryMake(FoliageAllocator());
    if (!made) {
        return Out::Failure(made.Error());
    }

    FoliageToolType* const entry = made.Value().Get();
    entry->isEnabled = !IsTurnedOff(type.asset);
    if (auto copied = entry->type.TryAssign(type.asset, type.objectPath.View()); !copied) {
        return Out::Failure(copied.Error());
    }

    auto added = types_.TryPushBack(Move(made.Value()));
    return added ? Out::Success(entry) : Out::Failure(added.Error());
}

const FoliageToolType* FoliageToolTypes::Find(const AssetId& type) const noexcept {
    for (const UniquePtr<FoliageToolType>& each : types_) {
        if (each->type.asset == type) {
            return each.Get();
        }
    }

    return nullptr;
}

bool FoliageToolTypes::IsTurnedOff(const AssetId& type) const noexcept {
    for (const AssetId& each : turnedOff_) {
        if (each == type) {
            return true;
        }
    }

    return false;
}

bool FoliageToolTypes::SetEnabled(const AssetId& type, bool isEnabled) noexcept {
    for (UniquePtr<FoliageToolType>& each : types_) {
        if (each->type.asset != type) {
            continue;
        }

        if (!isEnabled && !IsTurnedOff(type) && !turnedOff_.TryPushBack(type)) {
            return false;
        }

        for (usize index = turnedOff_.Size(); isEnabled && index-- > 0;) {
            if (turnedOff_[index] == type) {
                (void)turnedOff_.TryRemoveAt(index);
            }
        }

        revision_ += each->isEnabled != isEnabled ? 1 : 0;
        each->isEnabled = isEnabled;
        return true;
    }

    return false;
}

Result<void> FoliageToolTypes::SetTurnedOff(Span<const AssetId> types) noexcept {
    Array<AssetId> next(FoliageAllocator());
    if (auto copied = next.TryAppend(types); !copied) {
        return copied;
    }

    turnedOff_ = Move(next);
    for (UniquePtr<FoliageToolType>& each : types_) {
        each->isEnabled = !IsTurnedOff(each->type.asset);
    }

    ++revision_;
    return Result<void>::Success();
}

bool FoliageToolTypes::HasEnabled() const noexcept {
    for (const UniquePtr<FoliageToolType>& each : types_) {
        if (each->isEnabled) {
            return true;
        }
    }

    return false;
}

Result<void> FoliageToolTypes::Pin(const SoftObjectRef<FoliageType>& type) noexcept {
    if (auto copied = pinned_.TryAssign(type.asset, type.objectPath.View()); !copied) {
        return copied;
    }

    return Refresh();
}

void FoliageToolTypes::Unpin() noexcept {
    pinned_ = SoftObjectRef<FoliageType>(FoliageAllocator());
    // 실패하면 다음 Refresh가 뺀다.
    (void)Refresh();
}

void FoliageToolTypes::Reread(Span<const AssetId> types) noexcept {
    for (UniquePtr<FoliageToolType>& each : types_) {
        bool isWanted = types.IsEmpty();
        for (const AssetId& type : types) {
            isWanted |= type == each->type.asset;
        }

        if (!isWanted) {
            continue;
        }

        each->isStale = true;
        each->checksActors = true;
        // 앞에 실패한 요청은 다시 한다. 그사이 저장했을 수 있다.
        each->reader.Retry();
    }
}

void FoliageToolTypes::Update() noexcept {
    for (UniquePtr<FoliageToolType>& each : types_) {
        FoliageToolType& entry = *each;
        const bool wasActor = entry.isActor;
        const usize staleActors = entry.staleActors;
        const ErrorCode problem = entry.problem;
        if (entry.isStale) {
            UpdateValues(entry);
        }

        if (entry.checksActors) {
            entry.checksActors = false;
            entry.staleActors = entry.isActor && entry.placed > 0 ? CountStale(entry) : 0;
        }

        const bool isSame = entry.isActor == wasActor && entry.staleActors == staleActors &&
                            entry.problem == problem;
        revision_ += isSame ? 0 : 1;
    }
}

void FoliageToolTypes::UpdateValues(FoliageToolType& entry) noexcept {
    const Result<void> read = Read(entry);
    const ErrorCode problem = read ? ErrorCode::None : read.Error();
    entry.isStale = problem == ErrorCode::NotReady;
    if (problem != ErrorCode::None && problem != ErrorCode::NotReady && problem != entry.problem) {
        Log::Warning(LogFoliageEditor, "Foliage type {Type} cannot be painted: {Error}",
                     entry.type.asset, ErrorCodeName(problem));
    }

    // 기다리는 동안에는 앞의 까닭을 두어 같은 Warning을 되풀이하지 않는다.
    if (!entry.isStale || entry.problem == ErrorCode::None) {
        entry.problem = problem;
    }
}

usize FoliageToolTypes::CountStale(const FoliageToolType& entry) noexcept {
    auto source = sources_.Open(entry.type.asset);
    if (!source) {
        return 0;
    }

    const auto traits = ReadFoliageActorTraits(source.Value());
    if (!traits) {
        return 0;
    }

    // 클래스를 비운 타입은 맞출 것이 없다. 칠할 수 없는 까닭은 problem이 말한다.
    const auto stale = CountStaleFoliageActors(world_, entry.type, traits.Value());
    return stale ? stale.Value() : 0;
}

Result<void> FoliageToolTypes::Read(FoliageToolType& entry) noexcept {
    auto paint = entry.reader.Read(world_, sources_, entry.type);
    entry.isActor = entry.reader.IsActor();
    if (!paint) {
        return Result<void>::Failure(paint.Error());
    }

    entry.paint.Emplace(Move(paint.Value()));
    return Result<void>::Success();
}

bool FoliageToolTypes::IsWaiting() const noexcept {
    for (const UniquePtr<FoliageToolType>& each : types_) {
        if (each->isStale || each->checksActors) {
            return true;
        }
    }

    return false;
}

Result<void> FoliageToolTypes::AppendReady(Array<const FoliagePaintType*>& out,
                                           Which which) const noexcept {
    for (const UniquePtr<FoliageToolType>& each : types_) {
        if (!each->paint || (which == Which::Enabled && !each->isEnabled)) {
            continue;
        }

        if (auto pushed = out.TryPushBack(&*each->paint); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

double FoliageToolTypes::LargestSingleRadius() const noexcept {
    double largest = 0.0;
    for (const UniquePtr<FoliageToolType>& each : types_) {
        if (each->isEnabled && each->paint) {
            largest = math::Max(largest, static_cast<double>(each->paint->Rules().Radius(true)));
        }
    }

    return largest;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
