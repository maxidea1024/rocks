#include <EditorBackend/Documents/AutosaveService.h>

#include <Core/AtomicFileWrite.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Time/TimeSpan.h>
#include <EditorBackend/EditorBackendLog.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>

// 열린 패키지의 자동 저장이다(Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.7절 "ST4e4b 구현
// 세부").
namespace rocks::editor {

namespace {

// 복구 표의 키다(19.7절 표 모양).
constexpr StringView AutosaveTableEnabledKey = "restoreEnabled";
constexpr StringView AutosaveTableItemsKey = "items";
constexpr StringView AutosaveTableAssetKey = "asset";
constexpr StringView AutosaveTableLogicalPathKey = "logicalPath";
constexpr StringView AutosaveTableFileKey = "autosaveFile";
constexpr StringView AutosaveTableOriginalKey = "originalFingerprint";
constexpr StringView AutosaveTableSavedAtKey = "savedAt";
// 고르지 않은 이어받은 항목 표지다(정상 종료 표에서도 다음 세션이 다시 묻는다).
constexpr StringView AutosaveTablePendingKey = "pending";
// id(36자)·시각(최대 28자) 텍스트 칸이다.
constexpr usize AutosaveFieldBytes = 64;
// 사본 상대 경로의 앞부분이다(표에서 읽은 경로가 Autosaves 밖을 가리키지 않게).
constexpr StringView AutosaveFilePrefix = "Autosaves/";
// 사본 경로에 허용하지 않는 제어 문자 범위다(첫 인쇄 가능 byte 미만과 DEL).
constexpr unsigned char AutosaveFirstPrintable = 0x20;
constexpr unsigned char AutosaveDeleteByte = 0x7f;

// 표에서 읽은 사본 상대 경로가 Autosaves 아래 패키지 파일인지다: 앞부분 "Autosaves/", 확장자
// .rasset, '\'·':'·제어 문자 없음, 빈 조각·"."·".." 조각 없음.
bool AutosaveFileIsSafe(StringView file) noexcept {
    if (!file.StartsWith(AutosaveFilePrefix, StringComparison::CaseSensitive) ||
        !file.EndsWith(EditorPackageExtension, StringComparison::CaseSensitive)) {
        return false;
    }

    const char* bytes = file.Data();
    const usize count = file.ByteCount();
    usize start = 0;
    for (usize at = 0; at <= count; ++at) {
        if (at < count) {
            const auto byte = static_cast<unsigned char>(bytes[at]);
            if (byte == '\\' || byte == ':' || byte < AutosaveFirstPrintable ||
                byte == AutosaveDeleteByte) {
                return false;
            }
        }

        if (at == count || bytes[at] == '/') {
            const StringView piece(bytes + start, at - start);
            if (piece.IsEmpty() || piece == "." || piece == "..") {
                return false;
            }

            start = at + 1;
        }
    }

    return true;
}

// 패키지의 대표 에셋이 레벨인지다(레벨 사본은 World 문서 참여자만 쓴다 — 저장 필드가 사본 모드에만
// 있다). 오류: 대표 에셋 조회 오류.
Result<bool> AutosaveIsLevel(EditorPackageSet& set, const EditorPackageInfo& info) noexcept {
    ObjectRegistry& registry = set.Registry();
    const ObjectAccessContext access = set.Access();
    auto representative = registry.FindChild(access, info.package, "");
    if (!representative) {
        return Result<bool>::Failure(representative.Error());
    }

    auto level = registry.Resolve<LevelAsset>(access, representative.Value());
    if (level) {
        return Result<bool>::Success(true);
    }

    return level.Error() == ErrorCode::TypeMismatch ? Result<bool>::Success(false)
                                                    : Result<bool>::Failure(level.Error());
}

// JSON 객체 value의 key 문자열이다(없거나 문자열이 아니면 거짓).
bool AutosaveStringField(JsonValue value, StringView key, StringView& out) noexcept {
    const JsonValue field = value.Find(key);
    if (!field.IsString()) {
        return false;
    }

    out = field.GetString();
    return true;
}

TimeSpan AutosaveSeconds(uint32 seconds) noexcept {
    // uint32 초는 늘 TimeSpan 범위 안이다.
    return TimeSpan::FromTicks(static_cast<int64>(seconds) * TimeSpan::TicksPerSecond);
}

// id의 텍스트다(로그용 — 칸 안이라 실패하지 않는다).
class AutosaveIdText final {
public:
    explicit AutosaveIdText(AssetId id) noexcept : text_(Span<char>(bytes_, AutosaveFieldBytes)) {
        (void)text_.TryAppendFormat("{}", id);
    }

    AutosaveIdText(const AutosaveIdText&) = delete;
    AutosaveIdText& operator=(const AutosaveIdText&) = delete;

