#include <SaveGame/SaveSlot.h>

namespace rocks {

namespace {

constexpr char LowerAscii(char character) noexcept {
    return character >= 'A' && character <= 'Z' ? static_cast<char>(character - 'A' + 'a')
                                                : character;
}

constexpr bool IsSlotCharacter(char character) noexcept {
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
           (character >= '0' && character <= '9') || character == '_' || character == '-';
}

// Windows가 확장자와 관계없이 장치로 여는 이름이다. 플랫폼마다 결과가 달라지지 않게 어디서나
// 막는다.
bool IsDeviceName(StringView stem) noexcept {
    if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul") {
        return true;
    }

    if (stem.ByteCount() != 4 || stem.Data()[3] < '0' || stem.Data()[3] > '9') {
        return false;
    }

    const StringView device(stem.Data(), 3);
    return device == "com" || device == "lpt";
}

} // namespace

Result<SaveSlotKey> SaveSlotKey::TryMake(const SaveSlot& slot) noexcept {
    const usize bytes = slot.name.ByteCount();
    if (bytes == 0 || bytes > MaxSaveSlotNameBytes) {
        return Result<SaveSlotKey>::Failure(ErrorCode::InvalidArgument);
    }

    SaveSlotKey key;
    for (usize index = 0; index < bytes; ++index) {
        const char character = slot.name.Data()[index];
        if (!IsSlotCharacter(character)) {
            return Result<SaveSlotKey>::Failure(ErrorCode::InvalidArgument);
        }

        key.name_[index] = character;
        key.stem_[index] = LowerAscii(character);
    }

    key.bytes_ = static_cast<uint8>(bytes);
    key.user_ = slot.user;
    if (IsDeviceName(key.FileStem())) {
        return Result<SaveSlotKey>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<SaveSlotKey>::Success(key);
}

} // namespace rocks
