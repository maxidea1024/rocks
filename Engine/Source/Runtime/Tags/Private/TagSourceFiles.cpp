#include <Tags/TagDictionaryBuilder.h>

#include "TagNameRules.h"

#include <Core/Algorithms.h>
#include <Core/FileRead.h>
#include <Platform/File.h>

namespace rocks::tags {

namespace {

// 원천 파일 확장자다(Docs/Design/TagDictionary.ko.md 4절).
constexpr StringView TagSourceExtension = ".json5";

struct TagSourceName {
    uint32 offset = 0;
    uint32 bytes = 0;
};

struct TagSourceListing {
    String* names = nullptr;
    Array<TagSourceName>* entries = nullptr;
    ErrorCode error = ErrorCode::None;
};

bool CollectTagSourceFile(const platform::DirectoryEntry& entry, void* raw) noexcept {
    auto& listing = *static_cast<TagSourceListing*>(raw);
    const StringView name(entry.name, entry.nameBytes);
    if (entry.info.type != platform::FileType::File ||
        !name.EndsWith(TagSourceExtension, StringComparison::CaseSensitive)) {
        return true;
    }

    const usize offset = listing.names->View().ByteCount();
    if (auto appended = listing.names->TryAppend(name); !appended) {
        listing.error = appended.Error();
        return false;
    }

    if (auto pushed = listing.entries->TryPushBack(
            TagSourceName{static_cast<uint32>(offset), static_cast<uint32>(name.ByteCount())});
        !pushed) {
        listing.error = pushed.Error();
        return false;
    }

    return true;
}

} // namespace

Result<void> TagDictionaryBuilder::TryAddDirectory(platform::FileSystem& files,
                                                   StringView directory,
                                                   uint32* filesAdded) noexcept {
    if (filesAdded != nullptr) {
        *filesAdded = 0;
    }

    bool exists = false;
    if (const platform::FileStatus checked =
            files.DirectoryExists(directory.Data(), directory.ByteCount(), exists);
        !checked) {
        errors_.AppendFormat("{}: could not check the tag source folder (file code {})\n",
                             directory, static_cast<uint32>(checked.code));
        ++errorCount_;
        return errors_.Status();
    }

    if (!exists) {
        return Result<void>::Success();
    }

    String names(*allocator_);
    Array<TagSourceName> entries(*allocator_);
    TagSourceListing listing;
    listing.names = &names;
    listing.entries = &entries;
    const platform::FileStatus listed = files.EnumerateDirectory(
        directory.Data(), directory.ByteCount(), &CollectTagSourceFile, &listing);
    if (listing.error != ErrorCode::None) {
        return Result<void>::Failure(listing.error);
    }

    if (!listed) {
        errors_.AppendFormat("{}: could not list the tag source folder (file code {})\n", directory,
                             static_cast<uint32>(listed.code));
        ++errorCount_;
        return errors_.Status();
    }

    const StringView allNames = names.View();
    const auto nameOf = [allNames](const TagSourceName& source) noexcept {
        return StringView(allNames.Data() + source.offset, source.bytes);
    };
    algo::Sort(entries.View(),
               [&nameOf](const TagSourceName& left, const TagSourceName& right) noexcept {
                   return detail::CompareTagNames(nameOf(left), nameOf(right)) < 0;
               });

    const bool separated =
        !directory.IsEmpty() && (directory.Data()[directory.ByteCount() - 1] == '/' ||
                                 directory.Data()[directory.ByteCount() - 1] == '\\');
    String path(*allocator_);
    Array<uint8> bytes(*allocator_);
    uint32 added = 0;
    for (const TagSourceName& source : entries) {
        path.Clear();
        if (auto appended = path.TryAppend(directory); !appended) {
            return appended;
        }

        if (!separated) {
            if (auto appended = path.TryAppend("/"); !appended) {
                return appended;
            }
        }

        if (auto appended = path.TryAppend(nameOf(source)); !appended) {
            return appended;
        }

        bool existed = false;
        if (auto read = ReadWholeFile(files, path.View(), MaxTagSourceFileBytes, bytes, existed);
            !read) {
            if (read.Error() == ErrorCode::OutOfMemory) {
                return read;
            }

            errors_.AppendFormat("{}: could not read the tag source ({})\n", path.View(),
                                 ErrorCodeName(read.Error()));
            ++errorCount_;
            continue;
        }

        if (!existed) {
            errors_.AppendFormat("{}: the tag source disappeared while the folder was read\n",
                                 path.View());
            ++errorCount_;
            continue;
        }

        if (auto parsed = TryAddText(
                StringView(reinterpret_cast<const char*>(bytes.View().Data()), bytes.Size()),
                path.View());
            !parsed) {
            return parsed;
        }

        ++added;
    }

    if (filesAdded != nullptr) {
        *filesAdded = added;
    }

    return errors_.Status();
}

} // namespace rocks::tags