    StringView View() const noexcept {
        return text_.View();
    }

private:
    char bytes_[AutosaveFieldBytes] = {};
    FixedStringBuilder text_;
};

} // namespace

AutosaveService::AutosaveService(Allocator& allocator, EditorPackageSet& set,
                                 platform::FileSystem& files, const ProjectLayout& layout,
                                 const LoadingSavingSettings& settings) noexcept
    : allocator_(allocator), set_(set), files_(files), layout_(layout), settings_(settings),
      participants_(allocator), entries_(allocator), noted_(allocator) {
}

Result<void> AutosaveService::Start(DateTime now) noexcept {
    if (started_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 복구 표를 읽지 않았으면 지난 세션 표가 있는지만 본다(있으면 다음 표 쓰기가 덮는다 — 항목이
    // 없어도, 거절한 옛 항목을 다시 묻지 않게).
    if (!loaded_) {
        String path(allocator_);
        Result<void> step = AbsolutePath(AutosaveDirectoryName, path);
        if (step) {
            step = path.TryAppend("/");
        }

        if (step) {
            step = path.TryAppend(AutosaveRestoreTableName);
        }

        if (!step) {
            return step;
        }

        bool exists = false;
        if (auto checked = files_.FileExists(path.View().Data(), path.View().ByteCount(), exists);
            !checked) {
            Log::Warning(LogEditorBackend,
                         "Whether an autosave restore table exists could not be checked ({Error}); "
                         "it is replaced at the next table write",
                         ErrorCodeName(FileErrorCode(checked)));
            exists = true;
        }

        tableWritten_ = exists;
    }

    nextDue_ = now + AutosaveSeconds(settings_.intervalMinutes * AutosaveSecondsPerMinute);
    started_ = true;
    return Result<void>::Success();
}

Result<void> AutosaveService::AddParticipant(AutosaveParticipant& participant) noexcept {
    for (AutosaveParticipant* existing : participants_) {
        if (existing == &participant) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return participants_.TryPushBack(&participant);
}

void AutosaveService::RemoveParticipant(AutosaveParticipant& participant) noexcept {
    for (usize index = 0; index < participants_.Size(); ++index) {
        if (participants_[index] == &participant) {
            (void)participants_.TryRemoveAt(index);
            return;
        }
    }
}

bool AutosaveService::IsWarningDue(DateTime now) const noexcept {
    if (!IsStarted() || !settings_.enabled) {
        return false;
    }

    return nextDue_ - now <= AutosaveSeconds(settings_.warningSeconds) && HasWork();
}

bool AutosaveService::HasWork() const noexcept {
    for (usize index = 0; index < set_.Count(); ++index) {
        const EditorPackageInfo& info = set_.At(index);
        if (!info.dirty) {
            continue;
        }

        // 옮기기만 한 패키지는 내용이 사본과 같으므로 알리지 않는다(경로는 Tick이 맞춘다).
        const AutosaveEntry* entry = FindEntry(info.id);
        if (entry != nullptr && entry->package == info.package &&
            entry->generation == info.generation) {
            continue;
        }

        auto target = FindTarget(info);
        if (!target || target.Value().wanted) {
            return true;
        }
    }

    return false;
}

Result<AutosaveService::Target>
AutosaveService::FindTarget(const EditorPackageInfo& info) const noexcept {
    Target target;
    for (AutosaveParticipant* participant : participants_) {
        if (target.owner == nullptr && participant->OwnsLevel(info.id)) {
            target.owner = participant;
        }
    }

    const AutosaveEntry* entry = FindEntry(info.id);
    if (entry != nullptr && entry->carried) {
        // 지난 세션 사본은 복구·버리기를 고를 때까지 덮지 않는다.
        target.skipped = "waiting for a restore decision on its previous autosave";
    } else if (info.readOnly) {
        target.skipped = "read-only";
    } else if (info.writeProtected) {
        target.skipped = "write-protected content";
    } else if (target.owner != nullptr) {
        // 레벨 본문은 대상이 없어도 id를 지킨다. 사본 쓰기가 의존 목록을 새로 만든 뒤
        // 판정한다(Docs/Design/AssetSystem 7.1절 33).
        target.wanted = settings_.levels;
    } else if (set_.FirstUnresolved(info) != nullptr) {
        target.skipped = "missing an import target";
    } else {
        auto level = AutosaveIsLevel(set_, info);
        if (!level) {
            return Result<Target>::Failure(level.Error());
        }

        if (level.Value()) {
            target.skipped = "a level that no level editor autosaves";
        } else {
            target.wanted = settings_.assets;
        }
    }

    return Result<Target>::Success(target);
}

bool AutosaveService::IsDue(DateTime now) const noexcept {
    return IsStarted() && settings_.enabled && (requested_ || !(now < nextDue_));
}

void AutosaveService::Postpone(DateTime now) noexcept {
    if (!IsStarted()) {
        return;
    }

    nextDue_ = now + AutosaveSeconds(settings_.intervalMinutes * AutosaveSecondsPerMinute);
    warned_ = false;
    requested_ = false;
}

void AutosaveService::RequestNow() noexcept {
    if (IsStarted()) {
        requested_ = true;
    }
}

Result<void> AutosaveService::CarriedEntries(Array<const AutosaveEntry*>& out) const noexcept {
    out.Clear();
    for (const AutosaveEntry& entry : entries_) {
        if (!entry.carried) {
            continue;
        }

        if (auto pushed = out.TryPushBack(&entry); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

const AutosaveEntry* AutosaveService::FindEntry(AssetId id) const noexcept {
    bool found = false;
    const usize at = LowerBound(id, found);
    return found ? &entries_[at] : nullptr;
}

usize AutosaveService::LowerBound(AssetId id, bool& found) const noexcept {
    const usize at =
        algo::LowerBound(entries_.View(), id, [](const AutosaveEntry& entry, AssetId key) noexcept {
            return GuidLess(entry.asset.value, key.value);
        });
    found = at < entries_.Size() && entries_[at].asset == id;
    return at;
}

Result<AutosaveTickResult> AutosaveService::Tick(DateTime now) noexcept {
    using Out = AutosaveTickResult;
    if (!IsStarted()) {
        return Result<Out>::Failure(ErrorCode::NotReady);
    }

    // 되돌린 재임포트의 출력이 지금 쓰이는지를 먼저 맞춘다. 실패하면 모두 dirty로 남으므로 사본이
    // 빠지지 않는다.
    (void)set_.SyncReferences();

    // 1. 정리: 닫혔거나 dirty가 아닌 패키지(저장·깨끗한 상태로 undo)의 항목과 사본을 지운다.
    bool cleaned = false;
    for (usize index = entries_.Size(); index > 0; --index) {
        const AutosaveEntry& entry = entries_[index - 1];
        if (entry.carried) {
            continue;
        }

        const EditorPackageInfo* info = set_.Find(entry.asset);
        if (info != nullptr && info->dirty) {
            continue;
        }

        // 지우지 못하면 항목을 남긴다(다음 Tick이 다시 지운다 — 표에 없는 고아 사본이 생기지 않게).
        if (!DeleteCopy(entry.autosaveFile.View())) {
            continue;
        }

        (void)entries_.TryRemoveAt(index - 1);
        cleaned = true;
    }

    if (cleaned) {
        tableDirty_ = true;
        WriteTable(true);
    }

    // 2. 꺼짐·마감.
    Out result;
    if (!settings_.enabled) {
        result.state = AutosaveTickState::Disabled;
        return Result<Out>::Success(result);
    }

    if (now < nextDue_ && !requested_) {
        result.state = AutosaveTickState::NotDue;
        return Result<Out>::Success(result);
    }

    // 3. 미룸(마감은 그대로).
    bool blocked = shellBusy_;
    for (AutosaveParticipant* participant : participants_) {
        blocked = blocked || participant->AutosaveBlocked();
    }

    if (blocked) {
        result.state = AutosaveTickState::DeferredBusy;
        return Result<Out>::Success(result);
    }

    if (!warned_ && !requested_ && interacted_ &&
        now - lastInteraction_ < AutosaveSeconds(settings_.interactionDelaySeconds)) {
        result.state = AutosaveTickState::DeferredInteraction;
        return Result<Out>::Success(result);
    }

    // 4. 쓰기. 쓸 후보(dirty 패키지 id)를 먼저 떠 두고 항목마다 다시 찾는다 — 레벨 사본 쓰기는 의존
    // 패키지를 열 수 있다(SaveLevel과 같은 부수 효과, 이번 Tick에 연 패키지는 깨끗해 대상이
    // 아니다). 사본 쓰기가 열린 패키지를 닫으면 계약 위반이라 Fatal이다(WriteCopy·WriteLevelCopy
    // 계약). 항목이 바뀌면 그 자리에서 tableDirty_를 켠다(뒤에서 할당 실패로 돌아가도 다음 표
    // 쓰기가 반영한다).
    Array<AssetId> candidates(allocator_);
    for (usize index = 0; index < set_.Count(); ++index) {
        if (set_.At(index).dirty) {
            if (auto pushed = candidates.TryPushBack(set_.At(index).id); !pushed) {
                return Result<Out>::Failure(pushed.Error());
            }
        }
    }

    const auto checkNoneClosed = [&]() noexcept {
        for (AssetId id : candidates) {
            if (set_.Find(id) == nullptr) {
                Log::Fatal(LogEditorBackend,
                           "An autosave copy write closed an open package; WriteCopy and "
                           "WriteLevelCopy must not close packages");
            }
        }
    };

    for (AssetId candidate : candidates) {
        const EditorPackageInfo* found = set_.Find(candidate);
        if (found == nullptr || !found->dirty) {
            continue;
        }

        const EditorPackageInfo& info = *found;

        const AutosaveEntry* entry = FindEntry(info.id);
        auto target = FindTarget(info);
        if (!target) {
            return Result<Out>::Failure(target.Error());
        }

        if (!target.Value().skipped.IsEmpty()) {
            if (auto noted = NoteOnce(info.id, target.Value().skipped); !noted) {
                return Result<Out>::Failure(noted.Error());
            }

            continue;
        }

        if (!target.Value().wanted) {
            continue;
        }

        String logical(allocator_);
        String relative(allocator_);
        auto planned = PlanCopy(info, logical, relative);
        if (!planned) {
            return Result<Out>::Failure(planned.Error());
        }

        if (!planned.Value()) {
            ++result.failed;
            continue;
        }

        if (entry != nullptr && entry->package == info.package &&
            entry->generation == info.generation && entry->autosaveFile.View() == relative.View()) {
            continue;
        }

        auto written = WritePackage(info, target.Value().owner, logical, relative, now);
        if (!written) {
            return Result<Out>::Failure(written.Error());
        }

        checkNoneClosed();

        if (written.Value()) {
            ++result.written;
        } else {
            ++result.failed;
        }
    }

    WriteTable(true);

    nextDue_ = now + AutosaveSeconds(settings_.intervalMinutes * AutosaveSecondsPerMinute);
    warned_ = false;
    requested_ = false;
    result.state = AutosaveTickState::Ran;
    return Result<Out>::Success(result);
}

Result<void> AutosaveService::NoteOnce(AssetId id, StringView reason) noexcept {
    const usize at = algo::LowerBound(noted_.View(), id, [](AssetId left, AssetId right) noexcept {
        return GuidLess(left.value, right.value);
    });
    if (at < noted_.Size() && noted_[at] == id) {
        return Result<void>::Success();
    }

    if (auto inserted = noted_.TryInsert(id, at); !inserted) {
        return inserted;
    }

    const AutosaveIdText text(id);
    Log::Info(LogEditorBackend, "Package {Asset} is not autosaved because it is {Reason}",
              text.View(), reason);
    return Result<void>::Success();
}

Result<bool> AutosaveService::PlanCopy(const EditorPackageInfo& info, String& logical,
                                       String& relative) noexcept {
    // 논리 경로: 새 패키지는 그 경로, 저장된 패키지는 파일 이름에서 만든다.
    if (info.unsaved) {
        if (auto assigned = logical.TryAssign(info.logicalPath.View()); !assigned) {
            return Result<bool>::Failure(assigned.Error());
        }
    } else {
        auto made = layout_.TryMakeLogicalPath(info.mount, info.fileName.View());
        if (!made) {
            if (made.Error() == ErrorCode::OutOfMemory) {
                return Result<bool>::Failure(made.Error());
            }

            AssetDiagnostic failure;
            failure.code = AssetDiagnosticCode::InvalidPath;
            failure.error = made.Error();
            failure.asset = info.id;
            RecordFailure(failure);
            const AutosaveIdText id(info.id);
            Log::Warning(LogEditorBackend,
                         "Autosave of package {Asset} failed: its path is invalid ({Error})",
                         id.View(), ErrorCodeName(made.Error()));
            return Result<bool>::Success(false);
        }

        if (auto assigned = logical.TryAssign(made.Value().Text()); !assigned) {
            return Result<bool>::Failure(assigned.Error());
        }
    }

    // 사본 이름: "Autosaves<논리 경로>.<id>.rasset"(id로 다른 패키지의 사본과 겹치지 않는다).
    const AutosaveIdText id(info.id);
    Result<void> step = relative.TryAssign(AutosaveDirectoryName);
    if (step) {
        step = relative.TryAppend(logical.View());
    }

    if (step) {
        step = relative.TryAppend(".");
    }

    if (step) {
        step = relative.TryAppend(id.View());
    }

    if (step) {
        step = relative.TryAppend(EditorPackageExtension);
    }

    if (!step) {
        return Result<bool>::Failure(step.Error());
    }

    return Result<bool>::Success(true);
}

Result<bool> AutosaveService::WritePackage(const EditorPackageInfo& info,
                                           AutosaveParticipant* owner, String& logical,
                                           String& relative, DateTime now) noexcept {
    // 콜백(WriteLevelCopy)이 계약을 어겨 집합을 바꾸면 info가 매달린다 — 쓸 값을 먼저
    // 복사한다(호출자가 그 뒤 Fatal).
    const AssetId asset = info.id;
    const ObjectHandle package = info.package;
    const uint64 generation = info.generation;
    const PackageFingerprint fingerprint = info.fingerprint;
    // 파일이 사라진 패키지(missing)는 새 패키지처럼 복구한다(지문은 사라진 파일의 것이라 맞을 수
    // 없다 — 색인에 그 id가 없을 때 OpenFromCopy의 새 패키지 분기).
    const bool hasOriginal = !info.unsaved && !info.missing;
    const AutosaveIdText id(asset);
    auto fail = [&](const AssetDiagnostic& failure) noexcept {
        RecordFailure(failure);
        Log::Warning(LogEditorBackend, "Autosave of package {Asset} failed ({Code}, {Error})",
                     id.View(), AssetDiagnosticName(failure.code), ErrorCodeName(failure.error));
        return Result<bool>::Success(false);
    };

    String absolute(allocator_);
    if (auto made = AbsolutePath(relative.View(), absolute); !made) {
        return Result<bool>::Failure(made.Error());
    }

    AssetDiagnostic failure;
    Array<EditorWarning> warnings(allocator_);
    const Result<void> copied =
        owner != nullptr ? owner->WriteLevelCopy(asset, absolute.View(), &failure)
                         : set_.WriteCopy(asset, absolute.View(), nullptr, &warnings, &failure);
    if (!copied) {
        if (copied.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(copied.Error());
        }

        if (failure.code == AssetDiagnosticCode::None && failure.error == ErrorCode::None) {
            failure.error = copied.Error();
            failure.asset = asset;
        }

        return fail(failure);
    }

    for (const EditorWarning& warning : warnings) {
        Log::Info(LogEditorBackend, "Autosave of package {Asset} reported {Code}", id.View(),
                  AssetDiagnosticName(warning.diagnostic.code));
    }

    // 항목 갱신: 경로가 바뀌었으면(Relocate) 옛 사본을 지운다(이름에 id가 있어 남의 사본이 아니다).
    bool found = false;
    const usize at = LowerBound(asset, found);
    if (!found) {
        if (auto inserted = entries_.TryEmplaceAt(at, allocator_); !inserted) {
            return Result<bool>::Failure(inserted.Error());
        }
    } else if (!(entries_[at].autosaveFile.View() == relative.View())) {
        (void)DeleteCopy(entries_[at].autosaveFile.View());
    }

    tableDirty_ = true;
    AutosaveEntry& entry = entries_[at];
    entry.asset = asset;
    entry.package = package;
    entry.generation = generation;
    entry.logicalPath = Move(logical);
    entry.autosaveFile = Move(relative);
    entry.original = fingerprint;
    entry.hasOriginal = hasOriginal;
    entry.savedAt = now;
    entry.carried = false;
    return Result<bool>::Success(true);
}

Result<void> AutosaveService::ForgetPackage(AssetId id) noexcept {
    if (!IsStarted()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 이어받은 항목은 복구·버리기 결정 전이다(Discard만 지운다 — 같은 id 패키지를 그냥 열어
    // 버리고 닫아도 지난 세션 사본은 남는다).
    bool found = false;
    const usize at = LowerBound(id, found);
    if (!found || entries_[at].carried) {
        return Result<void>::Success();
    }

    // 지우지 못하면 항목을 남긴다(정리 단계가 다시 지운다).
    if (!DeleteCopy(entries_[at].autosaveFile.View())) {
        return Result<void>::Success();
    }

    (void)entries_.TryRemoveAt(at);
    tableDirty_ = true;
    WriteTable(true);
    return Result<void>::Success();
}

Result<bool> AutosaveService::LoadRestoreTable() noexcept {
    if (started_ || loaded_) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    loaded_ = true;
    Array<uint8> bytes(allocator_);
    bool exists = false;
    auto read = ReadTableFile(bytes, exists);
    if (read && !exists) {
        return Result<bool>::Success(false);
    }

    // 파일이 있다 — 다음 표 쓰기가 덮는다(항목이 없어도).
    tableWritten_ = exists || !read;
    Array<AutosaveEntry> loaded(allocator_);
    Array<bool> pending(allocator_);
    bool enabled = false;
    if (read) {
        read = ParseTable(bytes.View(), loaded, pending, enabled);
    }

    if (!read) {
        if (read.Error() != ErrorCode::OutOfMemory) {
            AssetDiagnostic failure;
            failure.error = read.Error();
            RecordFailure(failure);
            Log::Warning(LogEditorBackend,
                         "The autosave restore table could not be read ({Error}); no package is "
                         "offered for restore",
                         ErrorCodeName(read.Error()));
        }

        return Result<bool>::Failure(read.Error());
    }

    if (enabled) {
        entries_ = Move(loaded);
        return Result<bool>::Success(!entries_.IsEmpty());
    }

    // 정상 종료가 남긴 사본은 복구하지 않는다 — 지난 세션이 고르지 않은 이어받은 항목(pending)만
    // 남기고 나머지 사본을 지운 뒤 표를 다시 쓴다.
    for (usize index = loaded.Size(); index > 0; --index) {
        if (pending[index - 1]) {
            continue;
        }

        (void)DeleteCopy(loaded[index - 1].autosaveFile.View());
        (void)loaded.TryRemoveAt(index - 1);
    }

    entries_ = Move(loaded);
    tableDirty_ = true;
    WriteTable(true);
    return Result<bool>::Success(!entries_.IsEmpty());
}

Result<void> AutosaveService::ReadTableFile(Array<uint8>& bytes, bool& exists) const noexcept {
    exists = false;
    String path(allocator_);
    Result<void> step = AbsolutePath(AutosaveDirectoryName, path);
    if (step) {
        step = path.TryAppend("/");
    }

    if (step) {
        step = path.TryAppend(AutosaveRestoreTableName);
    }

    if (!step) {
        return step;
    }

    platform::File file;
    if (auto opened = file.Open(files_, path.View().Data(), path.View().ByteCount(),
                                platform::FileOpenMode::ReadExisting);
        !opened) {
        const ErrorCode error = FileErrorCode(opened);
        return error == ErrorCode::NotFound ? Result<void>::Success()
                                            : Result<void>::Failure(error);
    }

    exists = true;
    uint64 size = 0;
    ErrorCode error = ErrorCode::None;
    if (auto sized = file.Size(size); !sized) {
        error = FileErrorCode(sized);
    } else if (size > AutosaveMaxRestoreTableBytes) {
        error = ErrorCode::CorruptData;
    } else if (auto resized = bytes.TryResize(static_cast<usize>(size)); !resized) {
        error = resized.Error();
    } else if (auto transfer = file.ReadExact(bytes.Data(), bytes.Size()); !transfer.status) {
        error = FileErrorCode(transfer.status);
    }

    const platform::FileStatus closed = file.Close();
    if (error == ErrorCode::None && !closed) {
        error = FileErrorCode(closed);
    }

    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

Result<void> AutosaveService::ParseTable(Span<const uint8> bytes, Array<AutosaveEntry>& entries,
                                         Array<bool>& pending, bool& enabled) const noexcept {
    const auto corrupt = []() noexcept { return Result<void>::Failure(ErrorCode::CorruptData); };
    JsonDocument document(allocator_);
    const JsonError parsed =
        document.Parse(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));
    if (!parsed.Succeeded()) {
        return parsed.code == JsonErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : corrupt();
    }

    const JsonValue root = document.Root();
    const JsonValue flag = root.Find(AutosaveTableEnabledKey);
    const JsonValue items = root.Find(AutosaveTableItemsKey);
    if (!root.IsObject() || !flag.IsBool() || !items.IsArray()) {
        return corrupt();
    }

    enabled = flag.GetBool();
    for (usize index = 0; index < items.Size(); ++index) {
        const JsonValue item = items.At(index);
        StringView assetText;
        StringView logicalText;
        StringView fileText;
        StringView originalText;
        StringView savedText;
        if (!item.IsObject() || !AutosaveStringField(item, AutosaveTableAssetKey, assetText) ||
            !AutosaveStringField(item, AutosaveTableLogicalPathKey, logicalText) ||
            !AutosaveStringField(item, AutosaveTableFileKey, fileText) ||
            !AutosaveStringField(item, AutosaveTableOriginalKey, originalText) ||
            !AutosaveStringField(item, AutosaveTableSavedAtKey, savedText) ||
            !AutosaveFileIsSafe(fileText) || !item.Find(AutosaveTablePendingKey).IsBool()) {
            return corrupt();
        }

        // 서로 다른 항목이 같은 사본을 가리키면 한 항목의 버리기가 다른 항목의 사본을 지운다.
        for (const AutosaveEntry& existing : entries) {
            if (existing.autosaveFile.View() == fileText) {
                return corrupt();
            }
        }

        auto asset = AssetId::TryParse(assetText);
        auto savedAt = TryParseIso8601(savedText);
        auto logical = ParseLogicalPath(allocator_, logicalText);
        if (!logical && logical.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(logical.Error());
        }

        if (!asset || asset.Value().IsNull() || !savedAt || !logical) {
            return corrupt();
        }

        PackageFingerprint original{};
        const bool hasOriginal = !originalText.IsEmpty();
        if (hasOriginal) {
            auto digest = ContentHash::ParseHex(originalText);
            if (!digest) {
                return corrupt();
            }

            original.digest = digest.Value();
        }

        const usize at = algo::LowerBound(entries.View(), asset.Value(),
                                          [](const AutosaveEntry& entry, AssetId key) noexcept {
                                              return GuidLess(entry.asset.value, key.value);
                                          });
        if (at < entries.Size() && entries[at].asset == asset.Value()) {
            return corrupt();
        }

        auto made = entries.TryEmplaceAt(at, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto marked = pending.TryInsert(item.Find(AutosaveTablePendingKey).GetBool(), at);
            !marked) {
            return marked;
        }

        AutosaveEntry& entry = *made.Value();
        entry.asset = asset.Value();
        entry.original = original;
        entry.hasOriginal = hasOriginal;
        entry.savedAt = savedAt.Value();
        entry.carried = true;
        if (auto assigned = entry.logicalPath.TryAssign(logical.Value().Text()); !assigned) {
            return assigned;
        }

        if (auto assigned = entry.autosaveFile.TryAssign(fileText); !assigned) {
            return assigned;
        }
    }

    return Result<void>::Success();
}

Result<void> AutosaveService::OpenCarried(const AutosaveEntry& entry,
                                          AssetDiagnostic& failure) noexcept {
    auto logical = ParseLogicalPath(allocator_, entry.logicalPath.View());
    if (!logical) {
        failure = AssetDiagnostic{};
        failure.code = AssetDiagnosticCode::InvalidPath;
        failure.error = logical.Error();
        failure.asset = entry.asset;
        return Result<void>::Failure(logical.Error());
    }

    String path(allocator_);
    if (auto made = AbsolutePath(entry.autosaveFile.View(), path); !made) {
        failure = AssetDiagnostic{};
        failure.error = made.Error();
        failure.asset = entry.asset;
        return made;
    }

    Array<EditorWarning> warnings(allocator_);
    failure = AssetDiagnostic{};
    auto opened =
        set_.OpenFromCopy(entry.asset, path.View(), logical.Value(),
                          entry.hasOriginal ? &entry.original : nullptr, &warnings, &failure);
    if (!opened) {
        if (failure.error == ErrorCode::None) {
            failure.error = opened.Error();
            failure.asset = entry.asset;
        }

        return Result<void>::Failure(opened.Error());
    }

    const AutosaveIdText id(entry.asset);
    for (const EditorWarning& warning : warnings) {
        Log::Info(LogEditorBackend, "Restoring package {Asset} reported {Code}", id.View(),
                  AssetDiagnosticName(warning.diagnostic.code));
    }

    return Result<void>::Success();
}

Result<void> AutosaveService::Restore(Span<const AssetId> ids,
                                      Array<AutosaveRestoreOutcome>& outcomes) noexcept {
    if (shutdown_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    outcomes.Clear();
    if (auto reserved = outcomes.TryReserve(ids.Size()); !reserved) {
        return reserved;
    }

    // 열 순서: 원래 파일이 있던 항목 먼저, 새 패키지 다음, 각각 id 순.
    Array<usize> order(allocator_);
    if (auto reserved = order.TryReserve(ids.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < ids.Size(); ++index) {
        AutosaveRestoreOutcome outcome;
        outcome.asset = ids[index];
        const AutosaveEntry* entry = FindEntry(ids[index]);
        if (entry == nullptr || !entry->carried) {
            outcome.error = ErrorCode::NotFound;
        } else if (set_.Find(ids[index]) != nullptr) {
            outcome.error = ErrorCode::AlreadyExists;
        } else {
            (void)order.TryPushBack(index);
        }

        (void)outcomes.TryPushBack(outcome);
    }

    algo::Sort(order.View(), [&](usize left, usize right) noexcept {
        const AutosaveEntry& a = *FindEntry(ids[left]);
        const AutosaveEntry& b = *FindEntry(ids[right]);
        if (a.hasOriginal != b.hasOriginal) {
            return a.hasOriginal;
        }

        return GuidLess(a.asset.value, b.asset.value);
    });

    Array<usize> opened(allocator_);
    if (auto reserved = opened.TryReserve(order.Size()); !reserved) {
        return reserved;
    }

    for (usize index : order) {
        AutosaveRestoreOutcome& outcome = outcomes[index];
        // 같은 id가 두 번 오면 둘째는 첫째가 연 뒤라 AlreadyExists다.
        if (set_.Find(outcome.asset) != nullptr) {
            outcome.error = ErrorCode::AlreadyExists;
            continue;
        }

        auto restored = OpenCarried(*FindEntry(outcome.asset), outcome.failure);
        if (!restored) {
            if (restored.Error() == ErrorCode::OutOfMemory) {
                return restored;
            }

            outcome.error = restored.Error();
            continue;
        }

        (void)opened.TryPushBack(index);
    }

    // 다시 열기: 연 항목 중 미해결 import 대상이 이번에 연 다른 항목이면, 연 항목을 모두
    // 닫고(참조하는 쪽부터) 묶음 안 의존 순서(대상 먼저)로 다시 연다 — 대상이 이제 열려 있어
    // 해석된다. 어떤 항목이 대상을 이미 해석해 참조하면 대상의 닫기가 ReferencedBy로 막히므로
    // 일부만 닫고 다시 열 수 없다. 순서가 정해지지 않는 나머지(순환)는 처음 연 순서로 열고 Info
    // 로그를 남긴다.
    const usize count = opened.Size();
    const auto indexOf = [&](AssetId target) noexcept {
        for (usize at = 0; at < count; ++at) {
            if (outcomes[opened[at]].asset == target) {
                return at;
            }
        }

        return count;
    };
    const auto live = [&](usize at) noexcept {
        return outcomes[opened[at]].error == ErrorCode::None &&
               set_.Find(outcomes[opened[at]].asset) != nullptr;
    };
    const auto waits = [&](usize at) noexcept {
        const EditorPackageInfo* info = set_.Find(outcomes[opened[at]].asset);
        if (info == nullptr) {
            return false;
        }

        for (const PackageUnresolvedImport& missing : info->openUnresolved) {
            const usize target = indexOf(missing.target);
            if (target < count && live(target)) {
                return true;
            }
        }

        return false;
    };

    bool anyWaiting = false;
    for (usize at = 0; at < count && !anyWaiting; ++at) {
        anyWaiting = live(at) && waits(at);
    }

    if (anyWaiting) {
        // depends[i * count + j]: 항목 i가 항목 j를 import한다(미해결·해석 모두).
        Array<bool> depends(allocator_);
        Array<bool> closed(allocator_);
        Array<AssetId> referencers(allocator_);
        if (auto sized = depends.TryResize(count * count); !sized) {
            return sized;
        }

        if (auto sized = closed.TryResize(count); !sized) {
            return sized;
        }

        for (usize at = 0; at < count; ++at) {
            closed[at] = false;
            for (usize other = 0; other < count; ++other) {
                depends[at * count + other] = false;
            }
        }

        for (usize at = 0; at < count; ++at) {
            if (!live(at)) {
                continue;
            }

            const AssetId asset = outcomes[opened[at]].asset;
            for (const PackageUnresolvedImport& missing : set_.Find(asset)->openUnresolved) {
                const usize target = indexOf(missing.target);
                if (target < count && target != at) {
                    depends[at * count + target] = true;
                }
            }

            auto listed = set_.Referencers(asset, referencers);
            if (!listed) {
                if (listed.Error() == ErrorCode::OutOfMemory) {
                    return listed;
                }

                continue;
            }

            for (AssetId referencer : referencers) {
                const usize source = indexOf(referencer);
                if (source < count && source != at) {
                    depends[source * count + at] = true;
                }
            }
        }

        // 닫기: 참조하는 쪽부터 — 막힌 항목은 다음 회차에 다시 시도한다.
        for (bool progressed = true; progressed;) {
            progressed = false;
            for (usize at = 0; at < count; ++at) {
                if (closed[at] || !live(at)) {
                    continue;
                }

                AssetDiagnostic closing;
                if (set_.Close(outcomes[opened[at]].asset, &closing)) {
                    closed[at] = true;
                    progressed = true;
                }
            }
        }

        // 다시 열기: 닫은 항목 중 아직 열지 않은 대상이 없는 것부터(대상 먼저), 없으면(순환) 첫
        // 항목.
        for (;;) {
            usize next = count;
            usize fallback = count;
            for (usize at = 0; at < count && next == count; ++at) {
                if (!closed[at]) {
                    continue;
                }

                if (fallback == count) {
                    fallback = at;
                }

                bool ready = true;
                for (usize target = 0; target < count && ready; ++target) {
                    ready = !(depends[at * count + target] && closed[target]);
                }

                if (ready) {
                    next = at;
                }
            }

            if (next == count) {
                next = fallback;
            }

            if (next == count) {
                break;
            }

            closed[next] = false;
            AutosaveRestoreOutcome& outcome = outcomes[opened[next]];
            auto reopened = OpenCarried(*FindEntry(outcome.asset), outcome.failure);
            if (!reopened) {
                if (reopened.Error() == ErrorCode::OutOfMemory) {
                    return reopened;
                }

                outcome.error = reopened.Error();
            }
        }
    }

    for (usize at = 0; at < count; ++at) {
        if (live(at) && waits(at)) {
            const AutosaveIdText id(outcomes[opened[at]].asset);
            Log::Info(LogEditorBackend,
                      "Restored package {Asset} keeps an unresolved import of another restored "
                      "package (an import cycle among restored packages, or a package that could "
                      "not be closed for reopening)",
                      id.View());
        }
    }

    // 성공한 항목은 열린 패키지의 자동 저장 항목이 된다(사본 = 지금 내용).
    for (usize index : opened) {
        const AutosaveRestoreOutcome& outcome = outcomes[index];
        const EditorPackageInfo* info = set_.Find(outcome.asset);
        if (outcome.error != ErrorCode::None || info == nullptr) {
            continue;
        }

        bool found = false;
        AutosaveEntry& entry = entries_[LowerBound(outcome.asset, found)];
        entry.carried = false;
        entry.package = info->package;
        entry.generation = info->generation;
    }

    return Result<void>::Success();
}

Result<uint32> AutosaveService::Discard(Span<const AssetId> ids) noexcept {
    if (shutdown_) {
        return Result<uint32>::Failure(ErrorCode::NotReady);
    }

    uint32 kept = 0;
    bool changed = false;
    for (AssetId id : ids) {
        bool found = false;
        const usize at = LowerBound(id, found);
        if (!found || !entries_[at].carried) {
            continue;
        }

        if (!DeleteCopy(entries_[at].autosaveFile.View())) {
            ++kept;
            continue;
        }

        (void)entries_.TryRemoveAt(at);
        changed = true;
    }

    if (changed) {
        tableDirty_ = true;
        WriteTable(true);
    }

    return Result<uint32>::Success(kept);
}

Result<void> AutosaveService::Shutdown(bool clean) noexcept {
    if (!IsStarted()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    tableDirty_ = true;
    WriteTable(!clean);
    shutdown_ = true;
    return Result<void>::Success();
}

bool AutosaveService::DeleteCopy(StringView relative) noexcept {
    String path(allocator_);
    if (auto made = AbsolutePath(relative, path); !made) {
        AssetDiagnostic failure;
        failure.error = made.Error();
        RecordFailure(failure);
        Log::Warning(LogEditorBackend, "An autosave copy could not be removed ({Error})",
                     ErrorCodeName(made.Error()));
        return false;
    }

    const platform::FileStatus deleted = files_.Delete(path.View().Data(), path.View().ByteCount());
    if (!deleted && FileErrorCode(deleted) != ErrorCode::NotFound) {
        AssetDiagnostic failure;
        failure.error = FileErrorCode(deleted);
        RecordFailure(failure);
        Log::Warning(LogEditorBackend, "Autosave copy {Path} could not be removed ({Error})",
                     relative, ErrorCodeName(failure.error));
        return false;
    }

    return true;
}

void AutosaveService::WriteTable(bool restoreEnabled) noexcept {
    if (!tableDirty_) {
        return;
    }

    if (entries_.IsEmpty() && !tableWritten_) {
        tableDirty_ = false;
        return;
    }

    auto report = [&](ErrorCode error) noexcept {
        AssetDiagnostic failure;
        failure.error = error;
        RecordFailure(failure);
        Log::Warning(LogEditorBackend, "The autosave restore table could not be written ({Error})",
                     ErrorCodeName(error));
    };

    // writer는 첫 오류 뒤로 모든 호출이 실패하므로 Finish 하나만 본다(Core JsonWriter).
    StringBuilder<1024> text(allocator_);
    JsonWriter writer(text);
    (void)writer.BeginObject();
    (void)writer.Key(AutosaveTableEnabledKey);
    (void)writer.Bool(restoreEnabled);
    (void)writer.Key(AutosaveTableItemsKey);
    (void)writer.BeginArray();
    char fieldBytes[AutosaveFieldBytes];
    FixedStringBuilder field(Span<char>(fieldBytes, AutosaveFieldBytes));
    for (const AutosaveEntry& entry : entries_) {
        (void)writer.BeginObject();
        (void)writer.Key(AutosaveTableAssetKey);
        field.Clear();
        (void)field.TryAppendFormat("{}", entry.asset);
        (void)writer.String(field.View());
        (void)writer.Key(AutosaveTableLogicalPathKey);
        (void)writer.String(entry.logicalPath.View());
        (void)writer.Key(AutosaveTableFileKey);
        (void)writer.String(entry.autosaveFile.View());
        (void)writer.Key(AutosaveTableOriginalKey);
        if (entry.hasOriginal) {
            char hex[ContentHash::HexBytes + 1];
            entry.original.digest.ToHex(hex);
            (void)writer.String(StringView(hex, ContentHash::HexBytes));
        } else {
            (void)writer.String(StringView());
        }

        (void)writer.Key(AutosaveTableSavedAtKey);
        field.Clear();
        (void)field.TryAppendFormat("{}", entry.savedAt);
        (void)writer.String(field.View());
        (void)writer.Key(AutosaveTablePendingKey);
        (void)writer.Bool(entry.carried);
        (void)writer.EndObject();
    }

    (void)writer.EndArray();
    (void)writer.EndObject();
    if (auto finished = writer.Finish(); !finished) {
        report(finished.Error());
        return;
    }

    String directory(allocator_);
    if (auto made = AbsolutePath(AutosaveDirectoryName, directory); !made) {
        report(made.Error());
        return;
    }

    const Span<const uint8> bytes(reinterpret_cast<const uint8*>(text.View().Data()),
                                  text.View().ByteCount());
    auto written =
        WriteFileAtomically(files_, allocator_, directory.View(), AutosaveRestoreTableName, bytes);
    if (!written) {
        report(written.Error());
        return;
    }

    if (written.Value().notDurable) {
        Log::Info(LogEditorBackend,
                  "The autosave restore table was replaced but the directory sync was not "
                  "confirmed");
    }

    tableWritten_ = true;
    tableDirty_ = false;
}

void AutosaveService::RecordFailure(const AssetDiagnostic& failure) noexcept {
    lastFailure_ = failure;
}

Result<void> AutosaveService::AbsolutePath(StringView relative, String& out) const noexcept {
    Result<void> step = out.TryAssign(layout_.SavedDirectory());
    if (step) {
        step = out.TryAppend("/");
    }

    if (step) {
        step = out.TryAppend(relative);
    }

    return step;
}

} // namespace rocks::editor
