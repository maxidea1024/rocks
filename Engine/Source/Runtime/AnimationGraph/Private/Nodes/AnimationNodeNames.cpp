#include "AnimationNodeNames.h"

#include <Core/Memory/SystemAllocator.h>

namespace rocks::animation_nodes {

Result<void> ReadNameTexts(nodegraph::NodePropertyReader& properties, StringView field, usize limit,
                           Array<StringView>& texts) noexcept {
    if (auto read = properties.ReadTextArray(field, texts); !read) {
        return read;
    }

    return texts.Size() <= limit ? Result<void>::Success()
                                 : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> ReadUniqueNames(AnimationSettingsReader& reader, StringView field, usize limit,
                             Span<const Name>& out) noexcept {
    // 프로그램을 만드는 동안만 쓰는 자리라 프로그램의 할당기를 쓰지 않는다.
    SystemAllocator scratch;
    Array<StringView> texts(scratch);
    if (auto read = ReadNameTexts(reader.Properties(), field, limit, texts); !read) {
        return read;
    }

    auto names = reader.NewArray<Name>(texts.Size());
    if (!names) {
        return Result<void>::Failure(names.Error());
    }

    for (usize index = 0; index < texts.Size(); ++index) {
        auto name = reader.InternName(texts[index]);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        bool valid = !name.Value().IsNone();
        for (usize before = 0; before < index; ++before) {
            valid = valid && names.Value()[before] != name.Value();
        }

        if (!valid) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        names.Value()[index] = name.Value();
    }

    out = names.Value();
    return Result<void>::Success();
}

} // namespace rocks::animation_nodes
