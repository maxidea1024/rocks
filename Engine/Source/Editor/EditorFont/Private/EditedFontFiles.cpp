#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditedFontFiles.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/FilePackageBulkStore.h>
#include <Core/Move.h>
#include <TextLayoutBackend/InspectFontFile.h>

// Docs/Design/Font 17.9절 2.
namespace rocks::editor {

EditedFontFiles::EditedFontFiles(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator) {
}

Result<SharedPtr<const EditedFontFile>> EditedFontFiles::Open(const EditorPackageSet& packages,
                                                              AssetId asset,
                                                              const BulkDataRef& source) noexcept {
    using Opened = Result<SharedPtr<const EditedFontFile>>;
    if (source.IsEmpty()) {
        return Opened::Failure(ErrorCode::NotFound);
    }

    for (usize index = entries_.Size(); index > 0; --index) {
        const Entry& entry = entries_[index - 1];
        if (entry.asset == asset && entry.source.SameContent(source)) {
            if (entry.error != ErrorCode::None) {
                return Opened::Failure(entry.error);
            }

            if (SharedPtr<const EditedFontFile> file = entry.file.Lock()) {
                return Opened::Success(Move(file));
            }
        }

        // 같은 에셋의 앞 파일과 아무도 쥐지 않은 파일은 기억할 까닭이 없다.
        if (entry.asset == asset || (entry.error == ErrorCode::None && !entry.file.Lock())) {
            (void)entries_.TryRemoveAt(index - 1);
        }
    }

    auto read = Read(packages, asset, source);
    if (!read && read.Error() != ErrorCode::Unsupported && read.Error() != ErrorCode::CorruptData) {
        return read;
    }

    Entry entry;
    entry.asset = asset;
    entry.source = source;
    if (read) {
        entry.file = WeakPtr<const EditedFontFile>(read.Value());
    } else {
        entry.error = read.Error();
    }

    if (auto added = entries_.TryPushBack(Move(entry)); !added) {
        return Opened::Failure(added.Error());
    }

    return read;
}

Result<SharedPtr<const EditedFontFile>> EditedFontFiles::Read(const EditorPackageSet& packages,
                                                              AssetId asset,
                                                              const BulkDataRef& source) noexcept {
    using Opened = Result<SharedPtr<const EditedFontFile>>;
    const EditorPackageInfo* const info = packages.Find(asset);
    if (info == nullptr || info->store == nullptr) {
        return Opened::Failure(ErrorCode::NotFound);
    }

    // 자료가 byte를 복사하므로 저장소에는 남기지 않는다.
    Array<uint8> scratch(allocator_);
    auto bytes = info->store->ReadTransientBulk(source, scratch);
    if (!bytes) {
        return Opened::Failure(bytes.Error());
    }

    auto kind = text::ReadFontFileInfo(bytes.Value());
    if (!kind) {
        return Opened::Failure(kind.Error());
    }

    auto file = SharedPtr<EditedFontFile>::TryMake(allocator_, allocator_);
    if (!file) {
        return Opened::Failure(file.Error());
    }

    file.Value()->kind = kind.Value().kind;
    if (auto inspected = text::InspectFontFile(allocator_, bytes.Value(), file.Value()->faces);
        !inspected) {
        return Opened::Failure(inspected.Error());
    }

    auto data = text::FontFaceData::TryCreate(allocator_, bytes.Value());
    if (!data) {
        return Opened::Failure(data.Error());
    }

    file.Value()->data = Move(data.Value());
    return Opened::Success(SharedPtr<const EditedFontFile>(Move(file.Value())));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
