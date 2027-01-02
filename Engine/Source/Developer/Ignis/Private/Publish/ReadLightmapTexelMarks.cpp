#include "../IgnisAllocator.h"

#include <Base/NumericLimits.h>
#include <Core/FileRead.h>
#include <Core/Text/StringBuilder.h>
#include <Ignis/ReadLightmapTexelMarks.h>
#include <IgnisCore/Lightmap/LightmapTexelMarkSetFile.h>
#include <LevelAssetsEditor/LevelBakeDirectory.h>
#include <Platform/File.h>

namespace rocks {

namespace ReadLightmapTexelMarks_cpp {

namespace {

// 게시가 이 자료와 함께 쓴 파일인지다. 텍스처는 구울 때마다 새 id를 받는다.
bool IsMadeFor(const ignis::LightmapTexelMarkSet& set,
               const LightmapTexelMarkSource& source) noexcept {
    if (!(set.publishId == source.publishId) || set.atlases.Size() != source.atlases.Size()) {
        return false;
    }

    for (usize index = 0; index < set.atlases.Size(); ++index) {
        if (set.atlases[index].texture != source.atlases[index].hqCoefficients) {
            return false;
        }
    }

    return true;
}

} // namespace

} // namespace ReadLightmapTexelMarks_cpp

Result<ignis::LightmapTexelMarkSet>
ReadLightmapTexelMarks(const LightmapTexelMarkSource& source) noexcept {
    using namespace ReadLightmapTexelMarks_cpp;
    using Outcome = Result<ignis::LightmapTexelMarkSet>;
    Allocator& allocator = detail::IgnisAllocator();
    auto directory = LevelBakeDirectory(source.intermediateDirectory, source.level);
    if (!directory) {
        return Outcome::Failure(directory.Error());
    }

    auto path = TryFormat(allocator, "{}/{}", directory.Value().View(),
                          ignis::LightmapTexelMarkSetFileName);
    if (!path) {
        return Outcome::Failure(path.Error());
    }

    bool isFound = false;
    Array<uint8> bytes(allocator);
    if (auto read = ReadWholeFile(platform::PhysicalFileSystem(), path.Value().View(),
                                  NumericLimits<uint32>::Max(), bytes, isFound);
        !read) {
        return Outcome::Failure(read.Error());
    }

    if (!isFound) {
        return Outcome::Failure(ErrorCode::NotFound);
    }

    auto set = ignis::ReadLightmapTexelMarkSetFile(bytes.View(), allocator);
    if (set && !IsMadeFor(set.Value(), source)) {
        return Outcome::Failure(ErrorCode::NotFound);
    }

    return set;
}

} // namespace rocks
