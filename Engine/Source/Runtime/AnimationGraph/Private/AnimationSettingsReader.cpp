#include <AnimationGraph/AnimationSettingsReader.h>

namespace rocks {

Result<uint32> AnimationSettingsReader::ReadReference(StringView field,
                                                      AnimationReferenceKind kind) noexcept {
    auto asset = properties_.ReadGuid(field, Guid{});
    if (!asset) {
        return Result<uint32>::Failure(asset.Error());
    }

    uint32 index = 0;
    for (const AnimationReference& reference : references_) {
        if (reference.kind != kind) {
            continue;
        }

        if (reference.asset == asset.Value()) {
            return Result<uint32>::Success(index);
        }

        ++index;
    }

    return Result<uint32>::Failure(ErrorCode::NotFound);
}

Result<Name> AnimationSettingsReader::ReadName(StringView field) noexcept {
    auto text = properties_.ReadText(field);
    if (!text) {
        return Result<Name>::Failure(text.Error());
    }

    return names_.TryIntern(text.Value());
}

} // namespace rocks
