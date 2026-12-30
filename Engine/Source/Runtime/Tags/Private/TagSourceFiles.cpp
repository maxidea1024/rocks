#include <Tags/TagDictionaryBuilder.h>

#include <Core/FileRead.h>
#include <Platform/File.h>

namespace rocks::tags {

namespace {

constexpr StringView TagSourceExtension = ".json5";

} // namespace

Result<void> TagDictionaryBuilder::TryAddDirectory(platform::FileSystem& files,
                                                   StringView directory,
                                                   uint32* filesAdded) noexcept {
    if (filesAdded != nullptr) {
        *filesAdded = 0;
    }

    Array<String> paths(*allocator_);
    bool exists = false;
    if (auto listed = ListDirectoryFiles(files, directory, TagSourceExtension, paths, exists);
        !listed) {
        if (listed.Error() == ErrorCode::OutOfMemory) {
            return listed;
        }

        errors_.AppendFormat("{}: could not list the tag source folder ({})\n", directory,
                             ErrorCodeName(listed.Error()));
        ++errorCount_;
        return errors_.Status();
    }

    Array<uint8> bytes(*allocator_);
    uint32 added = 0;
    for (const String& path : paths) {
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
