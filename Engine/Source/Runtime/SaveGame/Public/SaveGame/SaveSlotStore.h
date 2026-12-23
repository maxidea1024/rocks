#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <SaveGame/SaveFile.h>
#include <SaveGame/SaveSlot.h>

// 세이브 저장소의 계약이다(Docs/Design/SaveGame.ko.md 2절 — UE ISaveGameSystem). 플랫폼마다 저장
// 방법이 다르면 이 인터페이스를 구현한다. PC와 모바일은 FileSaveSlotStore를 쓴다.
namespace rocks {

// 저장 결과다. 셋 다 저장은 됐다. 참이면 부르는 쪽이 경고로 남긴다.
struct SaveWriteOutcome {
    // 교체는 보이지만 저장 매체 기록을 확인하지 못했다. 전원이 끊기면 직전 저장으로 돌아갈 수 있다.
    bool notDurable = false;
    // 직전 파일이 깨져 있어 백업으로 남기지 않았다. 앞서 만든 백업은 그대로다.
    bool previousDamaged = false;
    // 직전 파일을 읽지 못해 백업으로 남기지 않았다.
    bool previousUnreadable = false;
};

// 읽은 결과다.
struct SaveReadOutcome {
    SaveFileHeader header;
    // 본 파일이 없거나 깨져 백업에서 읽었다. 마지막 저장보다 한 번 앞의 내용이다.
    bool restoredFromBackup = false;
};

// 목록에 보이는 슬롯의 상태다. 헤더만 보고 정하므로 Ready여도 내용이 깨졌을 수 있다.
enum class SaveSlotState : uint8 {
    Ready,
    // 본 파일의 헤더가 깨졌거나 본 파일이 없고 백업의 헤더는 온전하다.
    Restorable,
    // 본 파일도 백업도 깨졌다.
    Damaged,
    // 더 새로운 엔진이 쓴 파일이다.
    NewerVersion,
    // 지금 열 수 없다(다른 프로그램이 쓰는 중, 권한 없음 등).
    Unreadable
};

struct SaveSlotInfo {
    // 표기는 헤더의 것을 쓴다. 헤더가 파일 이름과 맞지 않거나 읽히지 않으면 파일 이름이다.
    SaveSlotKey key;
    SaveSlotState state = SaveSlotState::Ready;
    // state가 Ready나 Restorable일 때만 채워진다.
    SaveDescription description{};
    uint64 contentBytes = 0;
};

// 스레드: 한 저장소의 호출은 부르는 쪽이 한 번에 하나씩 한다. 어느 스레드에서 불러도 된다.
class ROCKS_SAVEGAME_API SaveSlotStore {
public:
    virtual ~SaveSlotStore() = default;

    // content를 slot에 저장한다. 실패하거나 도중에 꺼져도 직전 저장은 그대로 읽힌다. 오류: 내용이
    // 상한을 넘으면 CapacityExceeded, 저장 매체 오류, 할당 실패(OutOfMemory). slot에 더 새로운
    // 엔진이 쓴 저장이 있으면 덮지 않고 Unsupported다. 정말 덮으려면 먼저 Delete한다.
    virtual Result<SaveWriteOutcome> Write(const SaveSlotKey& slot,
                                           const SaveDescription& description,
                                           Span<const uint8> content) noexcept = 0;

    // slot의 내용을 content에 읽는다(content를 먼저 비운다). 오류: 저장이 없으면 NotFound, 있지만
    // 백업까지 깨졌으면 CorruptData, 더 새로운 엔진의 형식이면 Unsupported, 매체 오류, 할당 실패.
    // CorruptData를 "없음"으로 다루지 않는다. 새 저장으로 덮으면 되살릴 길이 없어진다.
    virtual Result<SaveReadOutcome> Read(const SaveSlotKey& slot,
                                         Array<uint8>& content) noexcept = 0;

    // 저장이 있는지다. 깨진 저장도 있는 것이다.
    virtual Result<bool> Exists(const SaveSlotKey& slot) noexcept = 0;

    // slot의 저장과 백업을 지운다. 지운 것이 있으면 참이다. 없는 슬롯은 오류가 아니라 거짓이다.
    virtual Result<bool> Delete(const SaveSlotKey& slot) noexcept = 0;

    // user의 슬롯을 소문자 이름 순으로 slots에 담는다(slots를 먼저 비운다). 실패하면 slots는 비어
    // 있다. 슬롯 하나를 읽지 못한 것은 실패가 아니라 그 항목의 state다.
    virtual Result<void> List(uint32 user, Array<SaveSlotInfo>& slots) noexcept = 0;

protected:
    SaveSlotStore() noexcept = default;
    SaveSlotStore(const SaveSlotStore&) noexcept = default;
    SaveSlotStore& operator=(const SaveSlotStore&) noexcept = default;
};

} // namespace rocks
