#include <EditorBackend/Documents/AutosaveService.h>

#include <AssetDatabase/AtomicFileWrite.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Time/TimeSpan.h>
#include <EditorBackend/EditorBackendLog.h>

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
// id(36자)·시각(최대 28자) 텍스트 칸이다.
constexpr usize AutosaveFieldBytes = 64;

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
                                 const AutosaveSettings& settings) noexcept
    : allocator_(allocator), set_(set), files_(files), layout_(layout), settings_(settings),
      participants_(allocator), entries_(allocator), noted_(allocator) {
}

Result<void> AutosaveService::Start(DateTime now) noexcept {
    if (started_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    nextDue_ = now + AutosaveSeconds(settings_.intervalSeconds);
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

    return nextDue_ - now <= AutosaveSeconds(settings_.warningSeconds);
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

        DeleteCopy(entry.autosaveFile.View());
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

    if (now < nextDue_) {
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

    if (!warned_ && interacted_ &&
        now - lastInteraction_ < AutosaveSeconds(settings_.interactionDelaySeconds)) {
        result.state = AutosaveTickState::DeferredInteraction;
        return Result<Out>::Success(result);
    }

    // 4. 쓰기. 사본 쓰기는 집합을 바꾸지 않으므로(WriteCopy·WriteLevelCopy 계약) 순회 중 정보가
    // 그대로다.
    bool changed = false;
    for (usize index = 0; index < set_.Count(); ++index) {
        const EditorPackageInfo& info = set_.At(index);
        if (!info.dirty) {
            continue;
        }

        if (const AutosaveEntry* entry = FindEntry(info.id);
            entry != nullptr && !entry->carried && entry->generation == info.generation) {
            continue;
        }

        if (info.readOnly || !info.unresolved.IsEmpty()) {
            bool noted = false;
            const usize at =
                algo::LowerBound(noted_.View(), info.id, [](AssetId left, AssetId right) noexcept {
                    return GuidLess(left.value, right.value);
                });
            noted = at < noted_.Size() && noted_[at] == info.id;
            if (!noted) {
                if (auto inserted = noted_.TryInsert(info.id, at); !inserted) {
                    return Result<Out>::Failure(inserted.Error());
                }

                const AutosaveIdText id(info.id);
                Log::Info(LogEditorBackend,
                          "Package {Asset} is not autosaved because it is {Reason}", id.View(),
                          info.readOnly ? StringView("read-only")
                                        : StringView("missing an import target"));
            }

            continue;
        }

        bool level = false;
        for (AutosaveParticipant* participant : participants_) {
            level = level || participant->OwnsLevel(info.id);
        }

        if (level ? !settings_.levels : !settings_.assets) {
            continue;
        }

        auto written = WritePackage(info, now);
        if (!written) {
            return Result<Out>::Failure(written.Error());
        }

        if (written.Value()) {
            ++result.written;
            changed = true;
        } else {
            ++result.failed;
        }
    }

    if (changed || tableDirty_) {
        tableDirty_ = true;
        WriteTable(true);
    }

    nextDue_ = now + AutosaveSeconds(settings_.intervalSeconds);
    warned_ = false;
    result.state = AutosaveTickState::Ran;
    return Result<Out>::Success(result);
}

Result<bool> AutosaveService::WritePackage(const EditorPackageInfo& info, DateTime now) noexcept {
    const AutosaveIdText id(info.id);
    auto fail = [&](const AssetDiagnostic& failure) noexcept {
        RecordFailure(failure);
        Log::Warning(LogEditorBackend, "Autosave of package {Asset} failed ({Code}, {Error})",
                     id.View(), AssetDiagnosticName(failure.code), ErrorCodeName(failure.error));
        return Result<bool>::Success(false);
    };

    // 논리 경로: 새 패키지는 그 경로, 저장된 패키지는 파일 이름에서 만든다.
    String logical(allocator_);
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
            return fail(failure);
        }

        if (auto assigned = logical.TryAssign(made.Value().Text()); !assigned) {
            return Result<bool>::Failure(assigned.Error());
        }
    }

    String relative(allocator_);
    String absolute(allocator_);
    Result<void> step = relative.TryAssign(AutosaveDirectoryName);
    if (step) {
        step = relative.TryAppend(logical.View());
    }

    if (step) {
        step = relative.TryAppend(EditorPackageExtension);
    }

    if (step) {
        step = AbsolutePath(relative.View(), absolute);
    }

    if (!step) {
        return Result<bool>::Failure(step.Error());
    }

    AutosaveParticipant* owner = nullptr;
    for (AutosaveParticipant* participant : participants_) {
        if (owner == nullptr && participant->OwnsLevel(info.id)) {
            owner = participant;
        }
    }

    AssetDiagnostic failure;
    Array<EditorWarning> warnings(allocator_);
    const Result<void> copied =
        owner != nullptr ? owner->WriteLevelCopy(info.id, absolute.View(), &failure)
                         : set_.WriteCopy(info.id, absolute.View(), nullptr, &warnings, &failure);
    if (!copied) {
        if (copied.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(copied.Error());
        }

        if (failure.code == AssetDiagnosticCode::None && failure.error == ErrorCode::None) {
            failure.error = copied.Error();
            failure.asset = info.id;
        }

        return fail(failure);
    }

    for (const EditorWarning& warning : warnings) {
        Log::Info(LogEditorBackend, "Autosave of package {Asset} reported {Code}", id.View(),
                  AssetDiagnosticName(warning.diagnostic.code));
    }

    // 항목 갱신: 경로가 바뀌었으면(Relocate) 옛 사본을 지운다.
    bool found = false;
    const usize at = LowerBound(info.id, found);
    if (!found) {
        if (auto inserted = entries_.TryEmplaceAt(at, allocator_); !inserted) {
            return Result<bool>::Failure(inserted.Error());
        }
    } else if (!(entries_[at].autosaveFile.View() == relative.View())) {
        DeleteCopy(entries_[at].autosaveFile.View());
    }

    AutosaveEntry& entry = entries_[at];
    entry.asset = info.id;
    entry.generation = info.generation;
    entry.logicalPath = Move(logical);
    entry.autosaveFile = Move(relative);
    entry.original = info.fingerprint;
    entry.hasOriginal = !info.unsaved;
    entry.savedAt = now;
    entry.carried = false;
    return Result<bool>::Success(true);
}

Result<void> AutosaveService::ForgetPackage(AssetId id) noexcept {
    if (!IsStarted()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    bool found = false;
    const usize at = LowerBound(id, found);
    if (!found) {
        return Result<void>::Success();
    }

    DeleteCopy(entries_[at].autosaveFile.View());
    (void)entries_.TryRemoveAt(at);
    tableDirty_ = true;
    WriteTable(true);
    return Result<void>::Success();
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

void AutosaveService::DeleteCopy(StringView relative) noexcept {
    String path(allocator_);
    if (auto made = AbsolutePath(relative, path); !made) {
        AssetDiagnostic failure;
        failure.error = made.Error();
        RecordFailure(failure);
        Log::Warning(LogEditorBackend, "An autosave copy could not be removed ({Error})",
                     ErrorCodeName(made.Error()));
        return;
    }

    const platform::FileStatus deleted = files_.Delete(path.View().Data(), path.View().ByteCount());
    if (!deleted && FileErrorCode(deleted) != ErrorCode::NotFound) {
        AssetDiagnostic failure;
        failure.error = FileErrorCode(deleted);
        RecordFailure(failure);
        Log::Warning(LogEditorBackend, "Autosave copy {Path} could not be removed ({Error})",
                     relative, ErrorCodeName(failure.error));
    }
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
