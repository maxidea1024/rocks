#include <AssetDatabase/AssetAliasTable.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/Text/StringBuilder.h>
#include <AssetDatabase/DuplicateNameSequence.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <EditorBackend/AssetEditing/EditableContent.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/EditorBackendLog.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>

// 에디터 에셋 세션의 조작 넷(이름 바꾸기·이동·삭제·복제)이다(Docs/Design/RocksStrata/
// 22-AssetBrowser.ko.md 22.3절 STD48). 순서: 쓰기 구간 → 열린 패키지 처리 → 서비스 → 구간 닫기.
namespace rocks::editor {

namespace {

// text를 layout의 논리 경로로 푼다. 규칙 위반과 없는 마운트는 report 진단 InvalidPath다.
Result<LogicalPath> ParsePath(const ProjectLayout& layout, StringView text,
                              AssetOperationReport& report) noexcept {
    auto path = layout.ParsePath(text);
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

// 패키지를 만든 단계 종류의 로그 이름이다(CreatesPackage인 종류).
StringView CreatedKindName(AssetOperationKind kind) noexcept {
    switch (kind) {
    case AssetOperationKind::Import:
        return "import";
    case AssetOperationKind::Create:
        return "create";
    case AssetOperationKind::Duplicate:
    case AssetOperationKind::Move:
    case AssetOperationKind::Delete:
    case AssetOperationKind::RemoveFolder:
        break;
    }

    return "duplicate";
}

} // namespace

Result<void> EditorAssetSession::Rename(StringView path, StringView newName,
                                        AssetOperationReport& report) noexcept {
    report.Clear();
    auto from = ParsePath(layout_, path, report);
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
                                      AssetOperationReport& report,
                                      Span<const AssetMovePeer> peers) noexcept {
    auto moved = MoveCore(source, target, peers, report);
    if (moved) {
        Record(AssetOperationKind::Move, source, false, report);
    }

    return moved;
}

Result<void> EditorAssetSession::CollectMovePeers(StringView path, AssetMount arrival,
                                                  Array<AssetMovePeer>& out) noexcept {
    if (!open_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto parsed = layout_.ParsePath(path);
    if (!parsed) {
        return Result<void>::Failure(parsed.Error());
    }

    if (layout_.MountOf(parsed.Value()) == arrival) {
        return Result<void>::Success();
    }

    const AssetIndex& index = service_->Index();
    if (auto entry = index.FindByPath(parsed.Value()); entry) {
        return out.TryPushBack({.id = entry.Value()->id, .arrival = arrival});
    }

    // 같은 경로 키 둘은 이동이 진단한다. 그 밖은 폴더이거나 저장하지 않은 새 패키지다.
    Array<const AssetIndexEntry*> under(*allocator_);
    if (auto listed = index.ListUnder(parsed.Value().Text(), true, under); !listed) {
        return listed;
    }

    for (const AssetIndexEntry* entry : under) {
        if (auto pushed = out.TryPushBack({.id = entry->id, .arrival = arrival}); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> EditorAssetSession::CollectReplayPeers(const AssetOperationRecord& record, bool undo,
                                                    Array<AssetMovePeer>& out) noexcept {
    const usize first = undo ? 0 : record.applied;
    const usize last = undo ? record.applied : record.steps.Size();
    for (usize at = first; at < last; ++at) {
        const AssetOperationStep& step = record.steps[undo ? last - 1 - at : at];
        if (step.kind != AssetOperationKind::Move) {
            continue;
        }

        auto arrival = layout_.ParsePath(undo ? step.before.View() : step.after.View());
        if (!arrival) {
            return Result<void>::Failure(arrival.Error());
        }

        if (auto collected = CollectMovePeers(undo ? step.after.View() : step.before.View(),
                                              layout_.MountOf(arrival.Value()), out);
            !collected) {
            return collected;
        }
    }

    return Result<void>::Success();
}

Result<void> EditorAssetSession::Delete(StringView path, AssetDeleteMode mode,
                                        AssetOperationReport& report,
                                        Span<const AssetId> peers) noexcept {
    auto deleted = DeleteCore(path, mode, report, peers);
    if (deleted) {
        Record(AssetOperationKind::Delete, path, ForcesDelete(mode), report);
    }

    return deleted;
}

Result<void> EditorAssetSession::Duplicate(StringView source,
                                           AssetOperationReport& report) noexcept {
    auto duplicated = CopyCore(source, StringView(), report);
    if (duplicated) {
        Record(AssetOperationKind::Duplicate, source, false, report);
    }

    return duplicated;
}

Result<void> EditorAssetSession::Copy(StringView source, StringView targetDirectory,
                                      AssetOperationReport& report) noexcept {
    auto copied = CopyCore(source, targetDirectory, report);
    if (copied) {
        Record(AssetOperationKind::Duplicate, source, false, report);
    }

    return copied;
}

Result<void> EditorAssetSession::MoveCore(StringView source, StringView target,
                                          Span<const AssetMovePeer> peers,
                                          AssetOperationReport& report) noexcept {
    report.Clear();
    if (!open_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto from = ParsePath(layout_, source, report);
    if (!from) {
        return Result<void>::Failure(from.Error());
    }

    auto to = ParsePath(layout_, target, report);
    if (!to) {
        return Result<void>::Failure(to.Error());
    }

    // 마운트를 넘는 이동은 프로젝트 소유 마운트끼리만 한다(AssetSystem 4.8절 7).
    const AssetMount fromMount = layout_.MountOf(from.Value());
    const AssetMount toMount = layout_.MountOf(to.Value());
    if (fromMount != toMount &&
        (layout_.IsEngineOwned(fromMount) || layout_.IsEngineOwned(toMount))) {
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

    AssetMoveResult result(*allocator_);
    if (auto moved = service_->Move(scope.Value().Lock(), from.Value().Text(), to.Value().Text(),
                                    result, &report.warnings, &report.diagnostic, peers);
        !moved) {
        report.path.Clear();
        report.moveConflicts = rocks::Move(result.conflicts);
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
        if (auto free = CheckTrashSlot(layout_.MountOf(path), id, report); !free) {
            return free;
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
    // 서비스 규칙을 닫기 전에 본다: 엔진 소유 마운트의 패키지는 다른 프로젝트의 참조자를 볼 수 없어
    // 늘 Force가 있어야 한다.
    if (!fileless && layout_.IsEngineOwned(layout_.MountOf(path)) && !ForcesDelete(mode)) {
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

Result<void> EditorAssetSession::CheckTrashSlot(AssetMount mount, AssetId id,
                                                AssetOperationReport& report) noexcept {
    auto trash = TryFormat(*allocator_, "{}/{}.rasset", TrashDirectory(mount), id);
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

    return Result<void>::Success();
}

Result<void> EditorAssetSession::CheckImportUndo(const AssetOperationRecord& record,
                                                 AssetDeleteMode mode, Span<const AssetId> peers,
                                                 AssetOperationReport& report) noexcept {
    auto isPeer = [peers](AssetId id) noexcept {
        for (const AssetId& peer : peers) {
            if (peer == id) {
                return true;
            }
        }

        return false;
    };

    for (usize index = 0; index < record.applied; ++index) {
        const AssetOperationStep& step = record.steps[index];
        if (step.kind != AssetOperationKind::Import || step.id.IsNull()) {
            continue;
        }

        // 색인에 없으면(밖에서 지워짐) 그 단계가 영구 실패로 다룬다.
        auto entry = service_->Index().FindById(step.id);
        if (!entry) {
            continue;
        }

        const AssetIndexEntry& created = *entry.Value();
        auto refuse = [&](ErrorCode error) noexcept {
            (void)report.path.TryAssign(step.after.View());
            return Result<void>::Failure(error);
        };

        if (!HasTrash(created.mount)) {
            return refuse(ErrorCode::NotReady);
        }

        if (auto free = CheckTrashSlot(created.mount, created.id, report); !free) {
            return refuse(free.Error());
        }

        // peers 밖 디스크 참조자는 Force가 아니면 거부한다(DeleteCore가 거부할 삭제다).
        if (!ForcesDelete(mode)) {
            Array<const AssetIndexEntry*> referencers(*allocator_);
            if (auto listed =
                    service_->Index().Referencers(created.id, AllDependencyKinds, referencers);
                !listed) {
                return listed;
            }

            AssetId first;
            for (const AssetIndexEntry* referencer : referencers) {
                if (isPeer(referencer->id)) {
                    continue;
                }

                first = first.IsNull() ? referencer->id : first;
                String text(*allocator_);
                if (auto assigned = text.TryAssign(referencer->path.View()); !assigned) {
                    return assigned;
                }

                if (auto pushed = report.referencerPaths.TryPushBack(rocks::Move(text)); !pushed) {
                    return pushed;
                }
            }

            if (!first.IsNull()) {
                report.id = created.id;
                report.diagnostic.code = AssetDiagnosticCode::ReferencedBy;
                report.diagnostic.asset = created.id;
                report.diagnostic.related = first;
                return refuse(ErrorCode::InvalidArgument);
            }
        }

        // peers 밖 열린 패키지의 메모리 참조는 force여도 거부된다(끊긴 참조가 저장되지 않게).
        Array<AssetId> open(*allocator_);
        if (auto listed = Packages().Referencers(created.id, open); !listed) {
            return listed;
        }

        for (const AssetId& referencer : open) {
            if (!isPeer(referencer)) {
                report.id = created.id;
                report.diagnostic.code = AssetDiagnosticCode::ReferencedBy;
                report.diagnostic.asset = created.id;
                report.diagnostic.related = referencer;
                return refuse(ErrorCode::Busy);
            }
        }
    }

    return Result<void>::Success();
}

Result<AssetDeleteMode> EditorAssetSession::ResolvePeers(const LogicalPath& target,
                                                         AssetDeleteMode mode,
                                                         Span<const AssetId> peers) noexcept {
    // 엔진 콘텐츠는 다른 프로젝트의 참조자를 볼 수 없어 peers로 force를 얻지 않는다.
    if (ForcesDelete(mode) || peers.IsEmpty() || layout_.IsEngineOwned(layout_.MountOf(target))) {
        return Result<AssetDeleteMode>::Success(mode);
    }

    auto entry = service_->Index().FindByPath(target);
    if (!entry) {
        // 색인에 없거나 경로 키가 둘이면 판정할 참조자가 없다 — 그대로 닫기·서비스가 진단한다.
        return Result<AssetDeleteMode>::Success(mode);
    }

    Array<const AssetIndexEntry*> referencers(*allocator_);
    if (auto listed =
            service_->Index().Referencers(entry.Value()->id, AllDependencyKinds, referencers);
        !listed) {
        return Result<AssetDeleteMode>::Failure(listed.Error());
    }

    if (referencers.IsEmpty()) {
        return Result<AssetDeleteMode>::Success(mode);
    }

    for (const AssetIndexEntry* referencer : referencers) {
        bool peer = false;
        for (const AssetId& id : peers) {
            if (id == referencer->id) {
                peer = true;
                break;
            }
        }

        if (!peer) {
            return Result<AssetDeleteMode>::Success(mode);
        }
    }

    // 참조자가 모두 같은 동작에서 함께 지우는 에셋이다(같은 쓰기 구간 안 판정이라 경쟁이 없다).
    return Result<AssetDeleteMode>::Success(
        DiscardsChanges(mode) ? AssetDeleteMode::ForceDiscardChanges : AssetDeleteMode::Force);
}

Result<void> EditorAssetSession::DeleteCore(StringView path, AssetDeleteMode requestedMode,
                                            AssetOperationReport& report,
                                            Span<const AssetId> peers) noexcept {
    report.Clear();
    if (!open_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto target = ParsePath(layout_, path, report);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    // 휴지통이 없는 마운트(준비 실패 — Open의 Warning)는 되돌릴 수 없으므로 지우지 않는다.
    const AssetMount mount = layout_.MountOf(target.Value());
    if (!HasTrash(mount)) {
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

    // peers 판정은 구간을 연 뒤다(Pump가 반영한 색인으로 본다).
    auto resolved = ResolvePeers(target.Value(), requestedMode, peers);
    if (!resolved) {
        return Result<void>::Failure(resolved.Error());
    }

    const AssetDeleteMode mode = resolved.Value();
    bool closedAll = false;
    if (auto closed = CloseForDelete(target.Value(), mode, report, closedAll); !closed) {
        return closed;
    }

    // 파일이 없는 패키지(저장하지 않은 새 패키지·missing)는 닫는 것으로 끝난다(되살릴 파일 없음).
    if (closedAll) {
        return Result<void>::Success();
    }

    AssetDeleteResult result(*allocator_);
    auto deleted = service_->DeleteToTrash(scope.Value().Lock(), target.Value().Text(),
                                           ForcesDelete(mode), TrashDirectory(mount), result,
                                           &report.warnings, &report.diagnostic);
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

    auto aliases = service_->Aliases(layout_.MountOf(candidate));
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

Result<void> EditorAssetSession::FindFreePath(StringView path, Span<const StringView> reserved,
                                              String& out, AssetOperationReport& report) noexcept {
    report.Clear();
    out.Clear();
    if (!open_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto from = ParsePath(layout_, path, report);
    if (!from) {
        return Result<void>::Failure(from.Error());
    }

    DuplicateNameSequence names(from.Value().Name());
    String name(*allocator_);
    String text(*allocator_);
    for (uint32 attempt = 0; attempt < MaxDuplicateNameAttempts; ++attempt) {
        if (auto next = names.Next(name); !next) {
            return next;
        }

        if (auto joined = ChildPath(text, from.Value().Directory(), name.View()); !joined) {
            return joined;
        }

        auto candidate = ParsePath(layout_, text.View(), report);
        if (!candidate) {
            return Result<void>::Failure(candidate.Error());
        }

        bool taken = false;
        for (const StringView key : reserved) {
            taken = taken || key == candidate.Value().Key();
        }

        if (taken) {
            continue;
        }

        auto free = IsPathFree(candidate.Value());
        if (!free) {
            return Result<void>::Failure(free.Error());
        }

        if (free.Value()) {
            return out.TryAssign(candidate.Value().Text());
        }
    }

    return Result<void>::Failure(ErrorCode::AlreadyExists);
}

Result<bool> EditorAssetSession::IsPathAvailable(StringView path,
                                                 AssetOperationReport& report) noexcept {
    report.Clear();
    if (!open_) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    auto parsed = ParsePath(layout_, path, report);
    if (!parsed) {
        return Result<bool>::Failure(parsed.Error());
    }

    return IsPathFree(parsed.Value());
}

Result<void> EditorAssetSession::CopyCore(StringView source, StringView targetDirectory,
                                          AssetOperationReport& report) noexcept {
    report.Clear();
    if (!open_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto from = ParsePath(layout_, source, report);
    if (!from) {
        return Result<void>::Failure(from.Error());
    }

    auto scope = BeginWrite();
    if (!scope) {
        return Result<void>::Failure(scope.Error());
    }

    const StringView directory =
        targetDirectory.IsEmpty() ? from.Value().Directory() : targetDirectory;
    return CopyLocked(scope.Value().Lock(), from.Value(), directory, from.Value().Name(), report);
}

Result<void> EditorAssetSession::CopyLocked(const AssetDatabaseLock& lock, const LogicalPath& from,
                                            StringView directory, StringView baseName,
                                            AssetOperationReport& report) noexcept {
    // 원본 경로 키가 둘이면 어느 후보로도 같은 실패다 — 후보를 돌지 않는다(구간을 연 뒤 — Pump가
    // 반영한 색인으로 본다).
    const auto sourceDuplicated = [this, &from]() noexcept {
        auto entry = service_->Index().FindByPath(from);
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

    DuplicateNameSequence names(baseName);
    String name(*allocator_);
    String text(*allocator_);
    AssetDuplicateResult result(*allocator_);
    Result<void> outcome = Result<void>::Failure(ErrorCode::AlreadyExists);
    for (uint32 attempt = 0; attempt < MaxDuplicateNameAttempts; ++attempt) {
        if (auto next = names.Next(name); !next) {
            outcome = rocks::Move(next);
            break;
        }

        if (auto joined = ChildPath(text, directory, name.View()); !joined) {
            outcome = rocks::Move(joined);
            break;
        }

        auto candidate = ParsePath(layout_, text.View(), report);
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
        outcome = service_->Duplicate(lock, from.Text(), candidate.Value().Text(), result,
                                      &report.warnings, &report.diagnostic);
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
                     from.Text(), ErrorCodeName(closed.Error()));
    }

    if (!outcome) {
        return outcome;
    }

    report.id = result.id;
    report.path = rocks::Move(result.path);
    return Result<void>::Success();
}

Result<void> EditorAssetSession::CreateAsset(StringView path, TypeId type,
                                             const AssetCreateInitializer& init,
                                             AssetOperationReport& report,
                                             AssetNameChoice choice) noexcept {
    report.Clear();
    if (!open_ || type == TypeId{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto target = ParsePath(layout_, path, report);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    if (!IsEditableContentMount(layout_, layout_.MountOf(target.Value()))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto scope = BeginWrite();
    if (!scope) {
        return Result<void>::Failure(scope.Error());
    }

    EditorPackageSet& set = Packages();
    DuplicateNameSequence names(target.Value().Name());
    String name(*allocator_);
    String text(*allocator_);
    const bool isExact = choice == AssetNameChoice::Exact;
    const uint32 attempts = isExact ? 1 : MaxDuplicateNameAttempts;
    for (uint32 attempt = 0; attempt < attempts; ++attempt) {
        auto next = isExact ? name.TryAssign(target.Value().Name()) : names.Next(name);
        if (!next) {
            return next;
        }

        if (auto joined = ChildPath(text, target.Value().Directory(), name.View()); !joined) {
            return joined;
        }

        auto candidate = ParsePath(layout_, text.View(), report);
        if (!candidate) {
            return Result<void>::Failure(candidate.Error());
        }

        auto free = IsPathFree(candidate.Value());
        if (!free) {
            return Result<void>::Failure(free.Error());
        }

        if (!free.Value()) {
            continue;
        }

        report.diagnostic = AssetDiagnostic{};
        auto made = set.Create(candidate.Value(), type, AssetId{}, &report.diagnostic);
        // 검사와 만들기 사이에 생긴 점유(외부 변경)는 다음 후보로 다시 한다.
        if (!made && made.Error() == ErrorCode::AlreadyExists &&
            report.diagnostic.code == AssetDiagnosticCode::DuplicatePath) {
            continue;
        }

        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        auto owner = set.FindPathOwner(candidate.Value(), AssetId{});
        if (!owner || owner.Value().IsNull()) {
            Log::Error(LogEditorBackend, "The new asset '{Path}' was created but cannot be found",
                       candidate.Value().Text());
            return Result<void>::Failure(owner ? ErrorCode::NotFound : owner.Error());
        }

        const AssetId id = owner.Value();
        // 저장하지 않은 새 패키지는 닫는 것으로 끝난다(파일이 없다).
        const auto discard = [&set, id, &candidate]() noexcept {
            if (auto closed = set.Close(id); !closed) {
                Log::Warning(LogEditorBackend,
                             "The unsaved new asset '{Path}' could not be closed ({Error})",
                             candidate.Value().Text(), ErrorCodeName(closed.Error()));
            }
        };

        if (init.IsBound()) {
            ObjectRegistry& registry = set.Registry();
            auto representative =
                registry.FindChild(registry.OwnerAccess(), made.Value(), StringView());
            if (!representative) {
                discard();
                return Result<void>::Failure(representative.Error());
            }

            if (auto filled = init.Execute({id, representative.Value(), set, &report.diagnostic});
                !filled) {
                Log::Error(LogEditorBackend, "The new asset '{Path}' could not be filled ({Error})",
                           candidate.Value().Text(), ErrorCodeName(filled.Error()));
                discard();
                return filled;
            }
        }

        if (auto saved = set.Save(id, scope.Value().Lock(), EditorSaveOptions{}, &report.warnings,
                                  &report.diagnostic);
            !saved) {
            discard();
            return saved;
        }

        // 만든 에셋은 열린 채 두지 않는다(여는 쪽이 연다 — 복제 사본과 같다).
        if (auto closed = set.Close(id); !closed) {
            Log::Warning(LogEditorBackend,
                         "The new asset '{Path}' could not be closed ({Error}); it stays open",
                         candidate.Value().Text(), ErrorCodeName(closed.Error()));
        }

        report.id = id;
        if (auto assigned = report.path.TryAssign(candidate.Value().Text()); !assigned) {
            return assigned;
        }

        Record(AssetOperationKind::Create, report.path.View(), false, report);
        return Result<void>::Success();
    }

    if (isExact) {
        report.diagnostic.code = AssetDiagnosticCode::DuplicatePath;
    }

    return Result<void>::Failure(ErrorCode::AlreadyExists);
}

Result<void> EditorAssetSession::CreateAssetFrom(StringView source, StringView path,
                                                 const AssetCreateInitializer& init,
                                                 AssetOperationReport& report) noexcept {
    report.Clear();
    if (!open_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto from = ParsePath(layout_, source, report);
    if (!from) {
        return Result<void>::Failure(from.Error());
    }

    auto target = ParsePath(layout_, path, report);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    if (!IsEditableContentMount(layout_, layout_.MountOf(target.Value()))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto scope = BeginWrite();
    if (!scope) {
        return Result<void>::Failure(scope.Error());
    }

    if (auto copied = CopyLocked(scope.Value().Lock(), from.Value(), target.Value().Directory(),
                                 target.Value().Name(), report);
        !copied) {
        return copied;
    }

    if (auto filled = FillCopy(scope.Value().Lock(), init, report); !filled) {
        Log::Error(LogEditorBackend,
                   "The new asset '{Path}' copied from '{Source}' could not be filled ({Error})",
                   report.path.View(), from.Value().Text(), ErrorCodeName(filled.Error()));
        AssetOperationReport removal(*allocator_);
        if (auto removed = DeleteCore(report.path.View(), AssetDeleteMode::Normal, removal, {});
            !removed) {
            Log::Error(LogEditorBackend,
                       "The unfinished copy '{Path}' could not be removed ({Error}, {Diagnostic}); "
                       "it stays and is not in the undo history",
                       report.path.View(), ErrorCodeName(removed.Error()),
                       AssetDiagnosticName(removal.diagnostic.code));
        } else {
            report.path.Clear();
            report.id = AssetId{};
        }

        return filled;
    }

    Record(AssetOperationKind::Create, report.path.View(), false, report);
    return Result<void>::Success();
}

Result<void> EditorAssetSession::FillCopy(const AssetDatabaseLock& lock,
                                          const AssetCreateInitializer& init,
                                          AssetOperationReport& report) noexcept {
    if (!init.IsBound()) {
        return Result<void>::Success();
    }

    EditorPackageSet& set = Packages();
    // 사본을 열면 의존 패키지도 열릴 수 있다. 끝에서 이 호출이 연 것만 닫는다.
    Array<AssetId> before(*allocator_);
    if (auto reserved = before.TryReserve(set.Count()); !reserved) {
        return reserved;
    }

    for (usize at = 0; at < set.Count(); ++at) {
        (void)before.TryPushBack(set.At(at).id);
    }

    const auto fill = [&]() noexcept -> Result<void> {
        auto package = set.Open(report.id, &report.warnings, &report.diagnostic);
        if (!package) {
            return Result<void>::Failure(package.Error());
        }

        ObjectRegistry& registry = set.Registry();
        auto representative =
            registry.FindChild(registry.OwnerAccess(), package.Value(), StringView());
        if (!representative) {
            return Result<void>::Failure(representative.Error());
        }

        if (auto marked = set.MarkDirty(report.id); !marked) {
            return marked;
        }

        if (auto filled =
                init.Execute({report.id, representative.Value(), set, &report.diagnostic});
            !filled) {
            return filled;
        }

        return set.Save(report.id, lock, EditorSaveOptions{}, &report.warnings, &report.diagnostic);
    };
    Result<void> filled = fill();
    // 채우지 못한 사본은 dirty다. 지우기가 막히지 않게 버리고 닫는다.
    if (!filled && set.Find(report.id) != nullptr) {
        (void)set.Close(report.id);
    }

    if (auto closed = set.CloseOpened(before.View()); !closed) {
        Log::Warning(LogEditorBackend,
                     "The packages opened to fill '{Path}' could not be closed ({Error}); they "
                     "stay open",
                     report.path.View(), ErrorCodeName(closed.Error()));
    }

    return filled;
}

Result<void> EditorAssetSession::CreateLevel(StringView path, AssetOperationReport& report,
                                             AssetNameChoice choice) noexcept {
    if (!open_ || types_ == nullptr) {
        report.Clear();
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto init =
        AssetCreateInitializer::CreateLambda([this](const AssetCreateInitArgs& args) noexcept {
            return FillNewLevelAsset(*allocator_, args.packages, *types_, args.asset, args.failure,
                                     worldSettingsType_);
        });
    return CreateAsset(path, GeneratedType<LevelAsset>::Id(), init, report, choice);
}

void EditorAssetSession::Record(AssetOperationKind kind, StringView before, bool force,
                                AssetOperationReport& report) noexcept {
    // 되살릴 파일이 없는 삭제(저장하지 않은 새 패키지 등)는 되돌릴 수 없다(22.6절 계약).
    if (kind == AssetOperationKind::Delete && report.trashFile.IsEmpty()) {
        return;
    }

    AssetOperationStep step(*allocator_);
    step.kind = kind;
    step.id = report.id;
    step.force = force;
    bool filled = false;
    if (auto source = ParseLogicalPath(*allocator_, before); source) {
        filled = static_cast<bool>(step.before.TryAssign(source.Value().Text()));
    }

    // 폴더 지우기 단계는 before만 쓴다.
    if (filled && kind != AssetOperationKind::RemoveFolder) {
        filled = kind == AssetOperationKind::Delete
                     ? static_cast<bool>(step.trashFile.TryAssign(report.trashFile.View()))
                     : static_cast<bool>(step.after.TryAssign(report.path.View()));
    }

    if (filled && groupDepth_ != 0) {
        if (pending_.steps.TryPushBack(rocks::Move(step))) {
            pending_.applied = pending_.steps.Size();
            report.recorded = true;
            return;
        }
    } else if (filled) {
        AssetOperationRecord record(*allocator_);
        if (record.steps.TryPushBack(rocks::Move(step))) {
            record.applied = 1;
            if (history_.Push(rocks::Move(record))) {
                report.recorded = true;
                return;
            }
        }
    }

    Log::Warning(LogEditorBackend,
                 "The asset operation on '{Path}' succeeded but could not be recorded for undo",
                 before);
}

Result<AssetOperationGroup> EditorAssetSession::BeginGroup() noexcept {
    if (!open_) {
        return Result<AssetOperationGroup>::Failure(ErrorCode::InvalidArgument);
    }

    ++groupDepth_;
    return Result<AssetOperationGroup>::Success(AssetOperationGroup(*this, generation_));
}

Result<void> EditorAssetSession::RevertGroupStep(AssetOperationReport& report,
                                                 Span<const AssetId> peers) noexcept {
    report.Clear();
    if (!open_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (groupDepth_ == 0) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (pending_.steps.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 실패하면 단계는 대기 기록에 그대로 남는다(묶음이 끝나면 기록된다 — 사용자가 undo로 다시 할 수
    // 있다).
    AssetOperationStep& step = pending_.steps[pending_.steps.Size() - 1];
    Array<AssetMovePeer> moves(*allocator_);
    if (auto collected = CollectReplayPeers(pending_, true, moves); !collected) {
        return collected;
    }

    if (auto reverted = UndoStep(step, AssetDeleteMode::Normal, peers, moves.View(), report);
        !reverted) {
        return reverted;
    }

    (void)pending_.steps.TryPopBack();
    pending_.applied = pending_.steps.Size();
    return Result<void>::Success();
}

void EditorAssetSession::EndGroup(uint64 generation) noexcept {
    // Close가 이미 버린 옛 세대의 묶음이다(Close가 Error를 남겼다).
    if (!open_ || generation != generation_ || groupDepth_ == 0) {
        return;
    }

    if (--groupDepth_ != 0 || pending_.steps.IsEmpty()) {
        return;
    }

    const usize steps = pending_.steps.Size();
    if (auto pushed = history_.Push(rocks::Move(pending_)); !pushed) {
        Log::Warning(LogEditorBackend,
                     "The {Count} step(s) of an asset operation group succeeded but could not be "
                     "recorded for undo ({Error})",
                     steps, ErrorCodeName(pushed.Error()));
    }

    pending_ = AssetOperationRecord(*allocator_);
}

Result<void> EditorAssetSession::RestoreCore(StringView trashFile, StringView path,
                                             AssetOperationReport& report) noexcept {
    report.Clear();
    auto target = ParsePath(layout_, path, report);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    if (auto assigned = report.path.TryAssign(target.Value().Text()); !assigned) {
        return assigned;
    }

    auto scope = BeginWrite();
    if (!scope) {
        report.path.Clear();
        return Result<void>::Failure(scope.Error());
    }

    AssetRestoreResult result(*allocator_);
    if (auto restored = service_->Restore(scope.Value().Lock(), trashFile, target.Value().Text(),
                                          result, &report.diagnostic);
        !restored) {
        report.path.Clear();
        return restored;
    }

    report.id = result.id;
    return Result<void>::Success();
}

Result<void> EditorAssetSession::CheckStepId(StringView path, AssetId expected,
                                             AssetOperationReport& report) noexcept {
    // 디렉터리 이동은 id가 없다 — 서비스 검사에 맡긴다.
    if (expected.IsNull()) {
        return Result<void>::Success();
    }

    report.Clear();
    auto parsed = ParsePath(layout_, path, report);
    if (!parsed) {
        return Result<void>::Failure(parsed.Error());
    }

    AssetId found{};
    auto entry = service_->Index().FindByPath(parsed.Value());
    if (entry) {
        found = entry.Value()->id;
    } else if (entry.Error() == ErrorCode::NotFound) {
        auto owner = Packages().FindPathOwner(parsed.Value(), AssetId{});
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        found = owner.Value();
    } else if (entry.Error() == ErrorCode::AlreadyExists) {
        // 같은 경로 키 둘 — 서비스가 조작 전에 진단한다.
        return Result<void>::Success();
    } else {
        return Result<void>::Failure(entry.Error());
    }

    if (found == expected) {
        return Result<void>::Success();
    }

    report.staleRecord = true;
    report.id = found;
    report.diagnostic.asset = expected;
    (void)report.path.TryAssign(parsed.Value().Text());
    return Result<void>::Failure(ErrorCode::StaleHandle);
}

Result<void> EditorAssetSession::RestoreStep(StringView trashFile, StringView path,
                                             AssetOperationReport& report) noexcept {
    // 휴지통 파일이 정말 없으면 영구 실패다(다시 해도 같다 — staleRecord). 확인 자체의 IO 오류는
    // 그대로 돌려준다(기록은 남는다).
    bool exists = false;
    if (auto checked = files_->FileExists(trashFile.Data(), trashFile.ByteCount(), exists);
        !checked) {
        report.Clear();
        (void)report.path.TryAssign(path);
        return Result<void>::Failure(FileErrorCode(checked));
    }

    if (!exists) {
        report.Clear();
        report.staleRecord = true;
        (void)report.path.TryAssign(path);
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return RestoreCore(trashFile, path, report);
}

Result<void> EditorAssetSession::UndoStep(AssetOperationStep& step, AssetDeleteMode mode,
                                          Span<const AssetId> peers,
                                          Span<const AssetMovePeer> moves,
                                          AssetOperationReport& report) noexcept {
    switch (step.kind) {
    case AssetOperationKind::Move:
        if (auto checked = CheckStepId(step.after.View(), step.id, report); !checked) {
            return checked;
        }

        return MoveCore(step.after.View(), step.before.View(), moves, report);
    case AssetOperationKind::Duplicate:
    case AssetOperationKind::Import:
    case AssetOperationKind::Create: {
        if (auto checked = CheckStepId(step.after.View(), step.id, report); !checked) {
            return checked;
        }

        auto deleted = DeleteCore(step.after.View(), mode, report, peers);
        if (deleted) {
            step.trashFile = rocks::Move(report.trashFile);
        }

        return deleted;
    }
    case AssetOperationKind::Delete: {
        auto restored = RestoreStep(step.trashFile.View(), step.before.View(), report);
        if (restored) {
            step.trashFile.Clear();
        }

        return restored;
    }
    case AssetOperationKind::RemoveFolder:
        return RestoreFolderStep(step.before.View(), report);
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> EditorAssetSession::RedoStep(AssetOperationStep& step, AssetDeleteMode mode,
                                          Span<const AssetId> peers,
                                          Span<const AssetMovePeer> moves,
                                          AssetOperationReport& report) noexcept {
    switch (step.kind) {
    case AssetOperationKind::Move:
        if (auto checked = CheckStepId(step.before.View(), step.id, report); !checked) {
            return checked;
        }

        return MoveCore(step.before.View(), step.after.View(), moves, report);
    case AssetOperationKind::Duplicate:
    case AssetOperationKind::Import:
    case AssetOperationKind::Create: {
        auto restored = RestoreStep(step.trashFile.View(), step.after.View(), report);
        if (restored) {
            step.trashFile.Clear();
        }

        return restored;
    }
    case AssetOperationKind::Delete: {
        if (auto checked = CheckStepId(step.before.View(), step.id, report); !checked) {
            return checked;
        }

        // Force로 지운 단계는 다시 할 때도 Force다(사용자가 이미 한 결정 — 리뷰 필수 2).
        const AssetDeleteMode redoMode = !step.force || ForcesDelete(mode) ? mode
                                         : DiscardsChanges(mode)
                                             ? AssetDeleteMode::ForceDiscardChanges
                                             : AssetDeleteMode::Force;
        auto deleted = DeleteCore(step.before.View(), redoMode, report, peers);
        if (deleted) {
            step.trashFile = rocks::Move(report.trashFile);
        }

        return deleted;
    }
    case AssetOperationKind::RemoveFolder:
        return RemoveFolderStep(step.before.View(), true, report);
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

namespace {

// record에서 휴지통 삭제할 단계의 id를 모은다(되돌리기·다시 하기의 peers): created면 패키지를
// 만든 단계(복제·임포트 — 되돌리기), 아니면 삭제 단계(다시 하기).
Result<void> CollectPeers(const AssetOperationRecord& record, bool created,
                          Array<AssetId>& out) noexcept {
    for (const AssetOperationStep& step : record.steps) {
        const bool deletes =
            created ? CreatesPackage(step.kind) : step.kind == AssetOperationKind::Delete;
        if (deletes && !step.id.IsNull()) {
            if (auto pushed = out.TryPushBack(step.id); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

// 되돌리기·다시 하기 단계가 손대는 경로다(undo는 이동·복제·임포트 after·삭제 before, redo는 복제·
// 임포트 after·이동·삭제 before — 실패 보고. 임포트 before는 OS 경로라 손대지 않는다).
StringView TouchedPath(const AssetOperationStep& step, bool undo) noexcept {
    if (undo) {
        return step.kind == AssetOperationKind::Delete ||
                       step.kind == AssetOperationKind::RemoveFolder
                   ? step.before.View()
                   : step.after.View();
    }

    return CreatesPackage(step.kind) ? step.after.View() : step.before.View();
}

} // namespace

void EditorAssetSession::FinishFailedReplay(AssetOperationRecord& record, usize index,
                                            const Result<void>& failed, bool undo, bool inOpposite,
                                            AssetOperationReport& report) noexcept {
    // 실패한 단계를 알린다(Core가 경로를 비웠으면 그 단계가 손대는 경로).
    if (report.path.IsEmpty()) {
        (void)report.path.TryAssign(TouchedPath(record.steps[index], undo));
    }

    // 영구 실패(id 불일치·휴지통 파일 없음 — staleRecord)는 그 단계만 기록에서 뺀다. 다른 단계와
    // 그 휴지통 파일은 남는다(ST8a5a 리뷰 필수 1).
    if (!report.staleRecord) {
        return;
    }

    Log::Warning(LogEditorBackend,
                 "The asset operation on '{Path}' can no longer be {Action} ({Error}); the step is "
                 "removed from its record",
                 report.path.View(), undo ? StringView("undone") : StringView("redone"),
                 ErrorCodeName(failed.Error()));
    history_.RemoveStep(record, index);
    report.droppedStep = true;
    if (!record.steps.IsEmpty()) {
        // 단계를 빼서 기록이 끝까지 되돌려졌거나(undo) 다시 해졌으면(redo) 반대 목록으로 옮긴다 —
        // 다음 Ctrl+Z·Ctrl+Y가 할 일 없이 옮기기만 하지 않게(자리는 Reserve가 잡았다).
        if (!inOpposite && undo && record.applied == 0) {
            history_.MoveUndoTopToRedo();
        } else if (!inOpposite && !undo && record.IsApplied()) {
            history_.MoveRedoTopToUndo();
        }

        return;
    }

    history_.Drop(record);
    report.droppedRecord = true;
}

Result<void> EditorAssetSession::Undo(AssetOperationReport& report, AssetDeleteMode mode) noexcept {
    report.Clear();
    if (!open_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (groupDepth_ != 0) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    bool inRedo = false;
    AssetOperationRecord* record = history_.UndoTarget(inRedo);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!inRedo) {
        if (auto reserved = history_.ReserveRedo(); !reserved) {
            return reserved;
        }
    }

    Array<AssetId> peers(*allocator_);
    if (auto collected = CollectPeers(*record, true, peers); !collected) {
        return collected;
    }

    // 모든 단계를 한 잠금 아래에서 한다(id 검사도 Pump가 반영한 색인으로 본다).
    auto scope = BeginWrite();
    if (!scope) {
        return Result<void>::Failure(scope.Error());
    }

    Array<AssetMovePeer> moves(*allocator_);
    if (auto collected = CollectReplayPeers(*record, true, moves); !collected) {
        return collected;
    }

    // 아직 되돌리지 않은 임포트 출력 중 열린 것을 먼저 모두 닫는다(23장 STD51 — 열린 주 출력이
    // 추가 출력을 메모리로 참조하면 서비스 삭제가 force여도 거부한다). 거부면 아무 단계도 하지
    // 않았다. 복제 사본은 서로 참조하지 않으므로 단계마다 닫는다(22.5절).
    Array<AssetId> imported(*allocator_);
    for (usize index = 0; index < record->applied; ++index) {
        const AssetOperationStep& step = record->steps[index];
        if (step.kind == AssetOperationKind::Import && !step.id.IsNull()) {
            if (auto pushed = imported.TryPushBack(step.id); !pushed) {
                return pushed;
            }
        }
    }

    // 닫기 전에 삭제가 거부될 조건을 본다 — 거부될 undo 때문에 편집을 버리지 않는다(개정 5).
    if (!imported.IsEmpty()) {
        if (auto checked = CheckImportUndo(*record, mode, peers.View(), report); !checked) {
            return checked;
        }
    }

    if (auto closed = ClosePackages(imported.View(), DiscardsChanges(mode), report); !closed) {
        return closed;
    }

    // 단계의 삭제가 보고를 비우므로 먼저 닫은 결과를 끝에 다시 합친다.
    const bool closedFirst = report.closedPackage;
    const bool discardedFirst = report.discardedEdits;

    while (record->applied != 0) {
        const usize index = record->applied - 1;
        AssetOperationStep& step = record->steps[index];
        if (auto done = UndoStep(step, mode, peers.View(), moves.View(), report); !done) {
            FinishFailedReplay(*record, index, done, true, inRedo, report);
            return done;
        }

        record->applied = index;
        // 만든 패키지 파일이 휴지통에 들어가지 않았으면(이미 디스크에 없던 사본·임포트 출력) 다시
        // 할 수 없다.
        if (CreatesPackage(step.kind) && step.trashFile.IsEmpty()) {
            Log::Warning(LogEditorBackend,
                         "The {Kind} '{Path}' was undone without a trash file; it cannot be redone",
                         CreatedKindName(step.kind), report.path.View());
            history_.RemoveStep(*record, index);
        }
    }

    report.closedPackage = report.closedPackage || closedFirst;
    report.discardedEdits = report.discardedEdits || discardedFirst;
    if (record->steps.IsEmpty()) {
        history_.Drop(*record);
        report.droppedRecord = true;
    } else if (!inRedo) {
        history_.MoveUndoTopToRedo();
    }

    return Result<void>::Success();
}

Result<void> EditorAssetSession::Redo(AssetOperationReport& report, AssetDeleteMode mode) noexcept {
    report.Clear();
    if (!open_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (groupDepth_ != 0) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    bool inUndo = false;
    AssetOperationRecord* record = history_.RedoTarget(inUndo);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!inUndo) {
        if (auto reserved = history_.ReserveUndo(); !reserved) {
            return reserved;
        }
    }

    Array<AssetId> peers(*allocator_);
    if (auto collected = CollectPeers(*record, false, peers); !collected) {
        return collected;
    }

    auto scope = BeginWrite();
    if (!scope) {
        return Result<void>::Failure(scope.Error());
    }

    Array<AssetMovePeer> moves(*allocator_);
    if (auto collected = CollectReplayPeers(*record, false, moves); !collected) {
        return collected;
    }

    while (record->applied < record->steps.Size()) {
        const usize index = record->applied;
        AssetOperationStep& step = record->steps[index];
        if (auto done = RedoStep(step, mode, peers.View(), moves.View(), report); !done) {
            FinishFailedReplay(*record, index, done, false, inUndo, report);
            return done;
        }

        // 지운 파일이 휴지통에 들어가지 않았으면(이미 디스크에 없던 파일) 되돌릴 수 없다.
        if (step.kind == AssetOperationKind::Delete && step.trashFile.IsEmpty()) {
            Log::Warning(LogEditorBackend,
                         "The delete of '{Path}' was redone without a trash file; it cannot be "
                         "undone",
                         report.path.View());
            history_.RemoveStep(*record, index);
        } else {
            record->applied = index + 1;
        }
    }

    if (record->steps.IsEmpty()) {
        history_.Drop(*record);
        report.droppedRecord = true;
    } else if (!inUndo) {
        history_.MoveRedoTopToUndo();
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
