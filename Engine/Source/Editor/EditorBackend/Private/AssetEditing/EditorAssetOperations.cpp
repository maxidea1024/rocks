#include <AssetDatabase/AssetAliasTable.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/EditorBackendLog.h>

// 에디터 에셋 세션의 조작 넷(이름 바꾸기·이동·삭제·복제)이다(Docs/Design/RocksStrata/
// 22-AssetBrowser.ko.md 22.3절 STD48). 순서: 쓰기 구간 → 열린 패키지 처리 → 서비스 → 구간 닫기.
namespace rocks::editor {

namespace {

// 복제 이름 끝 숫자의 상한이다(넘는 자리는 이 값으로 본다 — 시도 상한을 더해도 넘치지 않는다).
constexpr uint64 MaxDuplicateSuffix = 1000000000000000000ull;
// uint64 10진 자릿수 상한이다.
constexpr usize MaxSuffixDigits = 20;

bool IsDigit(char c) noexcept {
    return c >= '0' && c <= '9';
}

// text를 논리 경로로 푼다. 규칙 위반은 report 진단 InvalidPath다.
Result<LogicalPath> ParsePath(Allocator& allocator, StringView text,
                              AssetOperationReport& report) noexcept {
    auto path = ParseLogicalPath(allocator, text);
    if (!path && path.Error() == ErrorCode::InvalidArgument) {
        report.diagnostic.code = AssetDiagnosticCode::InvalidPath;
    }

    return path;
}

// out = directory + "/" + name.
Result<void> ChildPath(String& out, StringView directory, StringView name) noexcept {
    out.Clear();
    if (auto assigned = out.TryAssign(directory); !assigned) {
        return assigned;
    }

    if (auto slash = out.TryAppend("/"); !slash) {
        return slash;
    }

    return out.TryAppend(name);
}

// UE CreateUniqueAssetName의 후보 생성이다: 원래 이름부터, 끝 숫자를 떼어 그 수부터 올리며 자릿수를
// 0으로 채운다. 숫자만인 이름은 `_`를 붙여 2부터다.
class DuplicateNames {
public:
    explicit DuplicateNames(StringView name) noexcept : name_(name), trimmed_(name) {
        const usize bytes = name.ByteCount();
        usize digits = 0;
        while (digits < bytes && IsDigit(name.Data()[bytes - 1 - digits])) {
            ++digits;
        }

        if (bytes != 0 && digits == bytes) {
            allDigits_ = true;
            suffix_ = 2;
            return;
        }

        if (digits != 0) {
            trimmed_ = name.SliceBytes(0, bytes - digits);
            width_ = digits;
            for (usize at = bytes - digits; at < bytes; ++at) {
                const uint64 digit = static_cast<uint64>(name.Data()[at] - '0');
                suffix_ = suffix_ > (MaxDuplicateSuffix - digit) / 10 ? MaxDuplicateSuffix
                                                                      : suffix_ * 10 + digit;
            }
        }
    }

