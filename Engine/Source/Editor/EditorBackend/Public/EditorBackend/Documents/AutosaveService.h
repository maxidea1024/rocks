#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/ProjectLayout.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Core/Time/DateTime.h>
#include <EditorBackend/Documents/AutosaveParticipant.h>
#include <EditorBackend/Documents/AutosaveSettings.h>
#include <Platform/File.h>

namespace rocks::editor {

// Saved 아래 자동 저장 디렉터리 이름(UE Saved/Autosaves)과 복구 표 파일 이름이다(도구가 쓰는
// 파일이라 .json).
inline constexpr StringView AutosaveDirectoryName = "Autosaves";
inline constexpr StringView AutosaveRestoreTableName = "PackageRestoreData.json";

// Tick 하나의 결과 상태다.
enum class AutosaveTickState : uint8 {
    // 설정이 꺼졌다.
    Disabled,
    // 마감 전이다.
    NotDue,
    // 셸의 느린 작업·모달 또는 참여자의 열린 Transaction·끌기로 미뤘다(마감 그대로).
    DeferredBusy,
    // 최근 조작으로 미뤘다(경고를 띄우지 않았을 때만).
    DeferredInteraction,
    // 사본을 썼다(written·failed).
    Ran
};

struct AutosaveTickResult {
    AutosaveTickState state = AutosaveTickState::NotDue;
    // 이번에 쓴 사본 수와 실패한 패키지 수다(Ran일 때).
    uint32 written = 0;
    uint32 failed = 0;
};

// 자동 저장 항목 하나다(복구 표의 행 — 19.7절).
struct AutosaveEntry {
    explicit AutosaveEntry(Allocator& allocator) noexcept
        : logicalPath(allocator), autosaveFile(allocator) {
    }

    AssetId asset{};
    // 사본을 쓴 때의 패키지 세대다(같으면 다시 쓰지 않는다).
    uint64 generation = 0;
    String logicalPath;
    // Saved 기준 상대 경로다("Autosaves/Game/Hero.rasset").
    String autosaveFile;
    // 자동 저장 때의 원래 파일 지문이다(새 패키지는 hasOriginal 거짓 — OpenFromCopy의 original).
    PackageFingerprint original{};
    bool hasOriginal = false;
    DateTime savedAt{};
    // 지난 세션 표에서 이어받은 항목이다(열린 패키지와 묶지 않는다 — ST4e4c).
    bool carried = false;
};

// 열린 패키지의 자동 저장이다(Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.7절 — UE
// FPackageAutoSaver). 주기마다 dirty이고 마지막 사본 뒤 바뀐 패키지를 `<Saved>/Autosaves`에 같은 id
// 사본으로 쓰고(EditorPackageSet::WriteCopy, 레벨은 참여자), 복구 표 PackageRestoreData.json을
// 원자 교체로 다시 쓴다. 판정은 셸이 부르는 Tick(now)이다(시각을 넘겨받는다 — 시험은 시각을
// 넘긴다). 소유 스레드 전용이다.
//
// 수명: 집합·layout·files·참여자보다 먼저 부순다. 정상 종료는 Shutdown(true)로 표를
// restoreEnabled: false로 남긴다.
//
// 사용 예:
//   AutosaveService autosave(allocator, set, files, layout);
//   autosave.AddParticipant(editing.Autosave());
//   autosave.Start(DateTime::UtcNow());
//   ... 셸의 프레임마다 ...
//   autosave.NoteInteraction(now);          // 입력이 있을 때
//   auto ticked = autosave.Tick(now);
//   ... 저장·버리고 닫은 뒤 ...
//   autosave.ForgetPackage(heroId);
//   autosave.Shutdown(true);
class ROCKS_EDITORBACKEND_API AutosaveService final {
public:
    AutosaveService(Allocator& allocator, EditorPackageSet& set, platform::FileSystem& files,
                    const ProjectLayout& layout, const AutosaveSettings& settings = {}) noexcept;
    AutosaveService(const AutosaveService&) = delete;
    AutosaveService& operator=(const AutosaveService&) = delete;

    // 첫 마감을 now + intervalSeconds로 둔다(표는 쓰지 않는다). 오류: 두 번째 호출 InvalidArgument.
    Result<void> Start(DateTime now) noexcept;

    bool IsStarted() const noexcept {
        return started_ && !shutdown_;
    }

    // 설정을 바꾼다(주기는 다음 마감부터).
    void SetSettings(const AutosaveSettings& settings) noexcept {
        settings_ = settings;
    }

    const AutosaveSettings& Settings() const noexcept {
        return settings_;
    }

