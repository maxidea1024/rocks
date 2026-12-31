#include "ReadVolumeFile.h"

#include "../IgnisAllocator.h"

#include <Core/FileRead.h>
#include <IgnisCore/Volume/BakeVolumeTree.h>
#include <Platform/File.h>

namespace rocks::bake_publish {

namespace ReadVolumeFile_cpp {

// 메모리 상한은 단계 0의 벽돌만 거둔다. 단계 1과 2는 색인이 허락하는 만큼 있을 수 있다.
uint32 MaximumBricks(const BakeScene& scene) noexcept {
    int64 coarse = 0;
    for (uint32 step = 1; step < ignis::BakeVolumeStepCount; ++step) {
        const int64 cells = ignis::BakeVolumeBrickCells(step);
        coarse += ignis::BakeVolumeMaxIndexCells / (cells * cells * cells);
    }

    return ignis::BakeVolumeBrickLimit(scene) + static_cast<uint32>(coarse);
}

} // namespace ReadVolumeFile_cpp

Result<ignis::BakedVolumeFile>
ReadVolumeFile(const BakeScene& scene, const ContentHash& sceneRevision, StringView path) noexcept {
    using Read = Result<ignis::BakedVolumeFile>;
    const auto fail = [](ErrorCode error) noexcept {
        return Read::Failure(error == ErrorCode::OutOfMemory ? ErrorCode::OutOfMemory
                                                             : ErrorCode::CorruptData);
    };
    Allocator& allocator = detail::IgnisAllocator();
    const uint32 maxBricks = ReadVolumeFile_cpp::MaximumBricks(scene);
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

    if (file.Value().baked.key.sceneRevision != sceneRevision) {
        return fail(ErrorCode::CorruptData);
    }

    return file;
}

} // namespace rocks::bake_publish
