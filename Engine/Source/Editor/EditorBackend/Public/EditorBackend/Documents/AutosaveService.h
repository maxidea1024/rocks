#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/ProjectLayout.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Core/Time/DateTime.h>
#include <EditorBackend/Documents/AutosaveParticipant.h>
#include <EditorBackend/Documents/LoadingSavingSettings.h>
#include <Platform/File.h>

namespace rocks::editor {

// Saved 아래 자동 저장 디렉터리 이름(UE Saved/Autosaves)과 복구 표 파일 이름이다(도구가 쓰는
// 파일이라 .json).
inline constexpr StringView AutosaveDirectoryName = "Autosaves";
inline constexpr StringView AutosaveRestoreTableName = "PackageRestoreData.json";
// 복구 표 읽기 상한이다(byte — 넘으면 CorruptData).
inline constexpr usize AutosaveMaxRestoreTableBytes = 4u * 1024u * 1024u;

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
    // 사본을 쓴 때의 패키지 handle·세대다(둘 다 같고 사본 경로도 같으면 다시 쓰지 않는다 — 닫고
    // 다시 연 패키지는 handle이 다르다).
    ObjectHandle package{};
    uint64 generation = 0;
    String logicalPath;
    // Saved 기준 상대 경로다("Autosaves/Game/Hero.<id>.rasset" — 이름에 id를 넣어 다른 패키지의
    // 사본과 겹치지 않는다).
    String autosaveFile;
    // 자동 저장 때의 원래 파일 지문이다(새 패키지·파일이 사라진 패키지는 hasOriginal 거짓 —
    // OpenFromCopy의 original).
    PackageFingerprint original{};
    bool hasOriginal = false;
    DateTime savedAt{};
    // 지난 세션 표에서 이어받은 항목이다(열린 패키지와 묶지 않는다 — ST4e4c). 복구·버리기를 고를
    // 때까지 남는다(정상 종료 표에도 pending으로 남아 다음 세션이 다시 묻는다).
    bool carried = false;
};

