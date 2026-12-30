#include "../IgnisAllocator.h"
#include "FindPublishLevel.h"

#include <Core/Diagnostics/Log.h>
#include <Core/FileRead.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Ignis/BakeExtractResult.h>
#include <Ignis/BakeWorkerRunResult.h>
#include <Ignis/BakedLightmapBuilder.h>
#include <IgnisCore/Atlas/PackLightmapAtlases.h>
#include <IgnisCore/Lightmap/BakePostProcessVersion.h>
#include <IgnisCore/Lightmap/BakedAllocationFile.h>
#include <IgnisCore/Lightmap/LightmapTexelMarkFile.h>
#include <IgnisCore/Worker/BakeWorkerFiles.h>
#include <Platform/File.h>
#include <Platform/Memory.h>
#include <Progress/ProgressBindingSuspend.h>
#include <Task/ParallelFor.h>

namespace rocks {

namespace BakedLightmapBuilder_cpp {

namespace {

constexpr LogCategory LogIgnisLightmap{"Ignis"};

} // namespace

} // namespace BakedLightmapBuilder_cpp

struct BakedLightmapBuilder::AtlasTask {
    AtlasTask(const ignis::LightmapAtlasSize& size, Allocator& allocator) noexcept
        : builder(size, allocator), texelMarks(allocator) {
    }

