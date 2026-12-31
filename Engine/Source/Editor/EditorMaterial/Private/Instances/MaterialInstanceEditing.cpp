#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceEditing.h"

#include "../EditorMaterialLog.h"
#include "../Functions/MaterialFunctionInstanceSettings.h"
#include "../Functions/MaterialFunctionInstanceStandIn.h"
#include "MaterialInstanceAssets.h"
#include "MaterialInstanceRows.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorMaterial/MaterialInstanceObject.generated.h>
#include <EditorMaterial/MaterialParameterObject.generated.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialFunctionInstance.generated.h>
#include <Material/MaterialFunctionInstance.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
#include <MaterialCook/MaterialInstanceParameterList.h>
#include <MaterialCook/MaterialInstanceParameterWrite.h>
#include <MaterialSchema/MaterialAssetReference.generated.h>
#include <NodeGraph/GraphNameOrder.h>
#include <Object/FieldValueSame.h>
#include <Object/PropertyPath.h>

namespace rocks::editor {

struct MaterialInstanceEditing::PreparedWrite {
    explicit PreparedWrite(Allocator& allocator) noexcept : edits(allocator), assets(allocator) {
    }

    bool IsEmpty() const noexcept {
        return edits.IsEmpty() && !settings;
    }

    Array<MaterialInstanceRowEdit> edits;
    // edits와 같은 순서의 연 에셋이다.
    Array<ObjectHandle> assets;
    // 보이는 속성 객체의 값을 쓴다.
    bool settings = false;
    bool parentChanged = false;
    MaterialSettingAssets settingAssets;
};

namespace {

// 인스턴스 대리 Registry의 문맥 ID다(다른 Registry와 겹치지 않는 고정 값 — "MIPROXY1").
constexpr ContextId MaterialInstanceProxyContext{0x4d4950524f585931, 1};

// UE 글이다.
constexpr StringView ResetTitle = "Reset to Default";
constexpr StringView RemoveUnknownTitle = "Remove Unused Parameter Overrides";
constexpr StringView ParentField = "parent";
constexpr StringView FunctionParentField = "functionParent";
constexpr StringView AssetIdField = "assetId";

// 값이 결과에 닿는 파라미터를 바꾸는 종류다(줄이 숨거나 나타난다).
bool ChangesVisibility(const MaterialInstanceRow& row) noexcept {
    return row.kind == MaterialInstanceRowKind::Parameter &&
           (row.parameter.type == material::MaterialParameterType::StaticSwitch ||
            row.parameter.type == material::MaterialParameterType::StaticComponentMask ||
            row.parameter.type == material::MaterialParameterType::StaticEnum);
}

// 이름과 종류, 부른 함수의 이름이 같은가다(대소문자를 가리지 않는다).
bool HasSameName(const MaterialInstanceParameter& left,
                 const MaterialInstanceParameter& right) noexcept {
    // 레이어의 파라미터는 같은 레이어의 같은 자리에서만 같다.
    if (left.type != right.type || left.key.scope.kind != right.key.scope.kind ||
        !(left.key.scope.layer == right.key.scope.layer) ||
        left.calls.Size() != right.calls.Size() ||
        nodegraph::CompareNameText(left.name.View(), right.name.View()) != 0) {
        return false;
    }

    for (usize index = 0; index < left.calls.Size(); ++index) {
        if (nodegraph::CompareNameText(left.calls[index].View(), right.calls[index].View()) != 0) {
            return false;
        }
    }

    return true;
}

bool HasRow(Span<const MaterialInstanceRow> rows, const MaterialInstanceRow& wanted) noexcept {
    for (const MaterialInstanceRow& row : rows) {
        if (SameMaterialInstanceRow(row, wanted)) {
            return true;
        }
    }

    return false;
}

Result<void> AddField(Array<StringView>& fields, StringView field) noexcept {
    for (const StringView known : fields) {
        if (known == field) {
            return Result<void>::Success();
        }
    }

    return fields.TryPushBack(field);
}

// 옮길 override 하나다.
struct OverrideMove {
    const MaterialInstanceRow* from = nullptr;
    const MaterialInstanceRow* to = nullptr;
    ObjectHandle asset{};
};

// 에셋 참조 필드 path에서 그 id까지의 경로를 만든다. path에는 배열 번호나 키가 없다.
Result<void> AppendAssetId(const PropertyPath& path, PropertyPathBuffer& out) noexcept {
    if (path.steps.Size() >= MaxPropertyPathSteps) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const TypeSchema& reference = GeneratedType<material::MaterialAssetReference>::Schema();
    for (const FieldSchema& field : reference.fields) {
        const Span<const char> name = EffectiveToolName(field);
        if (StringView(name.Data(), name.Size()) != AssetIdField) {
            continue;
        }

        for (const PathStep& step : path.steps) {
            out.steps[out.count++] = step;
        }

        out.steps[out.count++].fieldId = field.id;
        return Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

// 어느 줄인지만 옮긴다. 파라미터는 종류와 키만 같으면 된다.
Result<void> CopyRowIdentity(const MaterialInstanceRow& from, MaterialInstanceRow& to) noexcept {
    to.kind = from.kind;
    to.key = from.key;
    to.parameter.type = from.parameter.type;
    return material::CopyParameterKey(from.parameter.key, to.parameter.key);
}

} // namespace

MaterialInstanceEditing::MaterialInstanceEditing(Allocator& allocator, EditorPackageSet& packages,
                                                 const MaterialCookCatalog& catalog,
                                                 EditCommands& commands,
                                                 AppliedAssetReader* applied) noexcept
    : allocator_(allocator), packages_(packages), catalog_(catalog), assetCommands_(commands),
      applied_(applied), dependencies_(allocator, applied), memory_(allocator),
      remembered_(allocator), layers_(allocator), liveTitle_(allocator) {
}

MaterialInstanceEditing::~MaterialInstanceEditing() noexcept {
    Stop();
}

Result<void> MaterialInstanceEditing::Start(EditDocument& document, ObjectHandle instance,
                                            LayerWriter&& layers) noexcept {
    if (document_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    // 대리 값의 Name이 에셋과 같은 pool이어야 그대로 옮긴다.
    ObjectRegistry& assets = packages_.Registry();
    if (assets.Names() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto started = [&]() noexcept -> Result<void> {
        if (assets.Resolve<MaterialFunctionInstance>(packages_.Access(), instance)) {
            const Result<AssetId> asset = MaterialAssetIdOf(packages_, instance);
            if (!asset) {
                return Result<void>::Failure(asset.Error());
            }

            auto standIn = UniquePtr<MaterialFunctionInstanceStandIn>::TryMake(
                allocator_, allocator_,
                MaterialFunctionInstanceStandIn::Sources{.packages = packages_,
                                                         .catalog = catalog_,
                                                         .instance = instance,
                                                         .asset = asset.Value(),
                                                         .applied = applied_});
            if (!standIn) {
                return Result<void>::Failure(standIn.Error());
            }

            standIn_ = Move(standIn.Value());
        }

        RegistryOptions options;
        options.names = assets.Names();
        auto objects = UniquePtr<ObjectRegistry>::TryMake(allocator_, allocator_, assets.Types(),
                                                          MaterialInstanceProxyContext, options);
        if (!objects) {
            return Result<void>::Failure(objects.Error());
        }

        objects_ = Move(objects.Value());
        auto made = UniquePtr<MaterialInstanceDocument>::TryMake(allocator_, allocator_, *objects_,
                                                                 document);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        document_ = Move(made.Value());
        if (auto begun = document_->Start(); !begun) {
            return begun;
        }

        document_->SetReadOnly(layers.IsBound());

        auto documents = UniquePtr<EditDocuments>::TryMake(allocator_, allocator_);
        if (!documents) {
            return Result<void>::Failure(documents.Error());
        }

        proxyDocuments_ = Move(documents.Value());
        if (auto registered = proxyDocuments_->Register(*document_); !registered) {
            return Result<void>::Failure(registered.Error());
        }

        auto commands = UniquePtr<EditCommands>::TryMake(allocator_, allocator_, *proxyDocuments_);
        if (!commands) {
            return Result<void>::Failure(commands.Error());
        }

        proxyCommands_ = Move(commands.Value());
        const struct {
            StringView name;
            Guid& id;
        } parents[] = {{ParentField, parentField_}, {FunctionParentField, functionParentField_}};
        for (const auto& parent : parents) {
            PropertyPathBuffer path;
            if (auto parsed = ParsePropertyPath(*objects_, objects_->OwnerAccess(),
                                                document_->Settings(), parent.name, path);
                !parsed) {
                return parsed;
            }

            parent.id = path.View().steps[0].fieldId;
        }

        if (auto added = document_->History().AddListener(*this); !added) {
            return added;
        }

        return document.AddListener(*this);
    }();
    if (!started) {
        Stop();
        return started;
    }

    owner_ = &document;
    instance_ = instance;
    layerWriter_ = Move(layers);
    rowsPending_ = true;
    Flush();
    return Result<void>::Success();
}

void MaterialInstanceEditing::Stop() noexcept {
    // 사라지는 중이다. 끌던 값은 버리고, 부른 쪽에는 더 알리지 않는다.
    onPending_ = {};
    onRowsChanged_ = {};
    onRejected_ = {};
    layerWriter_ = {};
    CancelLive();
    if (owner_ != nullptr) {
        owner_->RemoveListener(*this);
        owner_ = nullptr;
    }

    if (document_ != nullptr) {
        document_->History().RemoveListener(*this);
    }

    // 명령(열린 끌기를 되돌린다) → 문서 등록 해제 → 문서(대리 root를 놓는다) → Registry 순이다.
    proxyCommands_ = nullptr;
    if (proxyDocuments_ != nullptr && document_ != nullptr) {
        proxyDocuments_->Unregister(*document_);
    }

    proxyDocuments_ = nullptr;
    document_ = nullptr;
    if (objects_ != nullptr) {
        if (auto shut = objects_->Shutdown(objects_->OwnerAccess()); !shut) {
            Log::Error(LogEditorMaterial, "The instance registry did not shut down ({Error})",
                       ErrorCodeName(shut.Error()));
        }

        objects_ = nullptr;
    }

    standIn_ = nullptr;
}

Span<const MaterialInstanceRow> MaterialInstanceEditing::Rows() const noexcept {
    const MaterialInstanceDocument& document = *document_;
    return document.Rows();
}

void MaterialInstanceEditing::SetShowInherited(bool showInherited) noexcept {
    bool changed = false;
    (void)document_->Visit<MaterialInstanceObject>(
        document_->Settings(), [&](MaterialInstanceObject& settings) noexcept {
            changed = settings.showInherited != showInherited;
            settings.showInherited = showInherited;
        });
    if (changed) {
        document_->History().NoteUnrecorded();
    }
}

void MaterialInstanceEditing::OnTransactionEvent(const TransactionEvent& event) noexcept {
    switch (event.kind) {
    case TransactionEventKind::Started:
        // 끌기일 수 있다. 부른 쪽이 다음 프레임부터 Flush로 지금 값을 쓰게 한다.
        liveBlocked_ = false;
        if (!liveTitle_.TryAssign(event.title)) {
            liveTitle_.Clear();
        }

        (void)onPending_.ExecuteIfBound();
        return;
    case TransactionEventKind::Finalized:
    case TransactionEventKind::UndoApplied:
    case TransactionEventKind::RedoApplied:
        (void)WriteChanged(event.title);
        return;
    case TransactionEventKind::Canceled:
        // 취소한 끌기는 대리 값을 되돌렸다. 에셋도 되돌린다.
        CancelLive();
        return;
    default:
        return;
    }
}

void MaterialInstanceEditing::OnRevisionChanged(const EditDocument& document,
                                                uint64 revision) noexcept {
    (void)document;
    (void)revision;
    if (!writing_) {
        MarkPending(true);
    }
}

void MaterialInstanceEditing::MarkPending(bool rows) noexcept {
    rowsPending_ = rowsPending_ || rows;
    valuesPending_ = true;
    (void)onPending_.ExecuteIfBound();
}

bool MaterialInstanceEditing::IsDragging() const noexcept {
    return document_ != nullptr && document_->OpenDrags() != 0;
}

bool MaterialInstanceEditing::HasPending() const noexcept {
    return document_ != nullptr && (rowsPending_ || valuesPending_ || document_->OpenDrags() != 0);
}

Result<void> MaterialInstanceEditing::CollectChanges(PreparedWrite& write) noexcept {
    const Span<MaterialInstanceRow> rows = document_->Rows();
    for (usize index = 0; index < rows.Size(); ++index) {
        const MaterialInstanceRow& row = rows[index];
        const ObjectHandle object = document_->RowObject(index);
        if (object.IsNull()) {
            continue;
        }

        MaterialInstanceRowEdit edit;
        edit.row = index;
        if (auto taken = document_->Visit<MaterialParameterObject>(
                object,
                [&](const MaterialParameterObject& source) noexcept {
                    edit.value = TakeMaterialInstanceRow(row, source);
                });
            !taken) {
            return taken;
        }

        if (row.own.isOverridden && !edit.value.isOverridden) {
            edit.value.value = row.inherited;
            Remember(row);
        } else if (!row.own.isOverridden && edit.value.isOverridden) {
            (void)Recall(row, edit.value);
        }

        if (SameMaterialInstanceValue(row, row.own, edit.value)) {
            continue;
        }

        if (auto added = write.edits.TryPushBack(edit); !added) {
            return added;
        }
    }

    Result<void> compared = Result<void>::Success();
    const auto settings = document_->Visit<MaterialInstanceObject>(
        document_->Settings(), [&](MaterialInstanceObject& shown) noexcept {
            compared = document_->Visit<MaterialInstanceObject>(
                document_->StoredSettings(), [&](const MaterialInstanceObject& stored) noexcept {
                    write.settings = !SameMaterialSettings(shown, stored);
                    write.parentChanged =
                        !(shown.parent.assetId == stored.parent.assetId) ||
                        !(shown.functionParent.assetId == stored.functionParent.assetId);
                    if (!write.settings) {
                        return;
                    }

                    (void)document_->Visit<MaterialInstanceObject>(
                        document_->InheritedSettings(),
                        [&](const MaterialInstanceObject& inherited) noexcept {
                            memory_.Note(stored, inherited, shown);
                        });
                });
        });
    return settings ? Move(compared) : Result<void>::Failure(settings.Error());
}

Result<void> MaterialInstanceEditing::CheckParent(ObjectHandle parent) const noexcept {
    if (standIn_ != nullptr) {
        return CheckFunctionInstanceParent(packages_, instance_, parent);
    }

    ObjectRegistry& registry = packages_.Registry();
    const ObjectAccessContext access = packages_.Access();
    ObjectHandle current = parent;
    // 자기 자신도 사슬의 한 자리다.
    for (usize step = 1; step < MaxMaterialInstanceChain; ++step) {
        if (current == instance_) {
            return Result<void>::Failure(ErrorCode::CycleDetected);
        }

        if (current.IsNull() || registry.Resolve<Material>(access, current)) {
            return Result<void>::Success();
        }

        auto lease = registry.Resolve<MaterialInstance>(access, current);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        auto instance = lease.Value().Get();
        if (!instance) {
            return Result<void>::Failure(instance.Error());
        }

        current = instance.Value()->parent.Handle();
    }

    return Result<void>::Failure(ErrorCode::CapacityExceeded);
}

Result<void> MaterialInstanceEditing::Prepare(PreparedWrite& write) noexcept {
    const Span<MaterialInstanceRow> rows = document_->Rows();
    for (const MaterialInstanceRowEdit& edit : write.edits) {
        auto asset = OpenMaterialInstanceRowAsset(packages_, rows[edit.row], edit.value);
        if (!asset) {
            return Result<void>::Failure(asset.Error());
        }

        if (auto added = write.assets.TryPushBack(asset.Value()); !added) {
            return added;
        }
    }

    if (!write.settings) {
        return Result<void>::Success();
    }

    Result<void> opened = Result<void>::Success();
    if (auto visited = document_->Visit<MaterialInstanceObject>(
            document_->Settings(),
            [&](const MaterialInstanceObject& settings) noexcept {
                if (standIn_ == nullptr) {
                    opened = OpenMaterialSettingAssets(packages_, settings, write.settingAssets);
                    if (opened) {
                        opened = CheckPolyteMaterialSetting(packages_, instance_, settings);
                    }

                    return;
                }

                const auto parent = OpenMaterialAsset(packages_, settings.functionParent.assetId);
                if (parent) {
                    write.settingAssets.parent = parent.Value();
                } else {
                    opened = Result<void>::Failure(parent.Error());
                }
            });
        !visited) {
        return visited;
    }

    if (!opened) {
        return opened;
    }

    return write.parentChanged ? CheckParent(write.settingAssets.parent) : Result<void>::Success();
}

Result<void>
MaterialInstanceEditing::Edit(Span<const StringView> fields, StringView title, uint64 transaction,
                              const Delegate<Result<bool>(ObjectHandle, uint32)>& apply) noexcept {
    Array<Guid> ids(allocator_);
    for (const StringView field : fields) {
        PropertyPathBuffer path;
        if (auto parsed =
                ParsePropertyPath(packages_.Registry(), packages_.Access(), instance_, field, path);
            !parsed) {
            return parsed;
        }

        if (auto added = ids.TryPushBack(path.View().steps[0].fieldId); !added) {
            return added;
        }
    }

    CommandHeader header;
    header.document = owner_->Id();
    header.transactionId = transaction;
    const CommandResult result = assetCommands_.EditFields(
        header, Span<const ObjectHandle>(&instance_, 1), ids.View(), apply, title);
    if (result.IsSuccess()) {
        return Result<void>::Success();
    }

    // 까닭 코드가 없는 거절(읽기 전용 등)도 실패다.
    return Result<void>::Failure(result.error == ErrorCode::None ? ErrorCode::PermissionDenied
                                                                 : result.error);
}

Result<void> MaterialInstanceEditing::WriteInside(const PreparedWrite& write, StringView title,
                                                  uint64 transaction) noexcept {
    const Span<const MaterialInstanceRow> rows = Rows();
    if (!write.edits.IsEmpty()) {
        Array<StringView> fields(allocator_);
        for (const MaterialInstanceRowEdit& edit : write.edits) {
            if (auto added = AddField(fields, MaterialInstanceRowField(rows[edit.row])); !added) {
                return added;
            }
        }

        const auto body = Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
            [this, &write, &rows](ObjectHandle instance, uint32) noexcept -> Result<bool> {
                bool changed = false;
                for (usize index = 0; index < write.edits.Size(); ++index) {
                    const MaterialInstanceRowEdit& edit = write.edits[index];
                    auto written = WriteMaterialInstanceRow(packages_, instance, rows[edit.row],
                                                            edit.value, write.assets[index]);
                    if (!written) {
                        return written;
                    }

                    changed = changed || written.Value();
                }

                return Result<bool>::Success(changed);
            });
        if (auto edited = Edit(fields.View(), title, transaction, body); !edited) {
            return edited;
        }
    }

    if (!write.settings) {
        return Result<void>::Success();
    }

    const auto body = Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
        [this, &write](ObjectHandle instance, uint32) noexcept -> Result<bool> {
            Result<bool> written = Result<bool>::Success(false);
            auto visited = document_->Visit<MaterialInstanceObject>(
                document_->Settings(), [&](const MaterialInstanceObject& settings) noexcept {
                    written = standIn_ != nullptr
                                  ? WriteFunctionInstanceSettings(packages_, instance, settings,
                                                                  write.settingAssets.parent)
                                  : WriteMaterialSettings(packages_, instance, settings,
                                                          write.settingAssets);
                });
            return visited ? Move(written) : Result<bool>::Failure(visited.Error());
        });
    const Span<const StringView> fields =
        standIn_ != nullptr ? FunctionInstanceSettingFields() : MaterialSettingFields();
    if (auto edited = Edit(fields, title, transaction, body); !edited) {
        return edited;
    }

    return write.parentChanged ? MoveOverrides(title, transaction) : Result<void>::Success();
}

Result<void> MaterialInstanceEditing::MoveOverrides(StringView title, uint64 transaction) noexcept {
    MaterialInstanceRows listed(allocator_);
    if (auto made = ListRows(listed); !made) {
        // 새 부모를 읽을 수 없어도 부모는 바꾼다. override는 그대로 남고 창이 원인을 보인다.
        return made.Error() == ErrorCode::OutOfMemory ? Move(made) : Result<void>::Success();
    }

    const Span<const MaterialInstanceRow> before = Rows();
    Array<OverrideMove> moves(allocator_);
    Array<StringView> fields(allocator_);
    // 이름이 같은 파라미터가 여럿이면 순서대로 짝짓는다.
    const auto isMoved = [&moves](const MaterialInstanceRow& from) noexcept {
        for (const OverrideMove& move : moves) {
            if (move.from == &from) {
                return true;
            }
        }

        return false;
    };
    for (const MaterialInstanceRow& to : listed.rows) {
        if (to.kind != MaterialInstanceRowKind::Parameter || to.own.isOverridden) {
            continue;
        }

        for (const MaterialInstanceRow& from : before) {
            if (from.kind != MaterialInstanceRowKind::Parameter || !from.own.isOverridden ||
                !HasSameName(from.parameter, to.parameter) || HasRow(listed.rows.View(), from) ||
                isMoved(from)) {
                continue;
            }

            auto asset = OpenMaterialInstanceRowAsset(packages_, from, from.own);
            if (!asset) {
                return Result<void>::Failure(asset.Error());
            }

            if (auto added = moves.TryPushBack(
                    OverrideMove{.from = &from, .to = &to, .asset = asset.Value()});
                !added) {
                return added;
            }

            if (auto added = AddField(fields, MaterialInstanceRowField(to)); !added) {
                return added;
            }

            break;
        }
    }

    if (moves.IsEmpty()) {
        return Result<void>::Success();
    }

    const auto body = Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
        [this, &moves](ObjectHandle instance, uint32) noexcept -> Result<bool> {
            MaterialInstanceRowValue cleared;
            for (const OverrideMove& move : moves) {
                if (auto written =
                        WriteMaterialInstanceRow(packages_, instance, *move.from, cleared, {});
                    !written) {
                    return written;
                }
            }

            for (const OverrideMove& move : moves) {
                if (auto written = WriteMaterialInstanceRow(packages_, instance, *move.to,
                                                            move.from->own, move.asset);
                    !written) {
                    return written;
                }
            }

            return Result<bool>::Success(true);
        });
    return Edit(fields.View(), title, transaction, body);
}

Result<uint64> MaterialInstanceEditing::Begin(StringView title) noexcept {
    CommandHeader header;
    header.document = owner_->Id();
    const CommandResult begun = assetCommands_.BeginTransaction(header, title);
    if (begun.IsSuccess()) {
        return Result<uint64>::Success(begun.transactionId);
    }

    return Result<uint64>::Failure(begun.error == ErrorCode::None ? ErrorCode::PermissionDenied
                                                                  : begun.error);
}

Result<void> MaterialInstanceEditing::Finish(uint64 transaction, bool isWritten) noexcept {
    CommandHeader header;
    header.document = owner_->Id();
    header.transactionId = transaction;
    if (!isWritten && assetCommands_.CancelTransaction(header).IsSuccess()) {
        return Result<void>::Success();
    }

    // 다른 쪽이 연 묶음 안이면 취소할 수 없다. 자기 범위만 닫는다.
    const CommandResult ended = assetCommands_.EndTransaction(header);
    return ended.IsSuccess()
               ? Result<void>::Success()
               : Result<void>::Failure(ended.error == ErrorCode::None ? ErrorCode::PermissionDenied
                                                                      : ended.error);
}

Result<void> MaterialInstanceEditing::Write(PreparedWrite& write, StringView title,
                                            uint64 transaction) noexcept {
    auto prepared = Prepare(write);
    if (!prepared && transaction == 0) {
        return prepared;
    }

    writing_ = true;
    Result<uint64> open = transaction != 0 ? Result<uint64>::Success(transaction) : Begin(title);
    Result<void> written = Move(prepared);
    if (!open) {
        written = Result<void>::Failure(open.Error());
    } else {
        if (written) {
            written = WriteInside(write, title, open.Value());
        }

        auto finished = Finish(open.Value(), written.IsOk());
        if (written && !finished) {
            written = Move(finished);
        }
    }

    writing_ = false;
    return written;
}

void MaterialInstanceEditing::Accept(const PreparedWrite& write) noexcept {
    ++revision_;
    const Span<MaterialInstanceRow> rows = document_->Rows();
    bool changesRows = write.settings || liveChangesRows_;
    liveChangesRows_ = false;
    for (const MaterialInstanceRowEdit& edit : write.edits) {
        rows[edit.row].own = edit.value;
        changesRows = changesRows || ChangesVisibility(rows[edit.row]);
    }

    MarkPending(changesRows);
}

Result<void> MaterialInstanceEditing::Apply(PreparedWrite& write, StringView title) noexcept {
    const uint64 live = live_;
    live_ = 0;
    auto written = Write(write, title, live);
    if (written) {
        Accept(write);
        return written;
    }

    // 취소한 끌기는 앞서 쓴 값도 되돌렸다. 모두 다시 읽는다.
    liveChangesRows_ = false;
    MarkPending(true);
    Reject(title, written.Error());
    return written;
}

Result<void> MaterialInstanceEditing::WriteChanged(StringView title) noexcept {
    PreparedWrite write(allocator_);
    if (auto collected = CollectChanges(write); !collected) {
        CancelLive();
        MarkPending(true);
        Reject(title, collected.Error());
        return collected;
    }

    if (write.IsEmpty() && live_ == 0) {
        return Result<void>::Success();
    }

    return Apply(write, title);
}

void MaterialInstanceEditing::WriteLive() noexcept {
    if (liveBlocked_) {
        return;
    }

    PreparedWrite write(allocator_);
    if (!CollectChanges(write)) {
        // 끄는 동안의 실패는 놓을 때 다시 보고 알린다.
        liveBlocked_ = true;
        return;
    }

    if (write.IsEmpty()) {
        return;
    }

    // 다른 쪽이 연 Transaction에 끼지 않는다. 부모는 놓을 때 바꾼다.
    const bool canOpen = live_ != 0 || owner_->History().CheckIdle().IsOk();
    if (!canOpen || write.parentChanged || !Prepare(write)) {
        liveBlocked_ = true;
        return;
    }

    writing_ = true;
    if (live_ == 0) {
        if (auto begun = Begin(liveTitle_.View())) {
            live_ = begun.Value();
        }
    }

    const bool isWritten = live_ != 0 && WriteInside(write, liveTitle_.View(), live_).IsOk();
    writing_ = false;
    if (!isWritten) {
        // 앞서 쓴 값은 열린 Transaction에 남아 있다. 마지막 값은 놓을 때 쓴다.
        liveBlocked_ = true;
        return;
    }

    ++revision_;
    const Span<MaterialInstanceRow> rows = document_->Rows();
    liveChangesRows_ = liveChangesRows_ || write.settings;
    for (const MaterialInstanceRowEdit& edit : write.edits) {
        rows[edit.row].own = edit.value;
        liveChangesRows_ = liveChangesRows_ || ChangesVisibility(rows[edit.row]);
    }

    if (write.settings && !ReadStoredSettings()) {
        liveBlocked_ = true;
    }
}

void MaterialInstanceEditing::CancelLive() noexcept {
    if (live_ == 0) {
        return;
    }

    const uint64 transaction = live_;
    live_ = 0;
    liveChangesRows_ = false;
    writing_ = true;
    const auto finished = Finish(transaction, false);
    writing_ = false;
    if (!finished) {
        Log::Error(LogEditorMaterial, "A material instance drag was not canceled ({Error})",
                   ErrorCodeName(finished.Error()));
    }

    MarkPending(false);
}

void MaterialInstanceEditing::Reject(StringView title, ErrorCode error) noexcept {
    Log::Error(LogEditorMaterial, "A material instance edit ({Title}) was not written ({Error})",
               title, ErrorCodeName(error));
    (void)onRejected_.ExecuteIfBound(title, error);
}

void MaterialInstanceEditing::Flush() noexcept {
    if (document_ == nullptr) {
        return;
    }

    if (document_->OpenDrags() != 0) {
        WriteLive();
        return;
    }

    if (dependencies_.HasChanges(packages_)) {
        rowsPending_ = true;
    }

    if ((!rowsPending_ && !valuesPending_) || !document_->History().CheckIdle()) {
        return;
    }

    if (rowsPending_ ? ReadRows() : ReadValues()) {
        rowsPending_ = false;
        valuesPending_ = false;
    }
}

Result<ObjectHandle> MaterialInstanceEditing::OpenSource(bool isWhole) noexcept {
    if (standIn_ == nullptr) {
        return Result<ObjectHandle>::Success(instance_);
    }

    return isWhole ? standIn_->Refresh() : standIn_->RefreshValues();
}

AppliedAssetReader* MaterialInstanceEditing::SourceReader() const noexcept {
    return standIn_ != nullptr ? standIn_->Reader() : applied_;
}

ObjectHandle MaterialInstanceEditing::SourceFunction() const noexcept {
    return standIn_ != nullptr ? instance_ : ObjectHandle{};
}

Result<void> MaterialInstanceEditing::ListRows(MaterialInstanceRows& listed) noexcept {
    const Result<ObjectHandle> source = OpenSource(true);
    auto made = source ? ListMaterialInstanceRows(packages_, catalog_, source.Value(), listed,
                                                  SourceReader(), SourceFunction())
                       : Result<void>::Failure(source.Error());
    if (standIn_ != nullptr) {
        // 부모 함수 인스턴스는 임시 인스턴스의 목록에 없다.
        if (auto kept = listed.assets.TryAppend(standIn_->Assets()); !kept) {
            return kept;
        }
    }

    return made;
}

bool MaterialInstanceEditing::ReadRows() noexcept {
    MaterialInstanceRows listed(allocator_);
    const auto made = ListRows(listed);
    if (made.Error() == ErrorCode::Busy) {
        return false;
    }

    if (!made && made.Error() != listError_) {
        Log::Warning(LogEditorMaterial,
                     "The parameters of a material instance could not be read ({Error})",
                     ErrorCodeName(made.Error()));
    }

    if (auto tracked = dependencies_.Track(packages_, listed.assets.View()); !tracked) {
        Log::Error(LogEditorMaterial,
                   "The parents of a material instance could not be watched ({Error})",
                   ErrorCodeName(tracked.Error()));
    }

    const bool errorChanged = made.Error() != listError_;
    listError_ = made.Error();
    usesSubsurfaceProfile_ = listed.usesSubsurfaceProfile;
    usesSpecularProfile_ = listed.usesSpecularProfile;
    usesToonProfile_ = listed.usesToonProfile;
    if (auto read = ReadSettings(); !read) {
        Log::Error(LogEditorMaterial,
                   "The settings of a material instance could not be read ({Error})",
                   ErrorCodeName(read.Error()));
    }

    auto taken = TakeRows(listed);
    if (!taken) {
        Log::Error(LogEditorMaterial, "The rows of a material instance were not made ({Error})",
                   ErrorCodeName(taken.Error()));
        return taken.Error() != ErrorCode::Busy;
    }

    const auto layersChanged = ReadLayers();
    if (!layersChanged) {
        if (layersChanged.Error() == ErrorCode::Busy) {
            return false;
        }

        Log::Error(LogEditorMaterial,
                   "The layers of a material instance could not be read ({Error})",
                   ErrorCodeName(layersChanged.Error()));
    }

    ShowRows();
    NoteShown();
    if (taken.Value() || errorChanged || (layersChanged && layersChanged.Value())) {
        (void)onRowsChanged_.ExecuteIfBound();
    }

    return true;
}

Result<bool> MaterialInstanceEditing::TakeRows(MaterialInstanceRows& listed) noexcept {
    const Span<MaterialInstanceRow> rows = document_->Rows();
    bool looksSame = rows.Size() == listed.rows.Size();
    for (usize index = 0; looksSame && index < rows.Size(); ++index) {
        looksSame = LooksLikeMaterialInstanceRow(rows[index], listed.rows[index]);
    }

    const bool countChanged = unknownOverrides_ != listed.unknownOverrides;
    if (looksSame) {
        for (usize index = 0; index < rows.Size(); ++index) {
            rows[index] = Move(listed.rows[index]);
        }
    } else if (auto replaced = document_->Replace(Move(listed.rows)); !replaced) {
        return Result<bool>::Failure(replaced.Error());
    }

    unknownOverrides_ = listed.unknownOverrides;
    return Result<bool>::Success(!looksSame || countChanged);
}

bool MaterialInstanceEditing::AreLayersReadOnly() const noexcept {
    // 대리 문서는 layerWriter_가 있으면 늘 읽기 전용이다.
    return owner_ == nullptr ||
           (EditsOnlyLayers() ? owner_->IsReadOnly() : document_->IsReadOnly());
}

Result<bool> MaterialInstanceEditing::ReadLayers() noexcept {
    MaterialInstanceLayers read(allocator_);
    if (standIn_ == nullptr) {
        if (auto done = ReadMaterialInstanceLayers(packages_, instance_, read, applied_); !done) {
            return Result<bool>::Failure(done.Error());
        }
    }

    if (EditsOnlyLayers()) {
        // 노드의 레이어는 물려받은 것이 아니다.
        read.parent = MaterialLayerStackView(allocator_);
        for (MaterialLayerView& layer : read.own.layers) {
            layer.linkState = MaterialLayerLinkState::NotFromParent;
        }
    }

    if (SameMaterialInstanceLayers(layers_, read)) {
        return Result<bool>::Success(false);
    }

    layers_ = Move(read);
    return Result<bool>::Success(true);
}

bool MaterialInstanceEditing::ReadValues() noexcept {
    const Result<ObjectHandle> source = OpenSource(false);
    auto read = source ? ReadMaterialInstanceRowValues(packages_, source.Value(), document_->Rows(),
                                                       SourceReader(), SourceFunction())
                       : Result<void>::Failure(source.Error());
    if (read) {
        read = ReadSettings();
    }

    if (!read) {
        if (read.Error() == ErrorCode::Busy) {
            return false;
        }

        Log::Error(LogEditorMaterial,
                   "The values of a material instance could not be read ({Error})",
                   ErrorCodeName(read.Error()));
    }

    ShowRows();
    NoteShown();
    return true;
}

Result<void> MaterialInstanceEditing::ReadSettings() noexcept {
    ObjectHandle parent;
    if (standIn_ == nullptr) {
        auto lease = packages_.Registry().Resolve<MaterialInstance>(packages_.Access(), instance_);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        auto source = lease.Value().Get();
        if (!source) {
            return Result<void>::Failure(source.Error());
        }

        parent = source.Value()->parent.Handle();
    }

    Result<void> read = Result<void>::Success();
    const auto visited = document_->Visit<MaterialInstanceObject>(
        document_->InheritedSettings(), [&](MaterialInstanceObject& inherited) noexcept {
            // 부모를 읽지 못하면 기본값에 덮은 값을 얹어 보인다. 원인은 ListError가 알린다.
            if (auto made = ReadInheritedMaterialSettings(packages_, parent, inherited, applied_);
                made.Error() == ErrorCode::OutOfMemory || made.Error() == ErrorCode::Busy) {
                read = Move(made);
                return;
            }

            inherited.usesSubsurfaceProfile |= usesSubsurfaceProfile_;
            inherited.usesSpecularProfile |= usesSpecularProfile_;
            inherited.usesToonProfile |= usesToonProfile_;

            (void)document_->Visit<MaterialInstanceObject>(
                document_->Settings(), [&](MaterialInstanceObject& shown) noexcept {
                    read = ReadOwnSettings(inherited, shown);
                });
        });
    if (!visited || !read) {
        return visited ? Move(read) : Result<void>::Failure(visited.Error());
    }

    return ReadStoredSettings();
}

Result<void> MaterialInstanceEditing::ReadOwnSettings(const MaterialInstanceObject& inherited,
                                                      MaterialInstanceObject& out) noexcept {
    if (standIn_ == nullptr) {
        return ReadMaterialSettings(packages_, instance_, inherited, out);
    }

    // UE는 쓰임이 일반이면 부모를 숨긴다. 부모가 없으면 고를 수 있게 보인다.
    const auto& usage = standIn_->Usage();
    const bool showsParent = !usage || *usage != material::MaterialFunctionUsage::General;
    return ReadFunctionInstanceSettings(packages_, instance_, showsParent, out);
}

Result<void> MaterialInstanceEditing::ReadStoredSettings() noexcept {
    Result<void> read = Result<void>::Success();
    const auto visited = document_->Visit<MaterialInstanceObject>(
        document_->InheritedSettings(), [&](const MaterialInstanceObject& inherited) noexcept {
            (void)document_->Visit<MaterialInstanceObject>(
                document_->StoredSettings(), [&](MaterialInstanceObject& stored) noexcept {
                    read = ReadOwnSettings(inherited, stored);
                });
        });
    return visited ? Move(read) : Result<void>::Failure(visited.Error());
}

void MaterialInstanceEditing::ShowRows() noexcept {
    const Span<MaterialInstanceRow> rows = document_->Rows();
    for (usize index = 0; index < rows.Size(); ++index) {
        const ObjectHandle object = document_->RowObject(index);
        if (object.IsNull()) {
            continue;
        }

        if (auto shown = document_->Visit<MaterialParameterObject>(
                object,
                [&](MaterialParameterObject& target) noexcept {
                    ShowMaterialInstanceRow(rows[index], target);
                });
            !shown) {
            Log::Error(LogEditorMaterial, "A material instance value could not be shown ({Error})",
                       ErrorCodeName(shown.Error()));
        }
    }
}

void MaterialInstanceEditing::NoteShown() noexcept {
    ++revision_;
    // 대리 기록은 바꾸기 전 값을 담고 있다.
    if (auto reset = document_->History().Reset(); !reset) {
        Log::Error(LogEditorMaterial,
                   "The material instance edit history was not cleared ({Error})",
                   ErrorCodeName(reset.Error()));
    }

    document_->History().NoteUnrecorded();
}

void MaterialInstanceEditing::Remember(const MaterialInstanceRow& row) noexcept {
    for (RememberedValue& known : remembered_) {
        if (SameMaterialInstanceRow(known.row, row)) {
            known.value = row.own;
            return;
        }
    }

    RememberedValue value(allocator_);
    value.value = row.own;
    if (!CopyRowIdentity(row, value.row) || !remembered_.TryPushBack(Move(value))) {
        Log::Warning(LogEditorMaterial, "The value of a disabled parameter was not remembered");
    }
}

bool MaterialInstanceEditing::Recall(const MaterialInstanceRow& row,
                                     MaterialInstanceRowValue& out) const noexcept {
    for (const RememberedValue& known : remembered_) {
        if (SameMaterialInstanceRow(known.row, row)) {
            out = known.value;
            return true;
        }
    }

    return false;
}

bool MaterialInstanceEditing::Differs(ObjectHandle target, const PropertyPath& path) noexcept {
    if (const usize row = document_->FindRow(target); row != IndexNone) {
        return DiffersFromParent(Rows()[row]);
    }

    if (target != document_->Settings() || path.steps.IsEmpty() ||
        path.steps[0].fieldId == parentField_ || path.steps[0].fieldId == functionParentField_) {
        return false;
    }

    const ObjectAccessContext access = objects_->OwnerAccess();
    FieldValue shown(allocator_);
    FieldValue inherited(allocator_);
    PropertyPathBuffer asset;
    PropertyPath value = path;
    if (!PathRead(*objects_, access, target, value, shown)) {
        // 에셋 참조는 struct라 그 안의 id를 견준다.
        if (!AppendAssetId(path, asset)) {
            return false;
        }

        value = asset.View();
        if (!PathRead(*objects_, access, target, value, shown)) {
            return false;
        }
    }

    return PathRead(*objects_, access, document_->InheritedSettings(), value, inherited).IsOk() &&
           !SameFieldValue(shown, inherited);
}

Result<void> MaterialInstanceEditing::BeginEdit() noexcept {
    if (document_->IsReadOnly()) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    return CatchUp();
}

Result<void> MaterialInstanceEditing::CatchUp() noexcept {
    // 인스턴스의 지금 값에서 시작한다.
    Flush();
    return rowsPending_ || valuesPending_ || document_->OpenDrags() != 0 ||
                   !document_->History().CheckIdle()
               ? Result<void>::Failure(ErrorCode::Busy)
               : Result<void>::Success();
}

Result<void> MaterialInstanceEditing::Reset(Span<const ObjectHandle> targets,
                                            const PropertyPath& path) noexcept {
    if (auto ready = BeginEdit(); !ready) {
        return ready;
    }

    PreparedWrite write(allocator_);
    for (const ObjectHandle target : targets) {
        if (target == document_->Settings()) {
            if (auto copied = CopyInherited(path); !copied) {
                return copied;
            }

            continue;
        }

        const usize row = document_->FindRow(target);
        if (row == IndexNone) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (!DiffersFromParent(Rows()[row])) {
            continue;
        }

        MaterialInstanceRowEdit edit;
        edit.row = row;
        edit.value.isOverridden = Rows()[row].kind != MaterialInstanceRowKind::SceneTexture;
        edit.value.value = Rows()[row].inherited;
        if (auto added = write.edits.TryPushBack(edit); !added) {
            return added;
        }
    }

    if (auto collected = CollectChanges(write); !collected) {
        return collected;
    }

    if (write.IsEmpty()) {
        return Result<void>::Success();
    }

    auto applied = Apply(write, ResetTitle);
    // 부른 쪽이 바로 값을 읽으므로 지금 맞춘다.
    Flush();
    return applied;
}

Result<void> MaterialInstanceEditing::CopyInherited(const PropertyPath& path) noexcept {
    const ObjectAccessContext access = objects_->OwnerAccess();
    FieldValue inherited(allocator_);
    PropertyPathBuffer asset;
    PropertyPath value = path;
    if (!PathRead(*objects_, access, document_->InheritedSettings(), value, inherited)) {
        if (auto appended = AppendAssetId(path, asset); !appended) {
            return appended;
        }

        value = asset.View();
        if (auto read =
                PathRead(*objects_, access, document_->InheritedSettings(), value, inherited);
            !read) {
            return read;
        }
    }

    return PathWrite(*objects_, access, document_->Settings(), value, inherited);
}

Result<void> MaterialInstanceEditing::SetOverridden(Span<const usize> rows, bool isOverridden,
                                                    StringView title) noexcept {
    if (auto ready = BeginEdit(); !ready) {
        return ready;
    }

    PreparedWrite write(allocator_);
    for (const usize index : rows) {
        if (index >= Rows().Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const MaterialInstanceRow& row = Rows()[index];
        if (row.cell == MaterialInstanceCell::None ||
            row.kind == MaterialInstanceRowKind::SceneTexture ||
            row.own.isOverridden == isOverridden) {
            continue;
        }

        MaterialInstanceRowEdit edit;
        edit.row = index;
        edit.value.value = row.inherited;
        if (isOverridden) {
            (void)Recall(row, edit.value);
        } else {
            Remember(row);
        }

        edit.value.isOverridden = isOverridden;
        if (auto added = write.edits.TryPushBack(edit); !added) {
            return added;
        }
    }

    if (write.IsEmpty()) {
        return Result<void>::Success();
    }

    auto applied = Apply(write, title);
    Flush();
    return applied;
}

Result<void> MaterialInstanceEditing::WriteRows(Span<const MaterialInstanceRowEdit> edits,
                                                StringView title) noexcept {
    if (auto ready = BeginEdit(); !ready) {
        return ready;
    }

    PreparedWrite write(allocator_);
    for (const MaterialInstanceRowEdit& edit : edits) {
        if (edit.row >= Rows().Size() || Rows()[edit.row].cell == MaterialInstanceCell::None) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const MaterialInstanceRow& row = Rows()[edit.row];
        if (SameMaterialInstanceValue(row, row.own, edit.value)) {
            continue;
        }

        if (row.own.isOverridden && !edit.value.isOverridden) {
            Remember(row);
        }

        if (auto added = write.edits.TryPushBack(edit); !added) {
            return added;
        }
    }

    if (write.IsEmpty()) {
        return Result<void>::Success();
    }

    auto applied = Apply(write, title);
    Flush();
    return applied;
}

Result<void> MaterialInstanceEditing::ListOverrideFields(Array<StringView>& out) const noexcept {
    for (const material::MaterialParameterType type : MaterialParameterOverrideTypes()) {
        // 함수 인스턴스에는 그 필드가 없다.
        if (standIn_ != nullptr && type == material::MaterialParameterType::DynamicBool) {
            continue;
        }

        if (auto added = out.TryPushBack(MaterialParameterOverrideField(type)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> MaterialInstanceEditing::RemoveUnknownOverrides() noexcept {
    if (auto ready = BeginEdit(); !ready) {
        return ready;
    }

    // 부모를 읽지 못했으면 모든 override가 갈 곳이 없어 보인다. 지우지 않는다.
    if (listError_ != ErrorCode::None) {
        return Result<void>::Failure(listError_);
    }

    Array<MaterialInstanceParameter> known(allocator_);
    for (const MaterialInstanceRow& row : Rows()) {
        if (row.kind != MaterialInstanceRowKind::Parameter) {
            continue;
        }

        // 가리키는지 보는 데는 종류와 키만 쓴다.
        MaterialInstanceParameter parameter(allocator_);
        parameter.type = row.parameter.type;
        if (auto copied = material::CopyParameterKey(row.parameter.key, parameter.key); !copied) {
            return copied;
        }

        if (auto added = known.TryPushBack(Move(parameter)); !added) {
            return added;
        }
    }

    Array<StringView> fields(allocator_);
    if (auto listed = ListOverrideFields(fields); !listed) {
        return listed;
    }

    const auto body = Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
        [this, &known](ObjectHandle instance, uint32) noexcept {
            return RemoveUnknownParameterOverrides(packages_.Registry(), packages_.Access(),
                                                   instance, known.View());
        });
    writing_ = true;
    auto edited = Edit(fields.View(), RemoveUnknownTitle, 0, body);
    writing_ = false;
    MarkPending(true);
    if (!edited) {
        Reject(RemoveUnknownTitle, edited.Error());
    }

    Flush();
    return edited;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
