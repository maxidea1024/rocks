#include <Renderer/InstanceLodSelection.h>

#include <Core/Algorithms.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/RenderScene.h>
#include <Task/ParallelFor.h>

namespace rocks::render {

namespace instance_lod_selection_file {

// ParallelFor batch 하나의 최소 chunk 수와, 자리마다 고르는 chunk의 최소 수다.
constexpr usize MinBatchChunks = 512;
constexpr usize MinBatchMixedChunks = 32;

// 자리마다 고를 chunk라는 잠정 표시다. 번호는 모두 판정한 뒤에 준다.
constexpr uint32 PendingMixed = NumericLimits<uint32>::Max();

// 판정할 묶음 하나다.
struct GroupWork {
    const RenderInstanceGroup* group = nullptr;
    // 묶음의 world 원점(cm)이다.
    Vec3d origin{};
    // 카메라마다의 식이 시작하는 자리다.
    usize firstRule = 0;
    // 묶음 전체가 쓰는 순번이다. 인스턴스마다 고르면 뜻이 없다.
    uint32 whole = 0;
    bool perInstance = false;
};

// 자리마다 고를 chunk 하나다.
struct MixedWork {
    uint32 group = 0;
    uint32 chunk = 0;
};

struct DistanceRange {
    double nearest = 0.0;
    double farthest = 0.0;
};

// 점에서 상자까지 가장 가까운 거리와 가장 먼 거리의 제곱이다.
DistanceRange DistancesSquared(const Vec3d& low, const Vec3d& high) noexcept {
    DistanceRange range;
    const double minimum[] = {low.x, low.y, low.z};
    const double maximum[] = {high.x, high.y, high.z};
    for (usize axis = 0; axis < 3; ++axis) {
        const double closest = math::Max(math::Max(minimum[axis], -maximum[axis]), 0.0);
        const double furthest = math::Max(math::Abs(minimum[axis]), math::Abs(maximum[axis]));
        range.nearest += closest * closest;
        range.farthest += furthest * furthest;
    }

    return range;
}

Vec3d ToLodDouble(const Vec3& value) noexcept {
    return Vec3d(static_cast<double>(value.x), static_cast<double>(value.y),
                 static_cast<double>(value.z));
}

} // namespace instance_lod_selection_file

using namespace instance_lod_selection_file;

InstanceLodSelection::InstanceLodSelection(Allocator& allocator) noexcept
    : groups_(allocator), previous_(allocator), chunks_(allocator), mixed_(allocator) {
}

void InstanceLodSelection::Clear() noexcept {
    groups_.Clear();
    chunks_.Clear();
    mixed_.Clear();
}

const InstanceGroupLods* InstanceLodSelection::Find(uint32 row) const noexcept {
    const usize at = algo::LowerBound(
        groups_.View(), row,
        [](const InstanceGroupLods& group, uint32 wanted) noexcept { return group.row < wanted; });
    return at < groups_.Size() && groups_[at].row == row ? &groups_[at] : nullptr;
}

uint32 InstanceLodSelection::OrderOf(const InstanceGroupLods& group, uint32 slot) const noexcept {
    const uint32 value = chunks_[group.firstChunk + slot / InstanceChunkSlots];
    if (value < FirstMixed) {
        return value;
    }

    const uint64* const slots = mixed_[value - FirstMixed].slots;
    const uint32 bit = slot % InstanceChunkSlots;
    uint32 order = 0;
    while (order + 1 < RenderMaxInstanceLods && (slots[order] >> bit & 1) == 0) {
        ++order;
    }

    return order;
}

Result<void> InstanceLodSelection::Select(const RenderScene& scene,
                                          Span<const InstanceLodCamera> cameras, uint64 cameraKey,
                                          uint64 frame, WorkerScheduler& scheduler,
                                          Allocator& scratch) noexcept {
    previous_.Clear();
    const bool sameCameras = cameraKey == cameraKey_;
    // 견줄 값을 옮기지 못하면 모두 방금 바뀐 것으로 남는다.
    Result<void> kept = previous_.TryAppend(groups_.View());
    cameraKey_ = cameraKey;
    frame_ = frame;
    Clear();
    if (!kept) {
        return kept;
    }

    if (cameras.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<GroupWork> work(scratch);
    Array<InstanceLodRule> rules(scratch);
    usize chunkCount = 0;
    const auto collect = [&]() noexcept -> Result<void> {
        for (uint32 row = 0; row < scene.RowCount(); ++row) {
            if (!scene.IsRowAlive(row) || !scene.SelectsInstanceLods(row)) {
                continue;
            }

            GroupWork entry;
            entry.group = scene.InstanceGroup(row);
            entry.origin = scene.LocalToWorld(row).GetTranslation();
            entry.firstRule = rules.Size();
            const RenderInstanceGroupValues& values = entry.group->Values();
            entry.perInstance = values.lodSelection == RenderInstanceLodSelection::Instance;
            const BoxSphereBounds<double>& bounds = scene.MeshBounds(row);
            entry.whole = NumericLimits<uint32>::Max();
            for (const InstanceLodCamera& camera : cameras) {
                const InstanceLodRule rule(camera, scene.InstanceLods().Lods(row),
                                           values.lodScreenScale);
                entry.whole = math::Min(
                    entry.whole, rule.Choose(bounds.sphereRadius,
                                             (bounds.origin - camera.location).LengthSquared()));
                if (auto pushed = rules.TryPushBack(rule); !pushed) {
                    return pushed;
                }
            }

            InstanceGroupLods result;
            result.row = row;
            result.firstChunk = static_cast<uint32>(chunkCount);
            result.changedFrame = frame;
            chunkCount += entry.group->ChunkCount();
            if (auto pushed = work.TryPushBack(entry); !pushed) {
                return pushed;
            }

            if (auto pushed = groups_.TryPushBack(result); !pushed) {
                return pushed;
            }
        }

        return chunks_.TryResize(chunkCount);
    };
    if (auto collected = collect(); !collected) {
        Clear();
        return collected;
    }

    if (groups_.IsEmpty()) {
        return Result<void>::Success();
    }

    // 카메라 상대 구 하나의 답이다. 카메라 가운데 가장 자세한 것이다.
    const auto choose = [&](const GroupWork& entry, const auto& distanceSquared,
                            double radius) noexcept {
        uint32 order = NumericLimits<uint32>::Max();
        for (usize index = 0; index < cameras.Size() && order != 0; ++index) {
            order = math::Min(order, rules[entry.firstRule + index].Choose(
                                         radius, distanceSquared(cameras[index].location)));
        }

        return order;
    };
    const auto chooseChunk = [&](const GroupWork& entry, uint32 chunk) noexcept -> uint32 {
        if (!entry.perInstance || entry.group->OccupiedMask(chunk) == 0) {
            return entry.perInstance ? 0u : entry.whole;
        }

        const InstanceChunk& box = entry.group->Chunk(chunk);
        const auto rangeFrom = [&](const Vec3d& camera) noexcept {
            const Vec3d offset = entry.origin - camera;
            return DistancesSquared(ToLodDouble(box.relativeMin) + offset,
                                    ToLodDouble(box.relativeMax) + offset);
        };
        const uint32 finest = choose(
            entry, [&](const Vec3d& camera) noexcept { return rangeFrom(camera).nearest; },
            static_cast<double>(box.largestRadius));
        const uint32 coarsest = choose(
            entry, [&](const Vec3d& camera) noexcept { return rangeFrom(camera).farthest; },
            static_cast<double>(box.smallestRadius));
        return finest == coarsest ? finest : PendingMixed;
    };
    ParallelForOptions options;
    options.minBatchSize = MinBatchChunks;
    auto done = ParallelFor(
        scheduler, scratch, chunkCount,
        [&](usize begin, usize end) noexcept {
            // begin을 담은 묶음부터 본다(빈 묶음은 다음 것과 첫 자리가 같다).
            usize at = algo::UpperBound(groups_.View(), begin,
                                        [](usize wanted, const InstanceGroupLods& group) noexcept {
                                            return wanted < group.firstChunk;
                                        }) -
                       1;
            for (usize cell = begin; cell < end; ++cell) {
                while (cell - groups_[at].firstChunk >= work[at].group->ChunkCount()) {
                    ++at;
                }

                chunks_[cell] =
                    chooseChunk(work[at], static_cast<uint32>(cell - groups_[at].firstChunk));
            }
        },
        options);
    if (!done) {
        Clear();
        return done;
    }

    Array<MixedWork> mixedWork(scratch);
    for (uint32 at = 0; at < groups_.Size(); ++at) {
        for (uint32 chunk = 0; chunk < work[at].group->ChunkCount(); ++chunk) {
            uint32& value = chunks_[groups_[at].firstChunk + chunk];
            if (value != PendingMixed) {
                continue;
            }

            value = FirstMixed + static_cast<uint32>(mixedWork.Size());
            if (auto pushed = mixedWork.TryPushBack(MixedWork{at, chunk}); !pushed) {
                Clear();
                return pushed;
            }
        }
    }

    done = mixed_.TryResize(mixedWork.Size());
    if (done && !mixedWork.IsEmpty()) {
        options.minBatchSize = MinBatchMixedChunks;
        done = ParallelFor(
            scheduler, scratch, mixedWork.Size(),
            [&](usize begin, usize end) noexcept {
                for (usize index = begin; index < end; ++index) {
                    const GroupWork& entry = work[mixedWork[index].group];
                    const uint32 chunk = mixedWork[index].chunk;
                    MixedChunk out;
                    for (uint64 left = entry.group->OccupiedMask(chunk); left != 0;
                         left &= left - 1) {
                        const uint32 bit =
                            static_cast<uint32>(platform::PlatformMath::CountTrailingZeros64(left));
                        const Vec4& sphere = entry.group->Sphere(chunk * InstanceChunkSlots + bit);
                        const Vec3d center =
                            entry.origin + ToLodDouble(Vec3(sphere.x, sphere.y, sphere.z));
                        const uint32 order = choose(
                            entry,
                            [&](const Vec3d& camera) noexcept {
                                return (center - camera).LengthSquared();
                            },
                            static_cast<double>(sphere.w));
                        out.slots[order] |= uint64{1} << bit;
                    }

                    mixed_[index] = out;
                }
            },
            options);
    }

    if (!done) {
        Clear();
        return done;
    }

    for (usize at = 0; at < groups_.Size(); ++at) {
        InstanceGroupLods& result = groups_[at];
        for (uint32 chunk = 0; chunk < work[at].group->ChunkCount(); ++chunk) {
            if (work[at].group->OccupiedMask(chunk) == 0) {
                continue;
            }

            const uint32 value = chunks_[result.firstChunk + chunk];
            result.hash = HashCombine(result.hash, chunk);
            if (value < FirstMixed) {
                result.lodMask |= 1u << value;
                result.hash = HashCombine(result.hash, value);
                continue;
            }

            for (uint32 order = 0; order < RenderMaxInstanceLods; ++order) {
                const uint64 slots = mixed_[value - FirstMixed].slots[order];
                if (slots != 0) {
                    result.lodMask |= 1u << order;
                    result.hash = HashCombine(HashCombine(result.hash, order), slots);
                }
            }
        }
    }

    CompareWithPrevious(sameCameras);
    return Result<void>::Success();
}

void InstanceLodSelection::CompareWithPrevious(bool sameCameras) noexcept {
    usize before = 0;
    for (InstanceGroupLods& group : groups_) {
        while (before < previous_.Size() && previous_[before].row < group.row) {
            ++before;
        }

        if (sameCameras && before < previous_.Size() && previous_[before].row == group.row &&
            previous_[before].hash == group.hash) {
            group.changedFrame = previous_[before].changedFrame;
        }
    }
}

} // namespace rocks::render