    ignis::LightmapAtlasBuilder builder;
    // BakedLightmapImages::texelMarks다.
    Array<uint8> texelMarks;
    // 상태를 읽지 못한 할당 수다.
    uint32 unknownMarkCount = 0;
    // 결과와 맞지 않는 할당이다.
    uint32 brokenAllocation = ignis::BakeNoIndex;
};

BakedLightmapBuilder::BakedLightmapBuilder() noexcept
    : atlases_(detail::IgnisAllocator()), placements_(detail::IgnisAllocator()),
      entries_(detail::IgnisAllocator()), grouped_(detail::IgnisAllocator()),
      groupStarts_(detail::IgnisAllocator()), diagnostics_(detail::IgnisAllocator()) {
}

Result<void> BakedLightmapBuilder::Prepare(const BakedLightmapBuildDesc& desc) noexcept {
    if (desc.extracted == nullptr || desc.run == nullptr || desc.outDirectory.IsEmpty() ||
        desc.extracted->status != BakeExtractStatus::Ok ||
        desc.run->status != BakeWorkerRunStatus::Ok ||
        desc.run->file.allocations.Size() != desc.extracted->scene.allocations.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    desc_ = desc;
    Allocator& allocator = detail::IgnisAllocator();
    Array<ignis::LightmapAtlasRequest> requests(allocator);
    if (const ErrorCode error = ListRequests(requests); error != ErrorCode::None) {
        return Result<void>::Failure(error);
    }

    ignis::LightmapAtlasLayout layout(allocator);
    const auto maxWidth =
        static_cast<uint32>(desc.extracted->scene.settings.packedLightAndShadowMapTextureSize);
    ErrorCode error = ignis::PackLightmapAtlases(requests.View(), maxWidth, layout);
    if (error == ErrorCode::None) {
        error = FillAtlases(layout);
    }

    if (error == ErrorCode::None) {
        placements_ = Move(layout.placements);
        error = GroupAllocations();
    }

    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

ErrorCode
BakedLightmapBuilder::ListRequests(Array<ignis::LightmapAtlasRequest>& requests) noexcept {
    const BakeScene& scene = desc_.extracted->scene;
    const Array<uint32>& groups = desc_.extracted->allocationGroups;
    const usize count = scene.allocations.Size();
    if (!groups.IsEmpty() && groups.Size() != count) {
        return ErrorCode::InvalidArgument;
    }

    if (!requests.TryReserve(count) || !entries_.TryReserve(count)) {
        return ErrorCode::OutOfMemory;
    }

    for (uint32 index = 0; index < count; ++index) {
        BakedLightmapEntry entry;
        entry.level = bake_publish::FindPublishLevel(
            *desc_.extracted, desc_.extracted->instanceLevels[scene.allocations[index].instance]);
        entry.layers = desc_.run->file.allocations[index].layers;
        if (entry.level == ignis::BakeNoIndex) {
            return ErrorCode::InvalidArgument;
        }

        const uint32 side = scene.allocations[index].resolution;
        const uint32 group = groups.IsEmpty() ? 0u : groups[index];
        const ignis::LightmapAtlasRequest request{side, side, entry.layers, entry.level, group};
        if (!requests.TryPushBack(request) || !entries_.TryPushBack(Move(entry))) {
            return ErrorCode::OutOfMemory;
        }
    }

    return ErrorCode::None;
}

ErrorCode BakedLightmapBuilder::FillAtlases(const ignis::LightmapAtlasLayout& layout) noexcept {
    Array<uint32> countInLevel(detail::IgnisAllocator());
    if (!countInLevel.TryResize(desc_.extracted->publishLevels.Size()) ||
        !atlases_.TryReserve(layout.atlases.Size())) {
        return ErrorCode::OutOfMemory;
    }

    for (const ignis::LightmapAtlasSize& size : layout.atlases) {
        const BakedLightmapAtlas atlas{size.level, countInLevel[size.level]++, size};
        if (!atlases_.TryPushBack(atlas)) {
            return ErrorCode::OutOfMemory;
        }
    }

    const Array<BakeAllocation>& allocations = desc_.extracted->scene.allocations;
    for (usize index = 0; index < entries_.Size(); ++index) {
        const ignis::LightmapAtlasPlacement& placement = layout.placements[index];
        entries_[index].atlas = placement.atlas;
        if (placement.atlas != ignis::BakeNoIndex) {
            const uint32 side = allocations[index].resolution;
            entries_[index].coordinateScaleBias = ignis::LightmapCoordinateScaleBias(
                side, side, placement, layout.atlases[placement.atlas]);
        }
    }

    return ErrorCode::None;
}

ErrorCode BakedLightmapBuilder::GroupAllocations() noexcept {
    const usize atlasCount = atlases_.Size();
    const auto groupOf = [&](usize allocation) noexcept -> usize {
        return math::Min<usize>(entries_[allocation].atlas, atlasCount);
    };
    // 묶음 수에 하나를 더한 자리마다 앞 묶음들의 할당 수를 쌓는다.
    constexpr usize UnplacedGroup = 1;
    if (!grouped_.TryResize(entries_.Size()) ||
        !groupStarts_.TryResize(atlasCount + UnplacedGroup + 1)) {
        return ErrorCode::OutOfMemory;
    }

    for (usize allocation = 0; allocation < entries_.Size(); ++allocation) {
        ++groupStarts_[groupOf(allocation) + 1];
    }

    for (usize group = 1; group < groupStarts_.Size(); ++group) {
        groupStarts_[group] += groupStarts_[group - 1];
    }

    Array<uint32> next(detail::IgnisAllocator());
    if (!next.TryAppend(groupStarts_.View())) {
        return ErrorCode::OutOfMemory;
    }

    for (usize allocation = 0; allocation < entries_.Size(); ++allocation) {
        grouped_[next[groupOf(allocation)]++] = static_cast<uint32>(allocation);
    }

    // 모두 atlas에 있으면 마지막 묶음은 할 일이 없다.
    if (groupStarts_[atlasCount] == groupStarts_[atlasCount + 1]) {
        (void)groupStarts_.TryPopBack();
    }

    return ErrorCode::None;
}

uint32 BakedLightmapBuilder::NextGroupCount() const noexcept {
    const uint32 groupCount = static_cast<uint32>(groupStarts_.Size()) - 1;
    const uint32 maxCount = math::Min(groupCount - nextGroup_, MaxAtlasesPerStep);
    uint64 texels = 0;
    uint32 count = 0;
    while (count < maxCount) {
        const uint32 group = nextGroup_ + count;
        if (group < atlases_.Size()) {
            const ignis::LightmapAtlasSize& size = atlases_[group].size;
            texels += static_cast<uint64>(size.width) * size.height;
        }

        if (count > 0 && texels > desc_.maxTexelsPerStep) {
            break;
        }

        ++count;
    }

    return count;
}

Result<void> BakedLightmapBuilder::BuildNext(Array<BakedLightmapImages>& out) noexcept {
    out.Clear();
    if (IsDone()) {
        return Result<void>::Success();
    }

    Allocator& allocator = detail::IgnisAllocator();
    const uint32 first = nextGroup_;
    const uint32 count = NextGroupCount();
    Array<AtlasTask> tasks(allocator);
    if (!tasks.TryReserve(count) || !out.TryReserve(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 group = first; group < first + count; ++group) {
        const ignis::LightmapAtlasSize size =
            group < atlases_.Size() ? atlases_[group].size : ignis::LightmapAtlasSize{};
        if (!tasks.TryEmplaceBack(size, allocator)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    const auto body = [&](usize begin, usize end) noexcept -> ErrorCode {
        for (usize index = begin; index < end; ++index) {
            const ErrorCode error = BuildGroup(first + static_cast<uint32>(index), tasks[index]);
            if (error != ErrorCode::None) {
                return error;
            }
        }

        return ErrorCode::None;
    };
    ErrorCode error = ErrorCode::None;
    if (desc_.scheduler != nullptr) {
        ParallelForOptions options;
        options.maxHelpers = MaxAtlasesPerStep - 1;
        const ProgressBindingSuspend suspend;
        const auto done = ParallelFor(*desc_.scheduler, allocator, count, body, options);
        error = done ? ErrorCode::None : done.Error();
    } else {
        error = body(0, count);
    }

    if (error == ErrorCode::CorruptData) {
        const ErrorCode added = AddDiagnostics(tasks.View());
        error = added == ErrorCode::None ? error : added;
    }

    if (error != ErrorCode::None) {
        return Result<void>::Failure(error);
    }

    for (uint32 index = 0; index < count; ++index) {
        const uint32 atlas = first + index;
        unknownMarkCount_ += tasks[index].unknownMarkCount;
        if (atlas < atlases_.Size() &&
            !out.TryPushBack(BakedLightmapImages{atlas, Move(tasks[index].builder.Images()),
                                                 Move(tasks[index].texelMarks)})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    nextGroup_ += count;
    if (IsDone() && unknownMarkCount_ != 0) {
        Log::Warning(BakedLightmapBuilder_cpp::LogIgnisLightmap,
                     "Lightmap texel states of {Count} baked objects are missing or damaged; the "
                     "Lightmap Texel State view shows them as unknown",
                     unknownMarkCount_);
    }

    return Result<void>::Success();
}

ErrorCode BakedLightmapBuilder::BuildGroup(uint32 group, AtlasTask& task) noexcept {
    const bool hasImages = group < atlases_.Size();
    if (hasImages) {
        if (const ErrorCode error = task.builder.Prepare(); error != ErrorCode::None) {
            return error;
        }

        // 0은 할당 밖이다.
        const ignis::LightmapAtlasSize& size = atlases_[group].size;
        if (!task.texelMarks.TryResize(usize{size.width} * size.height)) {
            return ErrorCode::OutOfMemory;
        }
    }

    Array<uint8> bytes(detail::IgnisAllocator());
    for (uint32 at = groupStarts_[group]; at < groupStarts_[group + 1]; ++at) {
        if (desc_.cancel.IsCancellationRequested()) {
            return ErrorCode::Cancelled;
        }

        if (const ErrorCode error = ReadAllocation(grouped_[at], bytes, task);
            error != ErrorCode::None) {
            return error;
        }
    }

    return hasImages ? task.builder.Finish() : ErrorCode::None;
}

ErrorCode BakedLightmapBuilder::ReadAllocation(uint32 allocation, Array<uint8>& bytes,
                                               AtlasTask& task) noexcept {
    Allocator& allocator = detail::IgnisAllocator();
    const BakeScene& scene = desc_.extracted->scene;
    const uint32 side = scene.allocations[allocation].resolution;
    const auto lightCount = static_cast<uint32>(scene.lights.Size());
    const auto breakWith = [&](ErrorCode error) noexcept {
        if (error == ErrorCode::OutOfMemory) {
            return error;
        }

        task.brokenAllocation = allocation;
        return ErrorCode::CorruptData;
    };
    auto name = ignis::BakeAllocationFileName(allocation, allocator);
    if (!name) {
        return name.Error();
    }

    auto path = TryFormat(allocator, "{}/{}/{}", desc_.outDirectory,
                          ignis::BakeAllocationFolderName, name.Value().View());
    if (!path) {
        return path.Error();
    }

    bool isFound = false;
    if (auto read = ReadWholeFile(platform::PhysicalFileSystem(), path.Value().View(),
                                  ignis::MaxBakedAllocationFileBytes(side, side, lightCount), bytes,
                                  isFound);
        !read || !isFound) {
        return breakWith(read ? ErrorCode::NotFound : read.Error());
    }

    auto file = ignis::ReadBakedAllocationFile(bytes.View(), lightCount, allocator);
    if (!file) {
        return breakWith(file.Error());
    }

    // denoiser와 단위의 해시는 worker가 끝날 때 결과 checksum으로 확인했다.
    ignis::BakedAllocation& baked = file.Value().baked;
    BakedLightmapEntry& entry = entries_[allocation];
    if (!(baked.key.sceneRevision == desc_.run->file.sceneRevision) ||
        baked.key.postProcessVersion != ignis::BakePostProcessVersion ||
        baked.key.allocation != allocation || baked.key.width != side || baked.key.height != side ||
        baked.layers != entry.layers) {
        return breakWith(ErrorCode::CorruptData);
    }

    if (entry.atlas != ignis::BakeNoIndex) {
        if (const ErrorCode error = task.builder.Add(baked, placements_[allocation]);
            error != ErrorCode::None) {
            return error;
        }

        if (const ErrorCode error = ReadTexelMarks(allocation, file.Value().hash, bytes, task);
            error != ErrorCode::None) {
            return error;
        }
    }

    entry.quantization = baked.quantization;
    entry.invUniformPenumbraSize = baked.invUniformPenumbraSize;
    entry.relevantStaticLights = Move(baked.relevantStaticLights);
    entry.irrelevantLights = Move(baked.irrelevantLights);
    return ErrorCode::None;
}

ErrorCode BakedLightmapBuilder::ReadTexelMarks(uint32 allocation, const ContentHash& hash,
                                               Array<uint8>& bytes, AtlasTask& task) noexcept {
    static_assert(static_cast<uint8>(ignis::LightmapTexelMark::Outside) == 0);
    Allocator& allocator = detail::IgnisAllocator();
    const uint32 side = desc_.extracted->scene.allocations[allocation].resolution;
    auto name = ignis::BakeTexelMarkFileName(allocation, allocator);
    if (!name) {
        return name.Error();
    }

    auto path = TryFormat(allocator, "{}/{}/{}", desc_.outDirectory,
                          ignis::BakeAllocationFolderName, name.Value().View());
    if (!path) {
        return path.Error();
    }

    bool isFound = false;
    Array<uint8> marks(allocator);
    auto read = ReadWholeFile(platform::PhysicalFileSystem(), path.Value().View(),
                              ignis::MaxLightmapTexelMarkFileBytes(side, side), bytes, isFound);
    if (read && isFound) {
        read = ignis::ReadLightmapTexelMarkFile(bytes.View(), {hash, side, side}, marks);
    }

    if (!read && read.Error() == ErrorCode::OutOfMemory) {
        return read.Error();
    }

    const ignis::LightmapAtlasPlacement& placement = placements_[allocation];
    const uint32 width = atlases_[placement.atlas].size.width;
    const bool isKnown = read && isFound;
    for (uint32 row = 0; row < side; ++row) {
        uint8* target = &task.texelMarks[usize{placement.y + row} * width + placement.x];
        if (isKnown) {
            platform::MemoryCopy(target, &marks[usize{row} * side], side);
        } else {
            platform::MemorySet(target, static_cast<uint8>(ignis::LightmapTexelMark::Unknown),
                                side);
        }
    }

    task.unknownMarkCount += isKnown ? 0 : 1;
    return ErrorCode::None;
}

ErrorCode BakedLightmapBuilder::AddDiagnostics(Span<const AtlasTask> tasks) noexcept {
    // 앞 묶음의 것 하나만 낸다. 뒤 묶음을 확인했는지는 스레드가 돈 순서에 달렸다.
    for (const AtlasTask& task : tasks) {
        if (task.brokenAllocation == ignis::BakeNoIndex) {
            continue;
        }

        ignis::BakeRunDiagnostic diagnostic;
        diagnostic.code = IgnisDiagnosticCode::ResultChecksumMismatch;
        diagnostic.severity = IgnisDiagnosticSeverity::Error;
        diagnostic.allocation = task.brokenAllocation;
        return diagnostics_.TryPushBack(diagnostic) ? ErrorCode::None : ErrorCode::OutOfMemory;
    }

    return ErrorCode::None;
}

} // namespace rocks
