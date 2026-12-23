// 지형 파일 형식 등록부(Docs/Design/Terrain 7.9.5절).
#include <TerrainTools/Files/TerrainFileFormatRegistry.h>

#include "TerrainPngFormat.h"
#include "TerrainRawFormat.h"

#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

namespace {

bool HasFileExtension(const TerrainFileFormat& format, StringView extension) noexcept {
    for (const StringView own : format.Extensions()) {
        if (EqualsIgnoringAsciiCase(own, extension)) {
            return true;
        }
    }

    return false;
}

template <class TSample>
using TerrainFormatList = Array<TerrainSampleFormatRef<TSample>>;

template <class TSample>
Result<void> AddFileFormat(TerrainFormatList<TSample>& formats,
                           SharedPtr<const TerrainSampleFormat<TSample>>&& format,
                           ModuleLease&& lease) noexcept {
    if (!format || format->Extensions().IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const StringView extension : format->Extensions()) {
        for (const TerrainSampleFormatRef<TSample>& other : formats) {
            if (HasFileExtension(*other.format, extension)) {
                return Result<void>::Failure(ErrorCode::AlreadyExists);
            }
        }
    }

    return formats.TryPushBack(TerrainSampleFormatRef<TSample>(Move(format), Move(lease)));
}

template <class TSample>
void RemoveFileFormat(TerrainFormatList<TSample>& formats,
                      const TerrainSampleFormat<TSample>& format) noexcept {
    for (usize index = 0; index < formats.Size(); ++index) {
        if (formats[index].format.Get() == &format) {
            (void)formats.TryRemoveAt(index);
            return;
        }
    }
}

template <class TSample>
TerrainSampleFormatRef<TSample> FindFileFormat(const TerrainFormatList<TSample>& formats,
                                               StringView path) noexcept {
    const auto extension = Path::Extension(path);
    if (extension && !extension.Value().IsEmpty()) {
        for (const TerrainSampleFormatRef<TSample>& format : formats) {
            if (HasFileExtension(*format.format, extension.Value())) {
                return format;
            }
        }
    }

    return {};
}

// 이 모듈의 두 형식이다.
template <class TSample>
Result<void> AddDefaultFormats(TerrainFormatList<TSample>& formats) noexcept {
    auto png = SharedPtr<TerrainPngFormat<TSample>>::TryMake(TerrainAllocator());
    if (!png) {
        return Result<void>::Failure(png.Error());
    }

    auto raw = SharedPtr<TerrainRawFormat<TSample>>::TryMake(TerrainAllocator());
    if (!raw) {
        return Result<void>::Failure(raw.Error());
    }

    using FormatPtr = SharedPtr<const TerrainSampleFormat<TSample>>;
    auto added = AddFileFormat<TSample>(formats, FormatPtr(Move(png).Value()), {});
    return added ? AddFileFormat<TSample>(formats, FormatPtr(Move(raw).Value()), {}) : Move(added);
}

} // namespace

TerrainFileFormatRegistry::TerrainFileFormatRegistry() noexcept
    : heights_(TerrainAllocator()), weights_(TerrainAllocator()) {
}

Result<void> TerrainFileFormatRegistry::AddDefaults() noexcept {
    auto added = AddDefaultFormats(heights_);
    return added ? AddDefaultFormats(weights_) : Move(added);
}

Result<void> TerrainFileFormatRegistry::AddHeight(SharedPtr<const TerrainHeightFileFormat> format,
                                                  ModuleLease lease) noexcept {
    return AddFileFormat(heights_, Move(format), Move(lease));
}

void TerrainFileFormatRegistry::RemoveHeight(const TerrainHeightFileFormat& format) noexcept {
    RemoveFileFormat(heights_, format);
}

TerrainHeightFormatRef TerrainFileFormatRegistry::FindHeight(StringView path) const noexcept {
    return FindFileFormat(heights_, path);
}

Result<void> TerrainFileFormatRegistry::AddWeight(SharedPtr<const TerrainWeightFileFormat> format,
                                                  ModuleLease lease) noexcept {
    return AddFileFormat(weights_, Move(format), Move(lease));
}

void TerrainFileFormatRegistry::RemoveWeight(const TerrainWeightFileFormat& format) noexcept {
    RemoveFileFormat(weights_, format);
}

TerrainWeightFormatRef TerrainFileFormatRegistry::FindWeight(StringView path) const noexcept {
    return FindFileFormat(weights_, path);
}

} // namespace rocks
