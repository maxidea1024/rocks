#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Core/Time/DateTime.h>
#include <SaveGame/SaveSlot.h>

// 세이브 파일(`.sav`)의 형식이다(Docs/Design/SaveGame.ko.md 4절). 파일은 헤더와 내용으로 되어 있고,
// 헤더만 읽어도 목록에 보일 정보를 얻는다. 파일 입출력은 SaveSlotStore가 한다.
namespace rocks {

// 이 엔진이 쓰는 형식 버전이다.
inline constexpr uint16 SaveFileVersion = 1;

// 담을 수 있는 내용(압축을 풀었을 때)의 상한이다. 객체 graph의 한도와 같다.
inline constexpr usize MaxSaveContentBytes = usize{64} << 20;

// 헤더의 상한이다. 앞으로의 버전도 지킨다. 그래서 파일 앞의 이만큼만 읽으면 헤더를 볼 수 있다.
inline constexpr usize MaxSaveFileHeaderBytes = 1024;

// 파일 전체의 상한이다.
inline constexpr usize MaxSaveFileBytes = MaxSaveFileHeaderBytes + MaxSaveContentBytes;

// 내용이 이보다 작으면 압축하지 않는다.
inline constexpr usize MinCompressedSaveBytes = 1024;

// 내용의 종류다. 값은 파일에 남으므로 바꾸지 않는다.
enum class SaveContentKind : uint32 {
    // SaveData 객체 하나의 graph다.
    Object = 1,
    // World 상태다(7절).
    WorldState = 2
};

// 내용과 함께 저장하는 정보다. 목록은 내용을 읽지 않고 이것만 보여 준다.
struct SaveDescription {
    SaveContentKind kind = SaveContentKind::Object;
    DateTime savedAt;
    // 게임이 정한 데이터 버전이다(SaveData::DataVersion).
    uint32 dataVersion = 0;
    // 저장한 객체의 클래스다.
    Guid classId;
};

// 파일에서 읽은 헤더다.
struct SaveFileHeader {
    SaveDescription description{};
    // 저장할 때 쓴 슬롯 표기다. 파일을 손으로 복사하면 파일 이름과 다를 수 있다.
    char slotNameText[MaxSaveSlotNameBytes] = {};
    uint8 slotNameBytes = 0;
    bool compressed = false;
    uint32 headerBytes = 0;
    // 압축을 푼 크기와 파일에 담긴 크기다.
    uint64 contentBytes = 0;
    uint64 storedBytes = 0;
    // 파일에 담긴 byte의 BLAKE3다.
    ContentHash storedHash{};

    StringView SlotName() const& noexcept {
        return StringView(slotNameText, slotNameBytes);
    }

    StringView SlotName() const&& = delete;
};

// 내용을 파일 byte로 만들어 file에 담는다(file을 먼저 비운다). slot은 헤더에 남길 표기를 준다.
// 오류: 내용이 상한을 넘으면 CapacityExceeded, 할당 실패는 OutOfMemory다. 실패하면 file은 비어
// 있다.
ROCKS_SAVEGAME_API Result<void> EncodeSaveFile(const SaveSlotKey& slot,
                                               const SaveDescription& description,
                                               Span<const uint8> content,
                                               Array<uint8>& file) noexcept;

// 헤더를 읽는다. prefix는 파일 앞의 MaxSaveFileHeaderBytes(파일이 더 짧으면 전체), fileBytes는 파일
// 크기다. 내용의 해시는 보지 않는다. 오류: 손상은 CorruptData, 더 새로운 엔진의 형식은
// Unsupported다.
ROCKS_SAVEGAME_API Result<SaveFileHeader> ReadSaveFileHeader(Span<const uint8> prefix,
                                                             uint64 fileBytes) noexcept;

// 헤더와 내용의 해시까지 확인한다. 압축은 풀지 않는다. 오류는 ReadSaveFileHeader와 같다.
ROCKS_SAVEGAME_API Result<SaveFileHeader> CheckSaveFile(Span<const uint8> file) noexcept;

// 파일을 확인하고 내용을 content에 푼다(content를 먼저 비운다). 오류는 CheckSaveFile에 할당
// 실패(OutOfMemory)를 더한 것이다. 실패하면 content는 비어 있다.
//
// 사용 예:
//   Array<uint8> content(allocator);
//   auto header = DecodeSaveFile(file.View(), content);
//   if (!header) { /* CorruptData: .bak을 본다 */ }
ROCKS_SAVEGAME_API Result<SaveFileHeader> DecodeSaveFile(Span<const uint8> file,
                                                         Array<uint8>& content) noexcept;

} // namespace rocks
