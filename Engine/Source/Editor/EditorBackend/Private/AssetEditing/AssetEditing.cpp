#include <EditorBackend/AssetEditing/AssetEditing.h>

#include <EditorBackend/EditorBackendLog.h>

#include <Core/Diagnostics/Log.h>
#include <Platform/Fatal.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>

namespace rocks::editor {

namespace {

// ids에 id가 있는지다.
bool ContainsId(Span<const AssetId> ids, AssetId id) noexcept {
    for (const AssetId each : ids) {
        if (each == id) {
            return true;
        }
    }

    return false;
}

// id 순으로 끼워 넣는다(이미 있으면 그대로다).
Result<void> InsertSorted(Array<AssetId>& ids, AssetId id) noexcept {
    usize at = 0;
    while (at < ids.Size() && GuidLess(ids[at].value, id.value)) {
        ++at;
    }

    if (at < ids.Size() && ids[at] == id) {
        return Result<void>::Success();
    }

    return ids.TryInsert(id, at);
}

// 편집 항목 하나의 실제 종류다(General 발행이면 항목마다, 아니면 발행의 종류).
EditChangeKind ItemKind(const EditBatch& batch, const EditItem& item) noexcept {
    return batch.kind == EditChangeKind::General ? item.kind : batch.kind;
}

bool IsInteractive(EditChangeKind kind) noexcept {
    return (static_cast<uint32>(kind) & static_cast<uint32>(EditChangeKind::Interactive)) != 0;
}

} // namespace

// 기록부는 집합 Registry 위에 만든다(집합이 Initialize된 뒤여야 한다).
AssetEditing::AssetEditing(Allocator& allocator, EditorPackageSet& set, EditDocuments& documents,
                           TransactionLimits limits, const AssetPreSaveHooks* preSave) noexcept
    : allocator_(allocator), preSave_(preSave), set_(set), registered_(documents),
      editing_(allocator, set.Registry(), set.Access(), limits), documents_(allocator),
      listeners_(allocator) {
}

void AssetEditing::SetInlineObjectInitializers(
    const InlineObjectInitializers* initializers) noexcept {
    initializers_ = initializers;
    for (const UniquePtr<AssetDocument>& document : documents_) {
        document->SetInlineObjectInitializers(initializers);
    }
}

AssetEditing::~AssetEditing() {
    if (notifying_ > 0) {
        platform::Fatal("Asset editing is destroyed inside its own document closing "
                        "notification");
    }

    if (started_ && set_.CloseGuard() == this) {
        set_.SetCloseGuard(nullptr);
    }

    if (started_) {
        if (set_.UndoRetention() == this) {
            set_.SetUndoRetention(nullptr);
        }

        History().SetRetainedBulkQuery({});
    }

    // 문서를 먼저 닫는다(선택 집합이 사라지기 전에 기록부의 선택 단계를 뗀다). 끌기가 남은 문서는
    // 문서 소멸자가 Fatal로 알린다. 떼기는 기록부 적용·통지 안에서만 실패한다 — 그 안의 소멸은
    // 계약 위반이다.
    for (usize index = documents_.Size(); index > 0; --index) {
        if (!History().DetachSteps(&documents_[index - 1]->Selection())) {
            platform::Fatal("Asset editing is destroyed while its transaction history is applying "
                            "or notifying; destroy it outside history callbacks");
        }

        DestroyDocument(index - 1);
    }

    if (started_) {
        History().SetPackageTracker(nullptr);
    }

    if (observing_) {
        editing_.Observers().Remove(*this);
    }
}

Result<void> AssetEditing::Start() noexcept {
    if (started_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (set_.CloseGuard() != nullptr) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 앞선 Start가 관찰자 추가에서 실패했으면 editing_은 이미 시작했다.
    if (!editing_.IsStarted()) {
        if (auto started = editing_.Start(); !started) {
            return started;
        }
    }

    if (auto added = editing_.Observers().Add(*this); !added) {
        return added;
    }

    observing_ = true;
    // 기록부는 방금 시작해 비어 있다(추적기는 빈 기록부에 건다).
    History().SetPackageTracker(this);
    set_.SetCloseGuard(this);
    set_.SetUndoRetention(this);
    EditorPackageSet* set = &set_;
    History().SetRetainedBulkQuery(TransactionHistory::RetainedBulkQuery::CreateLambda(
        [set](uint64 oldest) noexcept { return set->RetainedBulkBytes(oldest); }));
    started_ = true;
    return Result<void>::Success();
}

BulkRetention AssetEditing::RetentionOf(AssetId package) const noexcept {
    BulkRetention retention;
    retention.applied = editing_.History().AppliedCount();
    if (!editing_.History().PackageRange(package, retention.oldest, retention.newest)) {
        retention.oldest = 0;
        retention.newest = 0;
    }

    return retention;
}

Result<AssetDocument*> AssetEditing::OpenDocument(AssetId id) noexcept {
    if (!started_) {
        return Result<AssetDocument*>::Failure(ErrorCode::NotReady);
    }

    if (notifying_ > 0) {
        return Result<AssetDocument*>::Failure(ErrorCode::Busy);
    }

    if (AssetDocument* existing = FindDocument(id); existing != nullptr) {
        return Result<AssetDocument*>::Success(existing);
    }

    const EditorPackageInfo* info = set_.Find(id);
    if (info == nullptr) {
        return Result<AssetDocument*>::Failure(ErrorCode::NotFound);
    }

    // 레벨 패키지는 World 문서로만 연다(한 패키지의 dirty를 기록부 둘이 다루지 않게).
    ObjectRegistry& registry = set_.Registry();
    const ObjectAccessContext access = set_.Access();
    auto representative = registry.FindChild(access, info->package, "");
    if (!representative) {
        return Result<AssetDocument*>::Failure(representative.Error());
    }

    if (auto level = registry.Resolve<LevelAsset>(access, representative.Value()); level) {
        return Result<AssetDocument*>::Failure(ErrorCode::InvalidArgument);
    } else if (level.Error() != ErrorCode::TypeMismatch) {
        return Result<AssetDocument*>::Failure(level.Error());
    }

    if (auto reserved = documents_.TryReserve(documents_.Size() + 1); !reserved) {
        return Result<AssetDocument*>::Failure(reserved.Error());
    }

    auto made = UniquePtr<AssetDocument>::TryMake(allocator_, allocator_, editing_, set_, id,
                                                  info->package);
    if (!made) {
        return Result<AssetDocument*>::Failure(made.Error());
    }

    AssetDocument& document = *made.Value();
    document.SetInlineObjectInitializers(initializers_);
    if (auto started = document.Start(); !started) {
        return Result<AssetDocument*>::Failure(started.Error());
    }

    if (auto added = registered_.Register(document); !added) {
        return Result<AssetDocument*>::Failure(added.Error());
    }

    (void)documents_.TryPushBack(Move(made.Value()));
    return Result<AssetDocument*>::Success(&document);
}

AssetDocument* AssetEditing::FindDocument(AssetId id) const noexcept {
    const usize at = IndexOf(id);
    return at < documents_.Size() ? documents_[at].Get() : nullptr;
}

Result<void> AssetEditing::CloseDocument(AssetDocument& document) noexcept {
    if (notifying_ > 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const usize at = IndexOf(document.GetAssetId());
    if (at == documents_.Size() || documents_[at].Get() != &document) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (document.OpenDrags() != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (auto detached = History().DetachSteps(&document.Selection()); !detached) {
        return detached;
    }

    DestroyDocument(at);
    return Result<void>::Success();
}

Result<void> AssetEditing::Save(AssetId id, const AssetDatabaseLock& lock,
                                const EditorSaveOptions& options, Array<EditorWarning>* warnings,
                                AssetDiagnostic* failure, Array<AssetId>* alsoSaved) noexcept {
    if (alsoSaved != nullptr) {
        alsoSaved->Clear();
    }

    if (auto ready = CheckWriteReady(); !ready) {
        return ready;
    }

    Array<AssetId> first(allocator_);
    if (auto listed = set_.PendingSaves(id, first); !listed) {
        return listed;
    }

    bool blocked = IsDragging(id);
    for (AssetId one : first) {
        blocked = blocked || IsDragging(one);
    }

    if (blocked) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (alsoSaved != nullptr) {
        if (auto reserved = alsoSaved->TryReserve(first.Size()); !reserved) {
            return reserved;
        }
    }

    const auto saveOne = [&](AssetId one, const EditorSaveOptions& chosen) noexcept {
        if (auto prepared = RunPreSave(one, chosen.approvedDrops, warnings, failure); !prepared) {
            return prepared;
        }

        return set_.Save(one, lock, chosen, warnings, failure);
    };
    EditorSaveOptions firstOptions;
    // 승인은 패키지마다라 id 밖의 것에도 그대로 넘긴다.
    firstOptions.approvedDrops = options.approvedDrops;
    for (AssetId one : first) {
        if (auto saved = saveOne(one, firstOptions); !saved) {
            return saved;
        }

        if (alsoSaved != nullptr) {
            (void)alsoSaved->TryPushBack(one);
        }
    }

    return saveOne(id, options);
}

Result<void> AssetEditing::PrepareWrite(AssetId id, Array<EditorWarning>* warnings,
                                        AssetDiagnostic* failure) noexcept {
    if (auto ready = CheckWriteReady(); !ready) {
        return ready;
    }

    if (IsDragging(id)) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    return RunPreSave(id, {}, warnings, failure);
}

Result<void> AssetEditing::CheckWriteReady() const noexcept {
    if (!started_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (notifying_ > 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    return History().CheckIdle();
}

bool AssetEditing::IsDragging(AssetId id) const noexcept {
    const AssetDocument* document = FindDocument(id);
    return document != nullptr && document->OpenDrags() != 0;
}

Result<void> AssetEditing::RunPreSave(AssetId id, Span<const EditorApprovedDrop> approvedDrops,
                                      Array<EditorWarning>* warnings,
                                      AssetDiagnostic* failure) noexcept {
    // 열리지 않은 패키지는 집합 Save가 NotFound로 거부한다.
    const EditorPackageInfo* info = set_.Find(id);
    if (info == nullptr) {
        return Result<void>::Success();
    }

    // 조용히 낡은 파생 값으로 저장하지 않는다 — 실패는 모두 Error 로그 한 줄과 failure 진단(code
    // None·error·asset)이고 저장이 그 오류로 실패한다.
    // type은 아직 모르면 0이다.
    const auto fail = [id, failure](StringView stage, ErrorCode error, TypeId type) noexcept {
        Log::Error(LogEditorBackend,
                   "Preparing {Asset} (type {Type}) for saving failed ({Stage}): {Error}", id, type,
                   stage, ErrorCodeName(error));
        if (failure != nullptr) {
            *failure = AssetDiagnostic{};
            failure->error = error;
            failure->asset = id;
        }

        return Result<void>::Failure(error);
    };

    ObjectRegistry& registry = set_.Registry();
    const ObjectAccessContext access = set_.Access();
    auto representative = registry.FindChild(access, info->package, "");
    if (!representative) {
        // 대표 객체가 없는 패키지는 맞출 대상이 없다(두 hook 모두 대표 객체 타입에 건다).
        return representative.Error() == ErrorCode::NotFound
                   ? Result<void>::Success()
                   : fail("representative lookup", representative.Error(), TypeId{});
    }

    auto type = registry.AcquireType(access, representative.Value());
    if (!type) {
        return fail("type lookup", type.Error(), TypeId{});
    }

    const TypeId typeId = type.Value().Id();
    // hook은 기록하지 않는 편집 구간 안에서 쓴다(파생 값 — undo·redo 목록은 그대로).
    auto unrecorded = History().BeginUnrecorded();
    if (!unrecorded) {
        return fail("unrecorded edit scope", unrecorded.Error(), typeId);
    }

    // 대입한 필드를 알 수 없으므로 빈 목록이다. 대입한 그때만 하는 규칙(텍스처 묶음을 고르면 압축
    // 설정까지 바꾸기)은 저장마다 다시 하지 않는다.
    if (auto normalized = set_.NormalizeSettings(representative.Value(), id, {}); !normalized) {
        return fail("settings", normalized.Error(), typeId);
    }

    const AssetPreSaveHook* hook = preSave_ != nullptr ? preSave_->Find(typeId) : nullptr;
    if (hook == nullptr) {
        return Result<void>::Success();
    }

    if (auto ran = hook->Execute({id, representative.Value(), set_, warnings, approvedDrops});
        !ran) {
        return fail("hook", ran.Error(), typeId);
    }

    return Result<void>::Success();
}

Result<void> AssetEditing::ClosePackage(AssetId id, bool discard,
                                        AssetDiagnostic* failure) noexcept {
    if (!started_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (notifying_ > 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const EditorPackageInfo* info = set_.Find(id);
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if ((info->dirty || info->unsaved) && !discard) {
        if (failure != nullptr) {
            *failure = AssetDiagnostic{};
            failure->error = ErrorCode::InvalidArgument;
            failure->asset = id;
        }

        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 참조 검사는 집합이, 기록부·끌기 검사와 정리는 guard(CheckClose·OnClosed)가 한다.
    return set_.Close(id, failure);
}

Result<void> AssetEditing::Reload(AssetId id, bool discard, Array<EditorWarning>* warnings,
                                  AssetDiagnostic* failure) noexcept {
    auto fail = [failure, id](ErrorCode error, AssetId related = {}) noexcept {
        if (failure != nullptr) {
            *failure = AssetDiagnostic{};
            failure->error = error;
            failure->asset = id;
            failure->related = related;
        }

        return Result<void>::Failure(error);
    };

    if (!started_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (notifying_ > 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const EditorPackageInfo* info = set_.Find(id);
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 다시 읽을 파일이 없다(새 패키지·사라진 파일 — 19.6절).
    if (info->unsaved || info->missing) {
        return fail(ErrorCode::InvalidArgument);
    }

    Array<AssetId> closing(allocator_);
    if (auto collected = CollectReferencers(id, closing); !collected) {
        return fail(collected.Error());
    }

    Array<AssetId> reopen(allocator_);
    if (auto reserved = reopen.TryReserve(closing.Size()); !reserved) {
        return fail(reserved.Error());
    }

    for (const AssetId each : closing) {
        const EditorPackageInfo* member = set_.Find(each);
        // ClosePackage와 같은 식이다(새 패키지는 늘 dirty지만 그 불변식에 기대지 않는다).
        if ((member->dirty || member->unsaved) && !discard) {
            return fail(ErrorCode::InvalidArgument, each);
        }

        if (!member->unsaved && !member->missing) {
            (void)reopen.TryPushBack(each);
        }
    }

    if (auto idle = History().CheckIdle(); !idle) {
        return fail(idle.Error());
    }

    if (auto drags = CheckDrags(closing.View()); !drags) {
        return fail(drags.Error());
    }

    // 닫을 집합 밖의 열린 id(집합 표 순서 — id 순)를 남기고 닫는다.
    Array<AssetId> keep(allocator_);
    if (auto reserved = keep.TryReserve(set_.Count()); !reserved) {
        return fail(reserved.Error());
    }

    for (usize index = 0; index < set_.Count(); ++index) {
        if (!ContainsId(closing.View(), set_.At(index).id)) {
            (void)keep.TryPushBack(set_.At(index).id);
        }
    }

    if (auto closed = set_.CloseOpened(keep.View()); !closed) {
        return fail(closed.Error());
    }

    for (const AssetId each : reopen) {
        if (set_.Find(each) != nullptr) {
            continue;
        }

        if (auto opened = set_.Open(each, warnings, failure); !opened) {
            return Result<void>::Failure(opened.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> AssetEditing::AddListener(AssetEditingListener& listener) noexcept {
    if (notifying_ > 0) {
        platform::Fatal("An asset editing listener is added inside a document closing "
                        "notification");
    }

    for (const AssetEditingListener* each : listeners_) {
        if (each == &listener) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return listeners_.TryPushBack(&listener);
}

void AssetEditing::RemoveListener(AssetEditingListener& listener) noexcept {
    for (usize index = 0; index < listeners_.Size(); ++index) {
        if (listeners_[index] != &listener) {
            continue;
        }

        if (notifying_ > 0) {
            // 도는 중인 통지가 끝난 뒤 칸을 뺀다.
            listeners_[index] = nullptr;
        } else {
            (void)listeners_.TryRemoveAt(index, 1);
        }

        return;
    }
}

bool AssetEditing::PackageOf(ObjectHandle object, AssetId& package) const noexcept {
    auto outermost = set_.Registry().GetOutermost(set_.Access(), object);
    if (!outermost) {
        return false;
    }

    const EditorPackageInfo* info = set_.FindByPackage(outermost.Value());
    if (info == nullptr) {
        return false;
    }

    package = info->id;
    return true;
}

bool AssetEditing::State(AssetId package, PackageDirtyState& state) const noexcept {
    const EditorPackageInfo* info = set_.Find(package);
    if (info == nullptr) {
        return false;
    }

    // 빠진 패키지는 쓰이고 있어 dirty여도 고친 것이 아니다(고쳤다가 되돌리면 다시 빠져야 한다).
    state.dirty = info->withdrawn ? info->withdrawnEdited : info->dirty;
    state.unsaved = info->unsaved && !info->withdrawn;
    state.saves = info->saves;
    state.readOnly = info->readOnly || info->writeProtected;
    return true;
}

void AssetEditing::SetDirty(AssetId package, bool dirty) noexcept {
    // 닫힌 패키지는 무시한다(추적기 계약 — 집합이 NotFound를 돌려준다).
    (void)set_.SetDirty(package, dirty);
}

bool AssetEditing::AutosaveBlocked() noexcept {
    return started_ && !CheckIdle();
}

Result<void> AssetEditing::CheckIdle() const noexcept {
    if (auto ready = CheckWriteReady(); !ready) {
        return ready;
    }

    for (const UniquePtr<AssetDocument>& document : documents_) {
        if (document->OpenDrags() != 0) {
            return Result<void>::Failure(ErrorCode::Busy);
        }
    }

    return Result<void>::Success();
}

Result<void> AssetEditing::CheckClose(Span<const AssetId> ids) noexcept {
    if (notifying_ > 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (auto idle = History().CheckIdle(); !idle) {
        return idle;
    }

    return CheckDrags(ids);
}

Result<void> AssetEditing::CheckDrags(Span<const AssetId> ids) const noexcept {
    for (const AssetId id : ids) {
        if (const AssetDocument* document = FindDocument(id);
            document != nullptr && document->OpenDrags() != 0) {
            return Result<void>::Failure(ErrorCode::Busy);
        }
    }

    return Result<void>::Success();
}

Result<void> AssetEditing::CollectReferencers(AssetId id, Array<AssetId>& out) noexcept {
    out.Clear();
    if (auto pushed = out.TryPushBack(id); !pushed) {
        return pushed;
    }

    // 넓이 우선으로 넓힌다. 차례(pending)는 찾은 순서, out은 id 순 집합이다.
    Array<AssetId> pending(allocator_);
    Array<AssetId> direct(allocator_);
    if (auto pushed = pending.TryPushBack(id); !pushed) {
        return pushed;
    }

    for (usize next = 0; next < pending.Size(); ++next) {
        if (auto listed = set_.Referencers(pending[next], direct); !listed) {
            return listed;
        }

        for (const AssetId referencer : direct) {
            if (ContainsId(out.View(), referencer)) {
                continue;
            }

            if (auto inserted = InsertSorted(out, referencer); !inserted) {
                return inserted;
            }

            if (auto queued = pending.TryPushBack(referencer); !queued) {
                return queued;
            }
        }
    }

    return Result<void>::Success();
}

void AssetEditing::OnContentReplaced(AssetId id) noexcept {
    Log::Info(LogEditorBackend,
              "An import changed the open asset {Asset}; the asset undo history is cleared", id);
    // 기록 중이거나 적용 중이면 끝난 뒤에 비운다.
    History().RequestReset();
    // 그 에셋의 창과 그것을 보이는 다른 창, 레벨이 새 값을 읽게 한다.
    History().NoteReplaced(id);
}

void AssetEditing::OnClosed(Span<const AssetId> ids) noexcept {
    // CheckClose가 기록부가 쉬는 것을 보았다 — Reset은 실패하지 않아야 한다.
    if (auto reset = History().Reset(); !reset) {
        Log::Error(LogEditorBackend,
                   "The asset transaction history could not be reset after closing packages "
                   "({Error}); records may still point at closed objects",
                   ErrorCodeName(reset.Error()));
    }

    for (const AssetId id : ids) {
        const usize at = IndexOf(id);
        if (at == documents_.Size()) {
            continue;
        }

        if (auto detached = History().DetachSteps(&documents_[at]->Selection()); !detached) {
            Log::Error(LogEditorBackend,
                       "The selection steps of a closed asset document could not be detached "
                       "({Error})",
                       ErrorCodeName(detached.Error()));
        }

        DestroyDocument(at);
    }

    NotifyListeners(
        [ids](AssetEditingListener& listener) noexcept { listener.OnPackagesClosed(ids); });
}

template <typename Notify>
void AssetEditing::NotifyListeners(Notify&& notify) noexcept {
    ++notifying_;
    // 콜백이 구독을 풀면 그 칸이 빈다. 더하기는 막혀 있어 수는 그대로다.
    for (usize index = 0; index < listeners_.Size(); ++index) {
        if (AssetEditingListener* const listener = listeners_[index]) {
            notify(*listener);
        }
    }

    --notifying_;
    if (notifying_ > 0) {
        return;
    }

    for (usize index = listeners_.Size(); index > 0; --index) {
        if (listeners_[index - 1] == nullptr) {
            (void)listeners_.TryRemoveAt(index - 1, 1);
        }
    }
}

void AssetEditing::OnBeforeEdit(const EditBatch& batch) noexcept {
    (void)batch;
}

void AssetEditing::OnAfterEdit(const EditBatch& batch) noexcept {
    // undo는 기록한 값으로 되돌릴 뿐 새 명시 값이 아니다(override 단위는 undo로 지우지 않는다 —
    // 19.4절 한계). 끌기 갱신은 Commit에서 한 번 기록한다.
    if (batch.origin == EditOrigin::Undo) {
        return;
    }

    for (const EditObjectResult& result : batch.results) {
        if (result.write == EditWriteState::NotWritten) {
            continue;
        }

        for (const EditItem& item : batch.items) {
            if (IsInteractive(ItemKind(batch, item))) {
                continue;
            }

            // 패키지 밖 객체(Transient)는 기록할 곳이 없다(NotFound).
            if (auto recorded = set_.RecordOverride(result.object, item.path.steps);
                !recorded && recorded.Error() != ErrorCode::NotFound) {
                Log::Warning(LogEditorBackend,
                             "An edited path could not be recorded as an override ({Error}); the "
                             "value may be dropped on save when it equals the default",
                             ErrorCodeName(recorded.Error()));
            }
        }
    }
}

void AssetEditing::OnEditCancelled(const EditBatch& batch) noexcept {
    (void)batch;
}

usize AssetEditing::IndexOf(AssetId id) const noexcept {
    for (usize index = 0; index < documents_.Size(); ++index) {
        if (documents_[index]->GetAssetId() == id) {
            return index;
        }
    }

    return documents_.Size();
}

void AssetEditing::DestroyDocument(usize at) noexcept {
    AssetDocument& document = *documents_[at];
    NotifyListeners([&document](AssetEditingListener& listener) noexcept {
        listener.OnDocumentClosing(document);
    });

    registered_.Unregister(document);
    (void)documents_.TryRemoveAt(at, 1);
}

} // namespace rocks::editor
