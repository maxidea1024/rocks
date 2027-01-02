// 다시 뿌릴 때 바뀌는 것(Docs/Design/Foliage 13.7절).
#include <FoliageTools/Spawn/FoliageSpawnDifference.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Cells/FoliageCellAccess.h"
#include "../Cells/FoliageCellTable.h"
#include "../Surface/FoliageBaseNumbers.h"
#include "FoliageCellVolumes.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/IntVector.h>
#include <Core/Move.h>
#include <Foliage/Cells/FoliageCellActor.generated.h>
#include <Foliage/Cells/FoliageCellActor.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/Cells/FoliageCellGrid.h>
#include <Foliage/FoliageHash.h>
#include <FoliageTools/Cells/FoliageCellLookup.h>
#include <FoliageTools/Placement/FoliagePaintType.h>
#include <FoliageTools/Stroke/FoliageChangeSink.h>
#include <FoliageTools/Stroke/FoliagePaintSettings.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr uint32 NoPlant = NumericLimits<uint32>::Max();

// 지금 있는 식생 하나다.
struct StandingFoliage {
    FoliageInstanceKey key;
    FoliageInstance plant;
    AssetId type;
    // 심은 볼륨의 번호다.
    uint32 volume = 0;
    // 해시가 같은 다음 것이다.
    uint32 next = NoPlant;
    bool isKept = false;
};

struct FoliageSquare {
    ObjectHandle level;
    IntVec2 number{};

    bool operator==(const FoliageSquare&) const noexcept = default;
};

struct FoliageSquareHash {
    uint64 operator()(const FoliageSquare& square) const noexcept {
        return HashCombine(Hash<ObjectHandle>{}(square.level),
                           (static_cast<uint64>(static_cast<uint32>(square.number.x)) << 32) |
                               static_cast<uint32>(square.number.y));
    }
};

// 새 식생이 들어갈 칸이다. 아직 없는 칸이면 component가 null이다.
struct FoliageTargetCell {
    ObjectHandle component;
    Vec3d origin{};
    bool canEdit = false;
};

// 차이를 구하는 동안의 값이다.
class FoliageDifferenceMaker {
public:
    FoliageDifferenceMaker(World& world, FoliageChangeSink& sink,
                           Span<const FoliageSpawnedVolume> volumes,
                           const FoliagePaintSettings& settings) noexcept
        : world_(world), sink_(sink), volumes_(volumes), settings_(settings), cells_(world),
          bases_(world) {
    }

    Result<void> Run(FoliageSpawnDifference& out) noexcept {
        if (auto read = ReadStanding(); !read) {
            return read;
        }

        for (usize volume = 0; volume < volumes_.Size(); ++volume) {
            for (usize plant = 0; plant < volumes_[volume].plants.Size(); ++plant) {
                if (auto matched =
                        Match(static_cast<uint32>(volume), static_cast<uint32>(plant), out);
                    !matched) {
                    return matched;
                }
            }
        }

        return CollectRemoved(out);
    }

private:
    static uint64 HashOf(ObjectHandle cell, const AssetId& type, uint32 volume,
                         const Vector3<float>& position) noexcept {
        uint64 hash = AddFoliageHash(Hash<ObjectHandle>{}(cell), type);
        hash = AddFoliageHash(hash, volume);
        hash = AddFoliageHash(hash, platform::BitCast<uint32>(position.x));
        hash = AddFoliageHash(hash, platform::BitCast<uint32>(position.y));
        return AddFoliageHash(hash, platform::BitCast<uint32>(position.z));
    }

