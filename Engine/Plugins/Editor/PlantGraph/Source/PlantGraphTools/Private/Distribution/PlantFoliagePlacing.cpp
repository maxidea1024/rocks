// 찾은 자리에 잎 놓기(Docs/Design/Foliage 17.11절, 17.14절 — UE FPVFoliage::DistributeFoliage).
#include "../Body/PlantBodyWork.h"
#include "PlantBranchReader.h"
#include "PlantSitePicker.h"

#include <Core/Containers/HashMap.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Move.h>
#include <PlantGraphTools/Distribution/PlantFoliagePlacing.h>

namespace rocks::plant {

namespace {

constexpr usize SitesPerBatch = 1024;
constexpr uint32 NoLeaf = NumericLimits<uint32>::Max();

// 이미 놓은 잎을 한 변이 distance인 칸에 나눠 담아 가까운 것을 찾는다.
class LeafMask {
public:
    LeafMask(const PlantFoliage& foliage, float distance, Allocator& allocator) noexcept
        : foliage_(foliage), distance_(distance), first_(allocator), next_(allocator) {
    }

    Result<void> Build() noexcept {
        if (auto sized = next_.TryResize(foliage_.leaves.Size()); !sized) {
            return sized;
        }

        for (usize leaf = 0; leaf < foliage_.leaves.Size(); ++leaf) {
            const uint32 index = static_cast<uint32>(leaf);
            auto cell =
                first_.FindOrAdd(KeyOf(foliage_.leaves[leaf].position, 0, 0, 0), uint32{NoLeaf});
            if (!cell) {
                return Result<void>::Failure(cell.Error());
            }

            next_[leaf] = *cell.Value().value;
            *cell.Value().value = index;
        }

        return Result<void>::Success();
    }

    // distance보다 가까운 잎이 있는지다.
    bool Covers(const Vec3& position) const noexcept {
        // 같은 칸에 있을 때가 가장 많다.
        if (CoversInCell(position, 0, 0, 0)) {
            return true;
        }

        for (int64 x = -1; x <= 1; ++x) {
            for (int64 y = -1; y <= 1; ++y) {
                for (int64 z = -1; z <= 1; ++z) {
                    if ((x != 0 || y != 0 || z != 0) && CoversInCell(position, x, y, z)) {
                        return true;
                    }
                }
            }
        }

        return false;
    }

private:
    // 먼 칸끼리 키가 같아도 거리를 다시 재므로 결과는 같다.
    uint64 KeyOf(const Vec3& position, int64 x, int64 y, int64 z) const noexcept {
        constexpr uint64 Mask = (1ull << 21) - 1;
        return (CellOf(position.x, x) & Mask) | (CellOf(position.y, y) & Mask) << 21 |
               (CellOf(position.z, z) & Mask) << 42;
    }

    uint64 CellOf(float value, int64 offset) const noexcept {
        const double cell = math::Floor(static_cast<double>(value) / distance_);
        return static_cast<uint64>(static_cast<int64>(math::Clamp(cell, -1.0e15, 1.0e15)) + offset);
    }

    bool CoversInCell(const Vec3& position, int64 x, int64 y, int64 z) const noexcept {
        const uint32* const first = first_.Find(KeyOf(position, x, y, z));
        for (uint32 leaf = first != nullptr ? *first : NoLeaf; leaf != NoLeaf; leaf = next_[leaf]) {
            if (Distance(foliage_.leaves[leaf].position, position) < distance_) {
                return true;
            }
        }

        return false;
    }