    // 다음 후보 이름을 out에 쓴다.
    Result<void> Next(String& out) noexcept {
        out.Clear();
        const uint64 suffix = suffix_++;
        if (suffix < 1) {
            return out.TryAssign(name_);
        }

        if (auto assigned = out.TryAssign(trimmed_); !assigned) {
            return assigned;
        }

        if (allDigits_) {
            if (auto underscore = out.TryAppend("_"); !underscore) {
                return underscore;
            }
        }

        char digits[MaxSuffixDigits] = {};
        usize count = 0;
        uint64 rest = suffix;
        do {
            digits[MaxSuffixDigits - 1 - count] = static_cast<char>('0' + rest % 10);
            rest /= 10;
            ++count;
        } while (rest != 0);

        for (usize pad = count; pad < width_; ++pad) {
            if (auto zero = out.TryAppend("0"); !zero) {
                return zero;
            }
        }

        return out.TryAppend(StringView(digits + MaxSuffixDigits - count, count));
    }

private:
    StringView name_;
    StringView trimmed_;
    uint64 suffix_ = 0;
    usize width_ = 0;
    bool allDigits_ = false;
};

} // namespace

Result<void> EditorAssetSession::Rename(StringView path, StringView newName,
                                        AssetOperationReport& report) noexcept {
    report.Clear();
    auto from = ParsePath(*allocator_, path, report);
    if (!from) {
        return Result<void>::Failure(from.Error());
    }

    if (newName.IsEmpty() || newName.Contains("/")) {
        report.diagnostic.code = AssetDiagnosticCode::InvalidPath;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    String target(*allocator_);
    if (auto joined = ChildPath(target, from.Value().Directory(), newName); !joined) {
        return joined;
    }

    return Move(from.Value().Text(), target.View(), report);
}

Result<void> EditorAssetSession::Move(StringView source, StringView target,
                                      AssetOperationReport& report) noexcept {
    report.Clear();
    if (!open_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto from = ParsePath(*allocator_, source, report);
    if (!from) {
        return Result<void>::Failure(from.Error());
    }

    auto to = ParsePath(*allocator_, target, report);
    if (!to) {
        return Result<void>::Failure(to.Error());
    }

    // 마운트를 넘는 이동은 하지 않는다(휴지통·잠금·별칭 표가 마운트마다다 — STD48).
    if (from.Value().GetMount() != to.Value().GetMount()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 결과 경로는 바꾸기 전에 담는다(바꾼 뒤 할당 실패로 성공한 이동을 실패로 보고하지 않게 —
    // 실패하면 비운다).
    if (auto assigned = report.path.TryAssign(to.Value().Text()); !assigned) {
        return assigned;
    }

    auto scope = BeginWrite();
    if (!scope) {
        report.path.Clear();
        return Result<void>::Failure(scope.Error());
    }

    AssetMoveResult result;
    if (auto moved = service_->Move(scope.Value().Lock(), from.Value().Text(), to.Value().Text(),
                                    result, &report.warnings, &report.diagnostic);
        !moved) {
        report.path.Clear();
        return moved;
    }

    // 옮긴 것이 패키지면 그 id(저장하지 않은 새 패키지는 집합 경로 표 — 디렉터리는 null).
    if (auto entry = service_->Index().FindByPath(to.Value()); entry) {
        report.id = entry.Value()->id;
    } else if (auto owner = Packages().FindPathOwner(to.Value(), AssetId{}); owner) {
        report.id = owner.Value();
    }

    return Result<void>::Success();
}

Result<void> EditorAssetSession::CloseForDelete(const LogicalPath& path, AssetDeleteMode mode,
                                                AssetOperationReport& report,
                                                bool& closedAll) noexcept {
    closedAll = false;
    AssetId id{};
    bool indexed = false;
    auto entry = service_->Index().FindByPath(path);
    if (entry) {
        id = entry.Value()->id;
        indexed = true;
    } else if (entry.Error() == ErrorCode::NotFound) {
        auto owner = Packages().FindPathOwner(path, AssetId{});
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        id = owner.Value();
    } else if (entry.Error() == ErrorCode::AlreadyExists) {
        // 같은 경로 키 둘 — 서비스가 패키지를 건드리기 전에 진단한다.
        return Result<void>::Success();
    } else {
        return Result<void>::Failure(entry.Error());
    }

    const EditorPackageInfo* info = id.IsNull() ? nullptr : Packages().Find(id);
    if (info == nullptr) {
        return Result<void>::Success();
    }

    // 닫기 전에 휴지통 자리를 본다 — 서비스가 AlreadyExists로 거부할 삭제 때문에 닫지 않는다.
    if (indexed) {
        auto trash = TryFormat(*allocator_, "{}/{}.rasset", TrashDirectory(path.GetMount()), id);
        if (!trash) {
            return Result<void>::Failure(trash.Error());
        }

        bool taken = false;
        if (auto checked = files_->FileExists(trash.Value().View().Data(),
                                              trash.Value().View().ByteCount(), taken);
            !checked) {
            return Result<void>::Failure(FileErrorCode(checked));
        }

        if (taken) {
            report.id = id;
            report.diagnostic.code = AssetDiagnosticCode::None;
            report.diagnostic.asset = id;
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    // 닫기 전에 디스크 참조자를 본다 — 서비스가 거부할 삭제 때문에 편집을 버리지 않는다.
    if (indexed && !ForcesDelete(mode)) {
        Array<const AssetIndexEntry*> referencers(*allocator_);
        if (auto listed = service_->Index().Referencers(id, AllDependencyKinds, referencers);
            !listed) {
            return listed;
        }

        if (!referencers.IsEmpty()) {
            for (const AssetIndexEntry* referencer : referencers) {
                String text(*allocator_);
                if (auto assigned = text.TryAssign(referencer->path.View()); !assigned) {
                    return assigned;
                }

                if (auto pushed = report.referencerPaths.TryPushBack(rocks::Move(text)); !pushed) {
                    return pushed;
                }
            }

            report.id = id;
            report.diagnostic.code = AssetDiagnosticCode::ReferencedBy;
            report.diagnostic.asset = id;
            report.diagnostic.related = referencers[0]->id;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // missing 표지는 파일이 돌아와도 남는다(19.6절) — 색인 항목이 있으면 파일이 있으므로 서비스가
    // 지운다(정말 없으면 서비스가 색인을 확정한다).
    const bool fileless = info->unsaved || (info->missing && !indexed);
    // 서비스 규칙을 닫기 전에 본다: `/Engine` 패키지는 다른 프로젝트의 참조자를 볼 수 없어 늘
    // Force가 있어야 한다.
    if (!fileless && path.GetMount() == AssetMount::Engine && !ForcesDelete(mode)) {
        report.id = id;
        report.diagnostic.code = AssetDiagnosticCode::ReferencedBy;
        report.diagnostic.asset = id;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 다른 열린 패키지가 대상을 참조하면 force여도 거부한다(끊긴 참조가 저장되지 않게 — 서비스와
    // 같은 규칙, 파일 없는 패키지도).
    AssetId firstOpen;
    auto incoming = Packages().IncomingReferences(id, &firstOpen);
    if (!incoming) {
        return Result<void>::Failure(incoming.Error());
    }

    if (incoming.Value() != 0) {
        report.id = id;
        report.diagnostic.code = AssetDiagnosticCode::ReferencedBy;
        report.diagnostic.asset = id;
        report.diagnostic.related = firstOpen;
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const bool dirty = info->dirty;
    const bool discard = DiscardsChanges(mode);
    report.id = id;
    if (closer_ != nullptr) {
        if (auto closed = closer_->ClosePackage(id, discard); !closed) {
            report.unsavedEdits = dirty && !discard && closed.Error() == ErrorCode::Busy;
            return closed;
        }

        if (Packages().Find(id) != nullptr) {
            Log::Error(LogEditorBackend,
                       "The asset package closer reported success but the package is still open; "
                       "the delete is refused");
            return Result<void>::Failure(ErrorCode::Busy);
        }
    } else {
        if (dirty && !discard) {
            report.unsavedEdits = true;
            return Result<void>::Failure(ErrorCode::Busy);
        }

        if (auto closed = Packages().Close(id, &report.diagnostic); !closed) {
            return closed;
        }
    }

    report.closedPackage = true;
    report.discardedEdits = dirty;
    closedAll = fileless;
    return Result<void>::Success();
}

Result<void> EditorAssetSession::Delete(StringView path, AssetDeleteMode mode,
                                        AssetOperationReport& report) noexcept {
    report.Clear();
    if (!open_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto target = ParsePath(*allocator_, path, report);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    // 휴지통이 없는 마운트(준비 실패 — Open의 Warning)는 되돌릴 수 없으므로 지우지 않는다.
    if (!HasTrash(target.Value().GetMount())) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 결과 경로는 바꾸기 전에 담는다(바꾼 뒤 할당 실패로 성공한 삭제를 실패로 보고하지 않게).
    if (auto assigned = report.path.TryAssign(target.Value().Text()); !assigned) {
        return assigned;
    }

    auto scope = BeginWrite();
    if (!scope) {
        return Result<void>::Failure(scope.Error());
    }

    bool closedAll = false;
    if (auto closed = CloseForDelete(target.Value(), mode, report, closedAll); !closed) {
        return closed;
    }

    // 파일이 없는 패키지(저장하지 않은 새 패키지·missing)는 닫는 것으로 끝난다(되살릴 파일 없음).
    if (closedAll) {
        return Result<void>::Success();
    }

    AssetDeleteResult result(*allocator_);
    auto deleted = service_->DeleteToTrash(
        scope.Value().Lock(), target.Value().Text(), ForcesDelete(mode),
        TrashDirectory(target.Value().GetMount()), result, &report.warnings, &report.diagnostic);
    if (!result.id.IsNull()) {
        report.id = result.id;
    }

    if (!result.referencerPaths.IsEmpty()) {
        report.referencerPaths = rocks::Move(result.referencerPaths);
    }

    report.trashFile = rocks::Move(result.trashFile);
    return deleted;
}

Result<bool> EditorAssetSession::IsPathFree(const LogicalPath& candidate) noexcept {
    auto entry = service_->Index().FindByPath(candidate);
    if (entry || entry.Error() == ErrorCode::AlreadyExists) {
        return Result<bool>::Success(false);
    }

    if (entry.Error() != ErrorCode::NotFound) {
        return Result<bool>::Failure(entry.Error());
    }

    auto aliases = service_->Aliases(candidate.GetMount());
    if (!aliases) {
        return Result<bool>::Failure(aliases.Error());
    }

    if (aliases.Value()->Find(candidate.Key()) != AssetAliasNone) {
        return Result<bool>::Success(false);
    }

    auto owner = Packages().FindPathOwner(candidate, AssetId{});
    if (!owner) {
        return Result<bool>::Failure(owner.Error());
    }

    if (!owner.Value().IsNull()) {
        return Result<bool>::Success(false);
    }

    String file(*allocator_);
    if (auto made = layout_.TryMakeFilePath(candidate, file); !made) {
        return Result<bool>::Failure(made.Error());
    }

    platform::FileInfo info;
    const platform::FileStatus status =
        files_->Stat(file.View().Data(), file.View().ByteCount(), info);
    if (status) {
        return Result<bool>::Success(false);
    }

    if (status.code == platform::FileCode::NotFound) {
        return Result<bool>::Success(true);
    }

    return Result<bool>::Failure(FileErrorCode(status));
}

Result<void> EditorAssetSession::Duplicate(StringView source,
                                           AssetOperationReport& report) noexcept {
    report.Clear();
    if (!open_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto from = ParsePath(*allocator_, source, report);
    if (!from) {
        return Result<void>::Failure(from.Error());
    }

    auto scope = BeginWrite();
    if (!scope) {
        return Result<void>::Failure(scope.Error());
    }

    // 원본 경로 키가 둘이면 어느 후보로도 같은 실패다 — 후보를 돌지 않는다(구간을 연 뒤 — Pump가
    // 반영한 색인으로 본다).
    const auto sourceDuplicated = [this, &from]() noexcept {
        auto entry = service_->Index().FindByPath(from.Value());
        return !entry && entry.Error() == ErrorCode::AlreadyExists;
    };
    if (sourceDuplicated()) {
        report.diagnostic.code = AssetDiagnosticCode::DuplicatePath;
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    // 호출 전에 열린 패키지(끝나면 이 호출이 연 것 — 원본 — 을 닫는다).
    Array<AssetId> before(*allocator_);
    if (auto reserved = before.TryReserve(Packages().Count()); !reserved) {
        return reserved;
    }

    for (usize at = 0; at < Packages().Count(); ++at) {
        (void)before.TryPushBack(Packages().At(at).id);
    }

    DuplicateNames names(from.Value().Name());
    String name(*allocator_);
    String text(*allocator_);
    AssetDuplicateResult result(*allocator_);
    Result<void> outcome = Result<void>::Failure(ErrorCode::AlreadyExists);
    for (uint32 attempt = 0; attempt < MaxDuplicateNameAttempts; ++attempt) {
        if (auto next = names.Next(name); !next) {
            outcome = rocks::Move(next);
            break;
        }

        if (auto joined = ChildPath(text, from.Value().Directory(), name.View()); !joined) {
            outcome = rocks::Move(joined);
            break;
        }

        auto candidate = ParsePath(*allocator_, text.View(), report);
        if (!candidate) {
            outcome = Result<void>::Failure(candidate.Error());
            break;
        }

        auto free = IsPathFree(candidate.Value());
        if (!free) {
            outcome = Result<void>::Failure(free.Error());
            break;
        }

        if (!free.Value()) {
            continue;
        }

        report.diagnostic = AssetDiagnostic{};
        report.warnings.Clear();
        outcome =
            service_->Duplicate(scope.Value().Lock(), from.Value().Text(), candidate.Value().Text(),
                                result, &report.warnings, &report.diagnostic);
        // 검사와 쓰기 사이에 생긴 점유(외부 변경)는 다음 후보로 다시 한다. 원본 쪽 중복(서비스가
        // 반영한 새 색인)이면 어느 후보도 같은 실패라 멈춘다.
        if (!outcome && outcome.Error() == ErrorCode::AlreadyExists &&
            report.diagnostic.code == AssetDiagnosticCode::DuplicatePath && !sourceDuplicated()) {
            outcome = Result<void>::Failure(ErrorCode::AlreadyExists);
            continue;
        }

        break;
    }

    if (auto closed = Packages().CloseOpened(before.View()); !closed) {
        Log::Warning(LogEditorBackend,
                     "The duplicate source opened for '{Path}' could not be closed ({Error}); it "
                     "stays open",
                     from.Value().Text(), ErrorCodeName(closed.Error()));
    }

    if (!outcome) {
        return outcome;
    }

    report.id = result.id;
    report.path = rocks::Move(result.path);
    return Result<void>::Success();
}

} // namespace rocks::editor
