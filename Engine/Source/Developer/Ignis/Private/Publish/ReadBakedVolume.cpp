#include "../IgnisAllocator.h"
#include "../Lightmap/SplitBakedVolume.h"

#include <Core/FileRead.h>
#include <Core/Text/StringBuilder.h>
#include <Ignis/BakeExtractResult.h>
#include <Ignis/ReadBakedVolume.h>
#include <IgnisCore/Backend/BakeResultFile.h>
#include <IgnisCore/Volume/BakeVolumeTree.h>
#include <IgnisCore/Volume/BakedVolumeFile.h>
#include <IgnisCore/Worker/BakeWorkerFiles.h>
#include <Platform/File.h>

namespace rocks {

namespace ReadBakedVolume_cpp {

namespace {

// 메모리 상한은 단계 0의 벽돌만 거둔다. 단계 1과 2는 색인이 허락하는 만큼 있을 수 있다.
uint32 MaximumBricks(const BakeScene& scene) noexcept {
    int64 coarse = 0;
    for (uint32 step = 1; step < ignis::BakeVolumeStepCount; ++step) {
        const int64 cells = ignis::BakeVolumeBrickCells(step);
        coarse += ignis::BakeVolumeMaxIndexCells / (cells * cells * cells);
    }

    return ignis::BakeVolumeBrickLimit(scene) + static_cast<uint32>(coarse);
}

// 파일의 잘못이면 CorruptData로 모은다.
Result<void> ReadParts(const BakeExtractResult& extracted, const ignis::BakeResultFile& result,
                       StringView path, BakedVolumeParts& out) noexcept {
    Allocator& allocator = detail::IgnisAllocator();
    const auto fail = [](ErrorCode error) noexcept {
        return Result<void>::Failure(error == ErrorCode::OutOfMemory ? ErrorCode::OutOfMemory
                                                                     : ErrorCode::CorruptData);
    };
    const uint32 maxBricks = MaximumBricks(extracted.scene);
    Array<uint8> bytes(allocator);
    bool isFound = false;
    if (auto read = ReadWholeFile(platform::PhysicalFileSystem(), path,
                                  ignis::MaxBakedVolumeFileBytes(maxBricks), bytes, isFound);
        !read || !isFound) {
        return fail(read ? ErrorCode::NotFound : read.Error());
    }

    auto file = ignis::ReadBakedVolumeFile(bytes.View(), maxBricks, allocator);
    if (!file) {
        return fail(file.Error());
    }

    if (file.Value().hash != result.volume.Value() ||
        file.Value().baked.key.sceneRevision != result.sceneRevision) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    return bake_publish::SplitBakedVolume(extracted, file.Value().baked, out);
}

} // namespace

} // namespace ReadBakedVolume_cpp

Result<void> ReadBakedVolume(const BakeExtractResult& extracted,
                             const ignis::BakeResultFile& result, StringView outDirectory,
                             BakedVolumeParts& out,
                             Array<ignis::BakeRunDiagnostic>& diagnostics) noexcept {
    out = BakedVolumeParts();
    if (!result.volume.HasValue()) {
        return Result<void>::Success();
    }

    auto path = TryFormat(detail::IgnisAllocator(), "{}/{}/{}", outDirectory,
                          ignis::BakeAllocationFolderName, ignis::BakeVolumeFileName);
    if (!path) {
        return Result<void>::Failure(path.Error());
    }

    auto read = ReadBakedVolume_cpp::ReadParts(extracted, result, path.Value().View(), out);
    if (read) {
        return read;
    }

    out = BakedVolumeParts();
    if (read.Error() == ErrorCode::CorruptData) {
        ignis::BakeRunDiagnostic diagnostic;
        diagnostic.code = IgnisDiagnosticCode::ResultChecksumMismatch;
        diagnostic.severity = IgnisDiagnosticSeverity::Error;
        if (!diagnostics.TryPushBack(diagnostic)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return read;
}

} // namespace rocks