    const PlantFoliage& foliage_;
    const float distance_;
    HashMap<uint64, uint32> first_;
    Array<uint32> next_;
};

// 뻗는 쪽이 메시의 +Z, 정면이 +Y인 회전이다.
Quat RotationOfSite(const PlantSite& site) noexcept {
    const Vec3& z = site.aim;
    const Vec3 y = PerpendicularTo(z, site.face);
    const Vec3 x = Cross(y, z);
    auto rotation = Quat::TryFromRotationMatrix(
        Mat4::FromRows(Vec4(x.x, x.y, x.z, 0.0f), Vec4(y.x, y.y, y.z, 0.0f),
                       Vec4(z.x, z.y, z.z, 0.0f), Vec4(0.0f, 0.0f, 0.0f, 1.0f)));
    return rotation ? rotation.Value() : Quat::Identity();
}

// 자리마다 팔레트의 항목을 고른다. 비울 자리는 NoLeaf다.
Result<void> PickEntries(const PlantFoliageDistributorSettings& settings,
                         const PlantPalette& palette, const PlantSkeleton& skeleton,
                         Span<const PlantSite> sites, const LeafMask* mask,
                         const PlantBodyWork& work, Array<uint32>& picked) noexcept {
    const PlantDistributionSettings& distribution = settings.distribution;
    PlantSitePicker picker(distribution.conditions, distribution.randomSeed, work.allocator);
    for (const PlantPaletteEntry& entry : palette.entries) {
        if (auto added = picker.Add(entry.conditions); !added) {
            return added;
        }
    }

    if (auto sized = picked.TryResize(sites.Size()); !sized) {
        return sized;
    }

    return work.ForEach(sites.Size(), SitesPerBatch,
                        [&](usize begin, usize end) noexcept -> ErrorCode {
                            PlantSitePicker::Scratch scratch(work.allocator);
                            for (usize at = begin; at < end; ++at) {
                                const PlantSite& site = sites[at];
                                picked[at] = NoLeaf;
                                if (mask != nullptr && mask->Covers(site.position)) {
                                    continue;
                                }

                                const PlantBranch& branch = skeleton.branches[site.branch];
                                const uint64 key = branch.key != 0 ? branch.key : branch.number;
                                auto entry = picker.Pick(site.conditions, key, site.index, scratch);
                                if (!entry) {
                                    return entry.Error();
                                }

                                if (!palette.entries[entry.Value()].isMask) {
                                    picked[at] = entry.Value();
                                }
                            }

                            return ErrorCode::None;
                        });
}

// foliage에서 mesh의 색인이다. 없으면 더한다.
Result<uint32> SlotOfLeafMesh(const SoftObjectRef<StaticMesh>& mesh,
                              PlantFoliage& foliage) noexcept {
    using Out = Result<uint32>;
    for (usize slot = 0; slot < foliage.meshes.Size(); ++slot) {
        if (foliage.meshes[slot] == mesh) {
            return Out::Success(static_cast<uint32>(slot));
        }
    }

    SoftObjectRef<StaticMesh> copy(foliage.meshes.GetAllocator());
    auto done = copy.TryAssign(mesh);
    if (done) {
        done = foliage.meshes.TryPushBack(Move(copy));
    }

    return done ? Out::Success(static_cast<uint32>(foliage.meshes.Size() - 1))
                : Out::Failure(done.Error());
}

// 고른 잎을 foliage에 더한다.
Result<void> AddLeaves(const PlantPalette& palette, Span<const PlantSite> sites,
                       Span<const uint32> picked, PlantFoliage& foliage) noexcept {
    Array<uint32> slots(foliage.leaves.GetAllocator());
    if (auto sized = slots.TryResize(palette.entries.Size()); !sized) {
        return sized;
    }

    for (uint32& slot : slots) {
        slot = NoLeaf;
    }

    for (usize at = 0; at < sites.Size(); ++at) {
        if (picked[at] == NoLeaf) {
            continue;
        }

        if (foliage.leaves.Size() >= PlantFoliage::MaxLeaves) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        uint32& slot = slots[picked[at]];
        if (slot == NoLeaf) {
            auto found = SlotOfLeafMesh(palette.entries[picked[at]].mesh, foliage);
            if (!found) {
                return Result<void>::Failure(found.Error());
            }

            slot = found.Value();
        }

        const PlantSite& site = sites[at];
        PlantLeaf leaf;
        leaf.position = site.position;
        leaf.rotation = RotationOfSite(site);
        leaf.scale = site.scale;
        leaf.mesh = slot;
        leaf.branch = site.branch;
        leaf.segment = site.segment;
        leaf.fraction = site.fraction;
        leaf.lengthFromRoot = site.lengthFromRoot;
        if (auto added = foliage.leaves.TryPushBack(leaf); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> PlacePlantFoliage(const PlantFoliageDistributorSettings& settings,
                               const PlantPalette& palette, const PlantSiteSource& source,
                               WorkerScheduler* scheduler, PlantFoliage& foliage,
                               const CancelToken& cancel) noexcept {
    if (auto valid = PlantFoliageDistributorSettings::Validate(settings); !valid) {
        return valid;
    }

    if (!palette.HasMesh()) {
        return Result<void>::Success();
    }

    Allocator& allocator = foliage.leaves.GetAllocator();
    Array<PlantSite> sites(allocator);
    if (auto found = FindPlantSites(settings.distribution, source, settings.trunkOffset,
                                    PlantFoliage::MaxLeaves, scheduler, sites, cancel);
        !found) {
        return found;
    }

    LeafMask mask(foliage, settings.maskDistance, allocator);
    const bool hasMask = settings.maskDistance > 0.0f && !foliage.leaves.IsEmpty();
    if (hasMask) {
        if (auto built = mask.Build(); !built) {
            return built;
        }
    }

    Array<uint32> picked(allocator);
    if (auto chosen =
            PickEntries(settings, palette, source.skeleton, sites.View(), hasMask ? &mask : nullptr,
                        {allocator, scheduler, cancel}, picked);
        !chosen) {
        return chosen;
    }

    PlantFoliage added(allocator);
    auto done = added.CopyFrom(foliage);
    if (done) {
        done = AddLeaves(palette, sites.View(), picked.View(), added);
    }

    if (done) {
        foliage = Move(added);
    }

    return done;
}

} // namespace rocks::plant
