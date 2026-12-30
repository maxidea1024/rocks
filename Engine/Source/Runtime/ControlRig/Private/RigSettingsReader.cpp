#include <ControlRig/RigSettingsReader.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>

namespace rocks {

Result<Span<const Name>> RigSettingsReader::ReadNameArray(StringView field,
                                                          usize maxCount) noexcept {
    using Read = Result<Span<const Name>>;
    // 연결하는 동안만 쓰는 자리라 프로그램의 메모리를 쓰지 않는다.
    SystemAllocator allocator;
    Array<StringView> texts(allocator);
    if (auto read = properties_.ReadTextArray(field, texts); !read) {
        return Read::Failure(read.Error());
    }

    if (texts.Size() > maxCount) {
        return Read::Failure(ErrorCode::CapacityExceeded);
    }

    auto names = NewArray<Name>(texts.Size());
    if (!names) {
        return Read::Failure(names.Error());
    }

    for (usize index = 0; index < texts.Size(); ++index) {
        auto name = names_.TryIntern(texts[index]);
        if (!name) {
            return Read::Failure(name.Error());
        }

        names.Value()[index] = name.Value();
    }

    return Read::Success(names.Value());
}

} // namespace rocks
