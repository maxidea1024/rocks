#include <MeshTools/Import/MeshFileReaderRegistry.h>

ROCKS_DEFINE_HOST_SERVICE(rocks::MeshFileReaderRegistry)

namespace rocks {

namespace {

// path의 마지막 마디에서 점 다음 글자다(점이 없으면 빈 문자열).
StringView ExtensionOf(StringView path) noexcept {
    for (usize at = path.ByteCount(); at > 0; --at) {
        const char letter = path.Data()[at - 1];
        if (letter == '/' || letter == '\\') {
            break;
        }

        if (letter == '.') {
            return path.SliceBytes(at, path.ByteCount() - at);
        }
    }

    return {};
}

} // namespace

MeshFileReaderRegistry::MeshFileReaderRegistry(Allocator& allocator) noexcept
    : readers_(allocator) {
}

Result<void> MeshFileReaderRegistry::Add(const MeshFileReader& reader) noexcept {
    if (reader.name.IsEmpty() || reader.extensions.IsEmpty() || reader.read == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const StringView extension : reader.extensions) {
        if (extension.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (const MeshFileReader& existing : readers_) {
        if (existing.name == reader.name) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }

        for (const StringView taken : existing.extensions) {
            for (const StringView extension : reader.extensions) {
                if (EqualsIgnoringAsciiCase(taken, extension)) {
                    return Result<void>::Failure(ErrorCode::AlreadyExists);
                }
            }
        }
    }

    return readers_.TryPushBack(reader);
}

bool MeshFileReaderRegistry::Remove(StringView name) noexcept {
    usize at = 0;
    while (at < readers_.Size() && readers_[at].name != name) {
        ++at;
    }

    if (at == readers_.Size()) {
        return false;
    }

    // 더한 순서를 지킨다(파일 필터의 순서다).
    for (; at + 1 < readers_.Size(); ++at) {
        readers_[at] = readers_[at + 1];
    }

    (void)readers_.TryPopBack();
    return true;
}

const MeshFileReader* MeshFileReaderRegistry::Find(StringView path) const noexcept {
    const StringView wanted = ExtensionOf(path);
    if (wanted.IsEmpty()) {
        return nullptr;
    }

    for (const MeshFileReader& reader : readers_) {
        for (const StringView extension : reader.extensions) {
            if (EqualsIgnoringAsciiCase(extension, wanted)) {
                return &reader;
            }
        }
    }

    return nullptr;
}

} // namespace rocks