    Result<void> ReadStanding() noexcept {
        // 볼륨마다의 volumes_ 번호다.
        HashMap<ObjectHandle, uint32> numbers(FoliageAllocator());
        for (usize volume = 0; volume < volumes_.Size(); ++volume) {
            const ObjectHandle actor = volumes_[volume].volume;
            if (!IsFoliageVolume(world_, actor) || numbers.Find(actor) != nullptr) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (auto added = numbers.Insert(actor, static_cast<uint32>(volume)); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        Array<ObjectHandle> cells(FoliageAllocator());
        if (auto collected = CollectFoliageCells(world_, cells); !collected) {
            return collected;
        }

        Array<ObjectHandle> rows(FoliageAllocator());
        for (const ObjectHandle cell : cells) {
            if (auto resolved = ResolveFoliageCellVolumes(world_, cell, rows); !resolved) {
                return resolved;
            }

            if (rows.IsEmpty()) {
                continue;
            }

            auto read = world_.With<FoliageCellComponent>(
                cell, [&](const FoliageCellComponent& component) noexcept {
                    return ReadCell(cell, component, rows.View(), numbers);
                });
            if (!read) {
                return read;
            }
        }

        return Result<void>::Success();
    }

    // rows는 칸의 볼륨 표의 줄마다 그 볼륨이다.
    Result<void> ReadCell(ObjectHandle cell, const FoliageCellComponent& component,
                          Span<const ObjectHandle> rows,
                          const HashMap<ObjectHandle, uint32>& numbers) noexcept {
        for (usize block = 0; block < component.Blocks().Size(); ++block) {
            const AssetId type = component.Types()[block].asset;
            for (const FoliageInstance& plant : component.Blocks()[block].instances) {
                if (plant.volume >= rows.Size()) {
                    continue;
                }

                const uint32* owner = numbers.Find(rows[plant.volume]);
                if (owner == nullptr) {
                    continue;
                }

                StandingFoliage standing;
                standing.key = FoliageInstanceKey{cell, static_cast<uint32>(block), plant.id};
                standing.plant = plant;
                standing.type = type;
                standing.volume = *owner;
                if (auto added = AddStanding(standing); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddStanding(StandingFoliage& standing) noexcept {
        if (standing_.Size() >= NoPlant) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        const uint32 index = static_cast<uint32>(standing_.Size());
        const uint64 hash =
            HashOf(standing.key.cell, standing.type, standing.volume, standing.plant.position);
        if (uint32* head = heads_.Find(hash)) {
            standing.next = *head;
            *head = index;
        } else if (auto added = heads_.Insert(hash, index); !added) {
            return Result<void>::Failure(added.Error());
        }

        return standing_.TryPushBack(standing);
    }

    Result<FoliageTargetCell> FindTarget(const FoliageSpawnedPlant& plant) noexcept {
        using Out = Result<FoliageTargetCell>;
        auto number = FoliageCellGrid::CellAt(plant.position, settings_.gridSize);
        if (!number) {
            return Out::Failure(number.Error());
        }

        const FoliageSquare square{plant.level, number.Value()};
        if (const FoliageTargetCell* known = targets_.Find(square)) {
            return Out::Success(*known);
        }

        FoliageCellKey key;
        key.level = plant.level;
        key.cell = number.Value();
        key.gridSize = settings_.gridSize;
        key.runtimeGrid = settings_.runtimeGrid;
        key.worldLayers = settings_.worldLayers.View();
        auto actor = cells_.Find(key);
        if (!actor) {
            return Out::Failure(actor.Error());
        }

        FoliageTargetCell target;
        target.canEdit = sink_.CanEdit(world_, plant.level);
        if (!actor.Value().IsNull()) {
            auto component = world_.With<FoliageCellActor>(
                actor.Value(),
                [](const FoliageCellActor& cell) noexcept { return cell.FoliageHandle(); });
            if (!component) {
                return Out::Failure(component.Error());
            }

            target.component = component.Value();
            auto origin = world_.With<FoliageCellComponent>(
                target.component, [](const FoliageCellComponent& cell) noexcept {
                    return cell.WorldTransformOrComponents().translation;
                });
            if (!origin) {
                return Out::Failure(origin.Error());
            }

            target.origin = origin.Value();
        }

        auto added = targets_.Insert(square, target);
        return added ? Out::Success(target) : Out::Failure(added.Error());
    }

    // 지금 있는 것과 같으면 그대로 두고, 아니면 심을 것에 더한다.
    Result<void> Match(uint32 volume, uint32 number, FoliageSpawnDifference& out) noexcept {
        const FoliageSpawnedVolume& source = volumes_[volume];
        const FoliageSpawnedPlant& plant = source.plants[number];
        if (plant.type >= source.types.Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto target = FindTarget(plant);
        if (!target) {
            return Result<void>::Failure(target.Error());
        }

        const ObjectHandle cell = target.Value().component;
        if (!cell.IsNull()) {
            auto kept = Keep(volume, source.types[plant.type].Type().asset, plant, cell,
                             target.Value().origin);
            if (!kept || kept.Value()) {
                out.kept += kept ? 1 : 0;
                return kept ? Result<void>::Success() : Result<void>::Failure(kept.Error());
            }
        }

        if (!target.Value().canEdit) {
            ++out.refusedByLevel;
            return Result<void>::Success();
        }

        return out.added.TryPushBack(FoliageSpawnDifference::Addition{volume, number});
    }

    Result<bool> Keep(uint32 volume, const AssetId& type, const FoliageSpawnedPlant& plant,
                      ObjectHandle cell, const Vec3d& origin) noexcept {
        FoliageInstance wanted = plant.plant;
        wanted.position = Vector3<float>(plant.position - origin);
        const uint32* head = heads_.Find(HashOf(cell, type, volume, wanted.position));
        if (head == nullptr) {
            return Result<bool>::Success(false);
        }

        auto base = bases_.Find(cell, plant.level, plant.base);
        if (!base || !base.Value()) {
            return base ? Result<bool>::Success(false) : Result<bool>::Failure(base.Error());
        }

        wanted.base = *base.Value();
        for (uint32 index = *head; index != NoPlant; index = standing_[index].next) {
            StandingFoliage& standing = standing_[index];
            wanted.id = standing.plant.id;
            wanted.volume = standing.plant.volume;
            if (!standing.isKept && standing.key.cell == cell && standing.type == type &&
                standing.volume == volume && standing.plant == wanted) {
                standing.isKept = true;
                return Result<bool>::Success(true);
            }
        }

        return Result<bool>::Success(false);
    }

    Result<void> CollectRemoved(FoliageSpawnDifference& out) noexcept {
        // 칸마다 이어져 있으므로 앞의 답을 다시 쓴다.
        ObjectHandle cell;
        bool canEdit = false;
        for (const StandingFoliage& standing : standing_) {
            if (standing.isKept) {
                continue;
            }

            if (standing.key.cell != cell) {
                cell = standing.key.cell;
                canEdit = !EditableFoliageLevel(world_, sink_, cell).IsNull();
            }

            if (!canEdit) {
                ++out.refusedByLevel;
                continue;
            }

            if (auto pushed = out.removed.TryPushBack(standing.key); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    World& world_;
    FoliageChangeSink& sink_;
    Span<const FoliageSpawnedVolume> volumes_;
    const FoliagePaintSettings& settings_;
    FoliageCellTable cells_;
    FoliageBaseNumbers bases_;
    Array<StandingFoliage> standing_{FoliageAllocator()};
    // 해시마다의 첫 standing_ 번호다.
    HashMap<uint64, uint32> heads_{FoliageAllocator()};
    HashMap<FoliageSquare, FoliageTargetCell, FoliageSquareHash> targets_{FoliageAllocator()};
};

} // namespace

Result<FoliageSpawnDifference>
FoliageSpawnDifference::Make(World& world, FoliageChangeSink& sink,
                             Span<const FoliageSpawnedVolume> volumes,
                             const FoliagePaintSettings& settings) noexcept {
    FoliageSpawnDifference out;
    FoliageDifferenceMaker maker(world, sink, volumes, settings);
    auto made = maker.Run(out);
    return made ? Result<FoliageSpawnDifference>::Success(Move(out))
                : Result<FoliageSpawnDifference>::Failure(made.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
