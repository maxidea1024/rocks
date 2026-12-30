#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// 세이브 슬롯의 이름과 사용자 번호다(Docs/Design/SaveGame.ko.md SV-D3·SV-D4).
namespace rocks {

// 슬롯 이름의 최대 byte 수다.
inline constexpr usize MaxSaveSlotNameBytes = 64;

// 부르는 쪽이 넘기는 슬롯이다. name은 빌린 글자이므로 호출하는 동안만 살아 있으면 된다. user는 로컬
// 사용자 번호다(0이 첫 사용자). 사용자가 다르면 이름이 같아도 다른 저장이다.
//
// 사용 예:
//   auto key = SaveSlotKey::TryMake(SaveSlot{"Main"});
struct SaveSlot {
    StringView name;
    uint32 user = 0;
};

// 이름 규칙을 통과한 슬롯이다. 값 타입이라 복사해 두고 다른 스레드에 넘길 수 있다.
//
// 이름은 1–64자의 영문자, 숫자, `_`, `-`다. Windows 장치 이름(CON, PRN, AUX, NUL, COM0–COM9,
// LPT0–LPT9)은 쓸 수 없다. 대소문자만 다른 이름은 같은 슬롯이다. 그래서 이름으로 저장 폴더를 벗어날
// 수 없고, 어느 플랫폼에서나 결과가 같다.
class ROCKS_SAVEGAME_API SaveSlotKey {
public:
    // 오류: 이름이 규칙에 어긋나면 InvalidArgument다.
    static Result<SaveSlotKey> TryMake(const SaveSlot& slot) noexcept;

    // 부르는 쪽이 쓴 표기 그대로다. 이 객체가 살아 있는 동안 유효하다.
    StringView Name() const& noexcept {
        return StringView(name_, bytes_);
    }

    StringView Name() const&& = delete;

    // 파일 이름에 쓰는 소문자 표기다. 이 객체가 살아 있는 동안 유효하다.
    StringView FileStem() const& noexcept {
        return StringView(stem_, bytes_);
    }

    StringView FileStem() const&& = delete;

    uint32 User() const noexcept {
        return user_;
    }

    // 같은 저장을 가리키는지다. 대소문자는 보지 않는다.
    friend bool operator==(const SaveSlotKey& left, const SaveSlotKey& right) noexcept {
        return left.user_ == right.user_ && left.FileStem() == right.FileStem();
    }

private:
    SaveSlotKey() noexcept = default;

    char name_[MaxSaveSlotNameBytes] = {};
    char stem_[MaxSaveSlotNameBytes] = {};
    uint8 bytes_ = 0;
    uint32 user_ = 0;
};

} // namespace rocks
