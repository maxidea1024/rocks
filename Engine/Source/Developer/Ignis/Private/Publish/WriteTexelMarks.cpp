#include "WriteTexelMarks.h"

#include "../IgnisAllocator.h"
#include "../LevelBakeDirectory.h"

#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/AtomicFileWrite.h>
#include <Ignis/BakeExtractResult.h>
#include <IgnisCore/Backend/BakeResultFile.h>
#include <IgnisCore/Lightmap/LightmapTexelMarkSetFile.h>
#include <Platform/File.h>

namespace rocks::bake_publish {

namespace WriteTexelMarks_cpp {

namespace {

// 앞의 것과 키·LOD가 같으면 참이다. ISM의 인스턴스들은 키가 같다.
bool IsSameObject(const ignis::LightmapTexelMarkObject& left,
                  const ignis::LightmapTexelMarkObject& right) noexcept {
    return left.key == right.key && left.lod == right.lod;
}

// 인스턴스가 아주 많은 ISM에서도 가장 많은 상태가 뒤바뀌지 않게 넘치면 최대에서 멈춘다.
void AddTexels(uint32& total, uint32 more) noexcept {
    constexpr uint32 Largest = NumericLimits<uint32>::Max();
    total = more > Largest - total ? Largest : total + more;
}

// 키·LOD 순으로 정렬하고 같은 물체를 하나로 더한다.
Result<void> MergeObjects(Array<ignis::LightmapTexelMarkObject>& all,
                          Array<ignis::LightmapTexelMarkObject>& out) noexcept {
    algo::Sort(all.View(), [](const ignis::LightmapTexelMarkObject& left,
                              const ignis::LightmapTexelMarkObject& right) noexcept {
        return left.key == right.key ? left.lod < right.lod : LightBakeKeyLess(left.key, right.key);
    });
    for (const ignis::LightmapTexelMarkObject& object : all) {
        if (out.IsEmpty() || !IsSameObject(out[out.Size() - 1], object)) {
            if (auto pushed = out.TryPushBack(object); !pushed) {
                return pushed;
            }

            continue;
        }

        ignis::LightmapTexelMarkObject& merged = out[out.Size() - 1];
        AddTexels(merged.emptyTexels, object.emptyTexels);
        AddTexels(merged.validTexels, object.validTexels);
        AddTexels(merged.invalidTexels, object.invalidTexels);
    }

    return Result<void>::Success();
}

// 구웠지만 atlas에 자리가 없는 할당을 모은다.
Result<void> ListObjects(const BakePublishDesc& desc, uint32 level,
                         Array<ignis::LightmapTexelMarkObject>& out) noexcept {
    const BakeScene& scene = desc.extracted->scene;
    const Array<ignis::BakeAllocationResult>& results = desc.result->allocations;
    if (results.Size() != scene.allocations.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<ignis::LightmapTexelMarkObject> all(out.GetAllocator());
    for (const BakeInstance& instance : scene.instances) {
        if (instance.allocation == BakeNoAllocation) {
            continue;
        }

        const BakedLightmapEntry& entry = desc.entries[instance.allocation];
        if (entry.level != level || entry.atlas != ignis::BakeNoIndex) {
            continue;
        }

        const uint32 side = scene.allocations[instance.allocation].resolution;
        const ignis::BakeAllocationResult& result = results[instance.allocation];
        if (result.coveredTexels > uint64{side} * side ||
            result.invalidTexels > result.coveredTexels) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        ignis::LightmapTexelMarkObject object;
        object.key = instance.key;
        object.lod = instance.lod;
        object.emptyTexels = side * side - result.coveredTexels;
        object.validTexels = result.coveredTexels - result.invalidTexels;
        object.invalidTexels = result.invalidTexels;
        if (auto pushed = all.TryPushBack(object); !pushed) {
            return pushed;
        }
    }

    return MergeObjects(all, out);
}

} // namespace

} // namespace WriteTexelMarks_cpp

Result<void> WriteTexelMarks(const BakePublishDesc& desc, uint32 level, const Guid& publishId,
                             Array<ignis::LightmapTexelMarkAtlas>&& atlases) noexcept {
    using namespace WriteTexelMarks_cpp;
    Allocator& allocator = detail::IgnisAllocator();
    ignis::LightmapTexelMarkSet set(allocator);
    set.publishId = publishId;
    set.atlases = Move(atlases);
    if (auto listed = ListObjects(desc, level, set.objects); !listed) {
        return listed;
    }

    Array<uint8> bytes(allocator);
    if (auto packed = ignis::WriteLightmapTexelMarkSetFile(set, bytes); !packed) {
        return packed;
    }

    auto directory = detail::LevelBakeDirectory(desc.intermediateDirectory,
                                                desc.extracted->publishLevels[level]);
    if (!directory) {
        return Result<void>::Failure(directory.Error());
    }

    auto written =
        WriteFileAtomically(platform::PhysicalFileSystem(), allocator, directory.Value().View(),
                            ignis::LightmapTexelMarkSetFileName, bytes.View());
    return written ? Result<void>::Success() : Result<void>::Failure(written.Error());
}

} // namespace rocks::bake_publish
