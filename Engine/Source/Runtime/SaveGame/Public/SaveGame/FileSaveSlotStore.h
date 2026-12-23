#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Core/Time/DateTime.h>
#include <Platform/File.h>
#include <SaveGame/SaveSlotStore.h>

namespace rocks {

// 폴더에 파일로 저장하는 저장소다(Docs/Design/SaveGame.ko.md SV-D4·SV-D6). 슬롯 하나는 다음 두
// 파일이다. 0번 사용자는 저장 폴더 바로 아래, 그 밖은 `User<N>` 폴더다.
//   main.sav       마지막 저장
//   main.sav.bak   그 앞의 온전한 저장
//
// 저장은 직전 본 파일이 온전하면 백업으로 복사한 뒤 본 파일을 원자로 교체한다. 그래서 어느 순간에
// 꺼져도 온전한 본 파일이나 백업이 남는다. 도중에 꺼져 남은 임시 파일은 하루가 지난 뒤의 저장이
// 지운다.
//
// 수명: files와 allocator는 이 객체보다 오래 살아야 한다.
//
// 사용 예:
//   FileSaveSlotStore store(platform::PhysicalFileSystem(), allocator);
//   if (auto ready = store.Initialize("C:/Users/me/AppData/Local/MyGame/SaveGames"); !ready) { ...
//   } auto written = store.Write(key, description, bytes);
class ROCKS_SAVEGAME_API FileSaveSlotStore final : public SaveSlotStore {
public:
    // 지금 시각을 주는 함수다. 오래된 임시 파일을 고르는 데만 쓴다. 시험이 바꿔 넣는다.
    using Clock = DateTime (*)() noexcept;

    FileSaveSlotStore(platform::FileSystem& files, Allocator& allocator,
                      Clock now = &DateTime::UtcNow) noexcept
        : files_(&files), allocator_(&allocator), root_(allocator), now_(now) {
    }

    // 저장 폴더를 정한다. 폴더는 첫 저장 때 만든다. 오류: 빈 경로는 InvalidArgument, 할당 실패.
    // Initialize가 성공하기 전의 다른 호출은 WrongContext다.
    Result<void> Initialize(StringView root) noexcept;

    StringView Root() const noexcept {
        return root_.View();
    }

    Result<SaveWriteOutcome> Write(const SaveSlotKey& slot, const SaveDescription& description,
                                   Span<const uint8> content) noexcept override;
    Result<SaveReadOutcome> Read(const SaveSlotKey& slot, Array<uint8>& content) noexcept override;
    Result<bool> Exists(const SaveSlotKey& slot) noexcept override;
    Result<bool> Delete(const SaveSlotKey& slot) noexcept override;
    Result<void> List(uint32 user, Array<SaveSlotInfo>& slots) noexcept override;

private:
    platform::FileSystem* files_;
    Allocator* allocator_;
    String root_;
    Clock now_;
};

} // namespace rocks