// 복구 항목 하나의 결과다(Restore).
struct AutosaveRestoreOutcome {
    AssetId asset{};
    // None이면 열었다. 그 밖은 열기 오류다(이어받은 항목이 아니면 NotFound, 열려 있으면
    // AlreadyExists, 원래 파일이 바뀌었으면 StaleHandle — failure.code StaleAutosave).
    ErrorCode error = ErrorCode::None;
    AssetDiagnostic failure;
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
//   if (auto pending = autosave.LoadRestoreTable(); pending && pending.Value()) {
//       ... 화면이 carried 항목을 고른다 ...
//       autosave.Restore(chosen, outcomes);
//       autosave.Discard(dropped);
//   }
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
                    const ProjectLayout& layout,
                    const LoadingSavingSettings& settings = {}) noexcept;
    AutosaveService(const AutosaveService&) = delete;
    AutosaveService& operator=(const AutosaveService&) = delete;

    // 첫 마감을 now + intervalMinutes로 둔다(표는 쓰지 않는다 — LoadRestoreTable을 부르지 않았으면
    // 표 파일이 있는지만 본다, 있으면 다음 표 쓰기가 덮는다). 오류: 두 번째 호출 InvalidArgument.
    Result<void> Start(DateTime now) noexcept;

    bool IsStarted() const noexcept {
        return started_ && !shutdown_;
    }

    // 설정을 바꾼다(주기는 다음 마감부터).
    void SetSettings(const LoadingSavingSettings& settings) noexcept {
        settings_ = settings;
    }

    const LoadingSavingSettings& Settings() const noexcept {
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

    // 켜져 있고 마감 warningSeconds 안이며 쓸 것이 있는지다(화면 알림용 — UE CanAutoSave). 고친
    // 것이 없거나 모두 지난 사본 그대로면 알릴 것이 없다.
    bool IsWarningDue(DateTime now) const noexcept;
    // 켜져 있고 마감이 지났거나 RequestNow를 받았는지다(다음 Tick이 쓰기를 시도한다 — 셸이 비싼
    // 바쁨 판정을 이때만 한다, 32장 개정 7). Start 전·Shutdown 뒤는 거짓이다.
    bool IsDue(DateTime now) const noexcept;

    // 다음 마감을 now + 주기로 미루고 경고·바로 저장 표지를 지운다(경고 알림 Cancel — UE
    // ResetAutoSaveTimer, 32장 세부 2). Start 전·Shutdown 뒤는 아무것도 하지 않는다.
    void Postpone(DateTime now) noexcept;

    // 다음 Tick이 마감을 기다리지 않고 조작으로 미루지도 않게 한다(경고 알림 Save Now — UE
    // ForceAutoSaveTimer). 셸 바쁨·참여자 미룸은 그대로이고 쓰기를 마친 Tick이 표지를 지운다. Start
    // 전·Shutdown 뒤는 아무것도 하지 않는다.
    void RequestNow() noexcept;

    // 다음 마감이다(Start 전에는 기본값).
    DateTime NextDue() const noexcept {
        return nextDue_;
    }

    // 정리 → 꺼짐·마감 → 미룸 → 쓰기(19.7절 "ST4e4b 구현 세부"). 사본·표·지우기의 IO 실패는 오류가
    // 아니라 failed·LastFailure·Warning 로그다(다음 주기에 다시). 오류: Start 전·Shutdown 뒤
    // NotReady, 할당 실패 OutOfMemory.
    Result<AutosaveTickResult> Tick(DateTime now) noexcept;

    // id의 항목·사본을 지우고 표를 쓴다(저장·버리고 닫기 뒤 — 없거나 이어받은 항목이면 아무것도
    // 않는다, 이어받은 항목은 Discard만 지운다). 오류: Start 전·Shutdown 뒤 NotReady.
    Result<void> ForgetPackage(AssetId id) noexcept;

    // 지난 세션의 복구 표를 읽는다(19.7절 "ST4e4c 구현 세부"). restoreEnabled 참이면 항목을
    // 이어받은 항목(carried)으로 두고 항목이 있으면 참이다. 표가 없으면 거짓, restoreEnabled
    // 거짓(정상 종료)이면 pending 항목(지난 세션이 고르지 않은 이어받은 항목)만 이어받고 나머지
    // 사본을 지우고 표를 다시 쓴다(이어받은 항목이 있으면 참). 오류: Start 뒤·두 번째 호출
    // InvalidArgument, 표가 상한을 넘거나 모양·값이 어긋남 CorruptData(Warning 로그 — 항목 없음,
    // 파일은 그대로), 읽기 IO 오류, 할당 실패.
    Result<bool> LoadRestoreTable() noexcept;

    // 이어받은 항목(복구 창 목록 — 32장 STD144)을 표 순서로 out에 담는다(비운 뒤). 포인터는 다음
    // Restore·Discard·Tick까지 유효하다. 오류: 할당 실패.
    Result<void> CarriedEntries(Array<const AutosaveEntry*>& out) const noexcept;

    // 고른 이어받은 항목을 사본으로 연다(EditorPackageSet::OpenFromCopy). 결과는 ids마다 하나씩
    // outcomes에 둔다(비운 뒤). 원래 파일이 있던 항목 먼저 id 순, 새 패키지 다음 id 순으로 열고,
    // 미해결 import 대상이 이번에 연 다른 항목이면 연 항목을 모두 닫고 묶음 안 의존 순서(대상
    // 먼저)로 다시 연다(순환만 미해결로 남는다). 성공한 항목은 열린 패키지의 자동 저장 항목이
    // 된다(carried 거짓, 세대 = 연 세대 — 사본은 남는다). 실패한 항목은 그대로다. 열려 있는
    // 패키지는 셸이 먼저 닫는다(AlreadyExists). 오류: Shutdown 뒤 NotReady, 할당 실패.
    Result<void> Restore(Span<const AssetId> ids, Array<AutosaveRestoreOutcome>& outcomes) noexcept;

    // 고른 이어받은 항목의 사본을 지우고 항목을 뺀 뒤 표를 쓴다(이어받지 않은 id는 무시). 값은
    // 사본을 지우지 못해 남은 항목 수다(LastFailure·Warning — 다시 부를 수 있다). 오류: Shutdown 뒤
    // NotReady.
    Result<uint32> Discard(Span<const AssetId> ids) noexcept;

    // 표를 마지막으로 쓴다: clean이면 restoreEnabled: false(사본은 남긴다 — 이어받은 항목은
    // pending: true라 다음 세션이 다시 묻는다), 아니면 지금 표 그대로.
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
    // dirty 패키지 하나를 자동 저장이 어떻게 다루는지다.
    struct Target {
        // 레벨 사본을 쓰는 참여자다(에셋이면 없다).
        AutosaveParticipant* owner = nullptr;
        // 쓰지 않는 까닭이다(Info 한 번). 설정으로 빼는 것은 까닭 없이 wanted만 거짓이다.
        StringView skipped;
        bool wanted = false;
    };

    // info를 쓸지 정한다. 오류: 대표 에셋 조회 오류.
    Result<Target> FindTarget(const EditorPackageInfo& info) const noexcept;
    // 사본이 없거나 낡은 쓸 패키지가 하나라도 있는지다. 정하지 못한 패키지는 있는 것으로 본다.
    bool HasWork() const noexcept;
    // 표 파일을 읽는다(없으면 exists 거짓). 오류: 상한 초과 CorruptData, IO, 할당 실패.
    Result<void> ReadTableFile(Array<uint8>& bytes, bool& exists) const noexcept;
    // 표 byte를 검증해 entries(id 순, carried), 항목마다 pending 표지(entries와 같은 순서),
    // enabled에 둔다. 오류: CorruptData(같은 사본 경로를 가리키는 두 항목 포함), 할당 실패.
    Result<void> ParseTable(Span<const uint8> bytes, Array<AutosaveEntry>& entries,
                            Array<bool>& pending, bool& enabled) const noexcept;
    // 이어받은 항목 entry를 사본으로 연다(실패는 failure — 오류는 그 열기 오류).
    Result<void> OpenCarried(const AutosaveEntry& entry, AssetDiagnostic& failure) noexcept;
    // id 항목의 자리다(없으면 끼울 자리 — found 거짓).
    usize LowerBound(AssetId id, bool& found) const noexcept;
    // 패키지의 논리 경로와 사본 상대 경로를 만든다(거짓은 실패를 기록했다 — 오류는 할당 실패뿐).
    Result<bool> PlanCopy(const EditorPackageInfo& info, String& logical,
                          String& relative) noexcept;
    // 패키지 하나의 사본을 쓰고 항목을 갱신한다(owner가 있으면 레벨 사본 — 실패는 기록, 오류는 할당
    // 실패뿐).
    Result<bool> WritePackage(const EditorPackageInfo& info, AutosaveParticipant* owner,
                              String& logical, String& relative, DateTime now) noexcept;
    // id를 쓰지 않는 까닭을 처음 한 번만 Info로 남긴다. 오류: 할당 실패.
    Result<void> NoteOnce(AssetId id, StringView reason) noexcept;
    // relative(Saved 기준)의 사본을 지운다(없으면 성공 — 실패는 기록하고 거짓).
    bool DeleteCopy(StringView relative) noexcept;
    // 표를 다시 쓴다(restoreEnabled는 enabled — 실패는 기록하고 tableDirty_를 남긴다).
    void WriteTable(bool restoreEnabled) noexcept;
    void RecordFailure(const AssetDiagnostic& failure) noexcept;
    // Saved 기준 상대 경로의 절대 경로다.
    Result<void> AbsolutePath(StringView relative, String& out) const noexcept;

    Allocator& allocator_;
    EditorPackageSet& set_;
    platform::FileSystem& files_;
    const ProjectLayout& layout_;
    LoadingSavingSettings settings_;
    Array<AutosaveParticipant*> participants_;
    Array<AutosaveEntry> entries_;
    // 쓰지 않는 까닭(읽기 전용·미해결 import·참여자 없는 레벨·복구 결정 대기)을 Info로 남긴
    // 패키지다(id 순 — 한 번만).
    Array<AssetId> noted_;
    AssetDiagnostic lastFailure_;
    DateTime nextDue_{};
    DateTime lastInteraction_{};
    bool interacted_ = false;
    bool warned_ = false;
    // RequestNow가 켠다(쓰기를 마친 Tick·Postpone이 지운다).
    bool requested_ = false;
    bool shellBusy_ = false;
    // 표를 다시 써야 한다(바뀌었거나 지난 쓰기가 실패했다).
    bool tableDirty_ = false;
    // 표 파일을 한 번이라도 썼다(항목이 없고 쓴 적도 없으면 쓰지 않는다).
    bool tableWritten_ = false;
    // LoadRestoreTable을 불렀다.
    bool loaded_ = false;
    bool started_ = false;
    bool shutdown_ = false;
};

} // namespace rocks::editor