    // 참여자를 건다·뗀다. 오류: 이미 있으면 InvalidArgument, 할당 실패. 없는 참여자 떼기는 아무것도
    // 하지 않는다.
    Result<void> AddParticipant(AutosaveParticipant& participant) noexcept;
    void RemoveParticipant(AutosaveParticipant& participant) noexcept;

    // 사용자 조작 시각이다(interactionDelaySeconds 미룸).
    void NoteInteraction(DateTime now) noexcept {
        lastInteraction_ = now;
        interacted_ = true;
    }

    // 화면이 자동 저장 경고를 띄웠다(그 뒤로는 조작으로 미루지 않는다 — UE).
    void NoteWarningShown() noexcept {
        warned_ = true;
    }

    // 셸의 느린 작업·모달 동안 참이다(그동안 미룬다).
    void SetShellBusy(bool busy) noexcept {
        shellBusy_ = busy;
    }

    // 켜져 있고 마감 warningSeconds 안인지다(화면 알림용).
    bool IsWarningDue(DateTime now) const noexcept;

    // 다음 마감이다(Start 전에는 기본값).
    DateTime NextDue() const noexcept {
        return nextDue_;
    }

    // 정리 → 꺼짐·마감 → 미룸 → 쓰기(19.7절 "ST4e4b 구현 세부"). 사본·표·지우기의 IO 실패는 오류가
    // 아니라 failed·LastFailure·Warning 로그다(다음 주기에 다시). 오류: Start 전·Shutdown 뒤
    // NotReady, 할당 실패 OutOfMemory.
    Result<AutosaveTickResult> Tick(DateTime now) noexcept;

    // id의 항목·사본을 지우고 표를 쓴다(저장·버리고 닫기 뒤 — 없으면 아무것도 않는다). 오류: Start
    // 전·Shutdown 뒤 NotReady.
    Result<void> ForgetPackage(AssetId id) noexcept;

    // 표를 마지막으로 쓴다: clean이면 restoreEnabled: false(사본은 남긴다), 아니면 지금 표 그대로.
    // 그 뒤 Tick·ForgetPackage는 NotReady다. 표 쓰기 실패는 LastFailure·Warning 로그다. 오류: Start
    // 전·두 번째 호출 NotReady.
    Result<void> Shutdown(bool clean) noexcept;

    // 마지막 사본·표 실패다(없으면 code None·error None).
    const AssetDiagnostic& LastFailure() const noexcept {
        return lastFailure_;
    }

    // 항목(id 순)이다.
    usize EntryCount() const noexcept {
        return entries_.Size();
    }

    const AutosaveEntry& EntryAt(usize index) const noexcept {
        return entries_[index];
    }

    // id의 항목이다(없으면 null).
    const AutosaveEntry* FindEntry(AssetId id) const noexcept;

private:
    // id 항목의 자리다(없으면 끼울 자리 — found 거짓).
    usize LowerBound(AssetId id, bool& found) const noexcept;
    // 패키지 하나의 사본을 쓰고 항목을 갱신한다(실패는 기록 — 오류는 할당 실패뿐).
    Result<bool> WritePackage(const EditorPackageInfo& info, DateTime now) noexcept;
    // relative(Saved 기준)의 사본을 지운다(없으면 성공 — 실패는 기록).
    void DeleteCopy(StringView relative) noexcept;
    // 표를 다시 쓴다(restoreEnabled는 enabled — 실패는 기록하고 tableDirty_를 남긴다).
    void WriteTable(bool restoreEnabled) noexcept;
    void RecordFailure(const AssetDiagnostic& failure) noexcept;
    // Saved 기준 상대 경로의 절대 경로다.
    Result<void> AbsolutePath(StringView relative, String& out) const noexcept;

    Allocator& allocator_;
    EditorPackageSet& set_;
    platform::FileSystem& files_;
    const ProjectLayout& layout_;
    AutosaveSettings settings_;
    Array<AutosaveParticipant*> participants_;
    Array<AutosaveEntry> entries_;
    // 읽기 전용·미해결 import로 처음 뺄 때 Info를 남긴 패키지다(id 순 — 한 번만).
    Array<AssetId> noted_;
    AssetDiagnostic lastFailure_;
    DateTime nextDue_{};
    DateTime lastInteraction_{};
    bool interacted_ = false;
    bool warned_ = false;
    bool shellBusy_ = false;
    // 표를 다시 써야 한다(바뀌었거나 지난 쓰기가 실패했다).
    bool tableDirty_ = false;
    // 표 파일을 한 번이라도 썼다(항목이 없고 쓴 적도 없으면 쓰지 않는다).
    bool tableWritten_ = false;
    bool started_ = false;
    bool shutdown_ = false;
};

} // namespace rocks::editor
