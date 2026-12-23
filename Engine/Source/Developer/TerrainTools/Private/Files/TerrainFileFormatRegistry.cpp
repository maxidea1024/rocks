// 지형 파일 형식 등록부(Docs/Design/Terrain 7.9.5절).
#include <TerrainTools/Files/TerrainFileFormatRegistry.h>

#include "TerrainPngHeightFormat.h"
#include "TerrainRawHeightFormat.h"

#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

namespace {

bool HasFileExtension(const TerrainHeightFileFormat& format, StringView extension) noexcept {
    for (const StringView own : format.Extensions()) {
        if (EqualsIgnoringAsciiCase(own, extension)) {
            return true;
        }
    }

    return false;
}

} // namespace

TerrainFileFormatRegistry::TerrainFileFormatRegistry() noexcept : heights_(TerrainAllocator()) {
}

Result<void> TerrainFileFormatRegistry::AddDefaults() noexcept {
    auto png = SharedPtr<TerrainPngHeightFormat>::TryMake(TerrainAllocator());
    if (!png) {
        return Result<void>::Failure(png.Error());
    }

    if (auto added = AddHeight(Move(png).Value()); !added) {
        return added;
    }

    auto raw = SharedPtr<TerrainRawHeightFormat>::TryMake(TerrainAllocator());
    if (!raw) {
        return Result<void>::Failure(raw.Error());
    }

    return AddHeight(Move(raw).Value());
}

Result<void> TerrainFileFormatRegistry::AddHeight(SharedPtr<const TerrainHeightFileFormat> format,
                                                  ModuleLease lease) noexcept {
    if (!format || format->Extensions().IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const StringView extension : format->Extensions()) {
        for (const TerrainHeightFormatRef& other : heights_) {
            if (HasFileExtension(*other.format, extension)) {
                return Result<void>::Failure(ErrorCode::AlreadyExists);
            }
        }
    }

    return heights_.TryPushBack(TerrainHeightFormatRef(Move(format), Move(lease)));
}

void TerrainFileFormatRegistry::RemoveHeight(const TerrainHeightFileFormat& format) noexcept {
    for (usize index = 0; index < heights_.Size(); ++index) {
        if (heights_[index].format.Get() == &format) {
            (void)heights_.TryRemoveAt(index);
            return;
        }
    }
}

TerrainHeightFormatRef TerrainFileFormatRegistry::FindHeight(StringView path) const noexcept {
    const auto extension = Path::Extension(path);
    if (extension && !extension.Value().IsEmpty()) {
        for (const TerrainHeightFormatRef& format : heights_) {
            if (HasFileExtension(*format.format, extension.Value())) {
                return format;
            }
        }
    }

    return {};
}

} // namespace rocks
