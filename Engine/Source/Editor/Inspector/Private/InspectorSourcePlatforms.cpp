#include "InspectorSource.h"

#include "InspectorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <Object/PathKey.h>
#include <Object/PropertyPath.h>

// 플랫폼별 값(PerPlatformFloat·Int32·Bool) 행의 원본 몫이다(Docs/Design/RocksStrata 29장 ST6d 세부
// 10 ST6d8 — UE FPerPlatformPropertyCustomNodeBuilder): 덮어쓰기 이름 읽기·다시 읽기, 더할 수 있는
// 이름, 더하기·지우기.
namespace rocks::editor {

namespace {

// Transaction 제목이다(UE FPerPlatformPropertyCustomNodeBuilder).
constexpr StringView AddPlatformTitle = "Add Platform Override";
constexpr StringView RemovePlatformTitle = "Remove Platform Override";

// 명령 결과 Warning의 동작 글자다(AfterCommand "could not {Action} {Field}").
constexpr StringView AddPlatformAction = "add a platform override to";
constexpr StringView RemovePlatformAction = "remove the platform override";

// 머리 행 경로의 끝 단계(기본값)를 바꿔 만드는 덮어쓰기 Map 경로다. key가 있으면 그 이름의 값,
// 없으면 Map 필드다. 단계·키를 스스로 쥐고 키 wire는 빌린다. 명령이 도는 동안 표가 다시 지어질 수
// 있으면 KeepWires로 wire까지 쥔다.
struct PlatformPath {
    explicit PlatformPath(Allocator& allocator) noexcept : wires(allocator) {
    }

    PathStep steps[MaxPropertyPathSteps];
    PathKey keys[MaxPropertyPathSteps];
    usize stepCount = 0;
    usize keyCount = 0;
    // KeepWires가 베낀 키 wire다(키 순으로 이어 붙임).
    Array<uint8> wires;

    // path를 그대로 담는다.
    void Copy(PropertyPath path) noexcept {
        stepCount = path.steps.Size();
        keyCount = path.keys.Size();
        for (usize index = 0; index < stepCount; ++index) {
            steps[index] = path.steps[index];
        }

        for (usize index = 0; index < keyCount; ++index) {
            keys[index] = path.keys[index];
        }
    }

    // 키 wire를 베껴 표와 떼어 놓는다. 오류: 할당 실패.
    Result<void> KeepWires() noexcept {
        wires.Clear();
        for (usize index = 0; index < keyCount; ++index) {
            if (auto kept = wires.TryAppend(keys[index].wire); !kept) {
                return kept;
            }
        }

        // 다 붙인 뒤에 가리킨다(붙이는 동안 버퍼가 옮겨 다닌다).
        usize at = 0;
        for (usize index = 0; index < keyCount; ++index) {
            const usize bytes = keys[index].wire.Size();
            keys[index].wire = Span<const uint8>(wires.Data() + at, bytes);
            at += bytes;
        }

        return Result<void>::Success();
    }

    // 오류: 키가 경로 상한을 넘으면 CapacityExceeded다.
    Result<void> Set(PropertyPath head, const FieldSchema& map, Span<const uint8> key) noexcept {
        Copy(head);
        steps[stepCount - 1] = PathStep{.fieldId = map.id};
        if (key.IsEmpty()) {
            return Result<void>::Success();
        }

        if (keyCount >= MaxPropertyPathSteps) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        steps[stepCount - 1].index = static_cast<uint32>(keyCount);
        steps[stepCount - 1].selector = PathSelector::Key;
        keys[keyCount++] = PathKey{.kind = ValueKind::Name, .wire = key};
        return Result<void>::Success();
    }

    PropertyPath View() const noexcept {
        return PropertyPath{Span<const PathStep>(steps, stepCount),
                            Span<const PathKey>(keys, keyCount)};
    }
};

// Name 키 wire의 글자다(읽지 못하면 빈 글자 — None도 빈 글자).
StringView KeyWireText(Span<const uint8> wire) noexcept {
    auto read = ReadPathKey(PathKey{.kind = ValueKind::Name, .wire = wire});
    return read ? read.Value().text : StringView();
}

// names를 byte 순서로 놓는다(목록이 짧다 — 삽입 정렬).
void SortNames(Array<String>& names) noexcept {
    for (usize index = 1; index < names.Size(); ++index) {
        for (usize at = index;
             at > 0 && StringView::CompareBytes(names[at].View(), names[at - 1].View()) < 0; --at) {
            String moved = Move(names[at]);
            names[at] = Move(names[at - 1]);
            names[at - 1] = Move(moved);
        }
    }
}

} // namespace

Result<void> InspectorSource::ReadPlatformNames(uint32 group, PropertyPath mapPath,
                                                InspectorPlatformNames& out) const noexcept {
    out.names.Clear();
    out.hash = 0;
    ObjectRegistry& registry = Registry();
    const Span<const ObjectHandle> targets = TargetsOf(group);
    Array<FieldValue> keys(allocator_);
    // 이름마다 그 이름이 있는 대상 수다.
    Array<usize> present(allocator_);
    uint64 hash = 0;
    for (const ObjectHandle target : targets) {
        if (auto read = PathReadKeys(registry, Access(), target, mapPath, keys); !read) {
            return read;
        }

        hash = HashCombine(hash, static_cast<uint64>(keys.Size()));
        for (const FieldValue& key : keys) {
            Array<uint8> wire(allocator_);
            if (auto made = AppendValuePathKey(registry.Names(), allocator_, key, wire); !made) {
                return made;
            }

            const StringView text = KeyWireText(wire.View());
            hash = HashCombine(hash, HashStringBytes(text));
            usize at = 0;
            while (at < out.names.Size() &&
                   !EqualsIgnoringAsciiCase(KeyWireText(out.names[at].wire.View()), text)) {
                ++at;
            }

            if (at < out.names.Size()) {
                ++present[at];
                continue;
            }

            auto kept = out.names.TryPushBack(InspectorPlatformName{.wire = Move(wire)});
            if (kept) {
                kept = present.TryPushBack(usize{1});
            }

            if (!kept) {
                return kept;
            }
        }
    }

    for (usize index = 0; index < out.names.Size(); ++index) {
        out.names[index].partial = present[index] != targets.Size();
    }

    // 0은 "읽지 못함"이다.
    out.hash = hash != 0 ? hash : 1;
    return Result<void>::Success();
}

bool InspectorSource::QueryPlatforms(void* user, uint32 group, PropertyPath mapPath,
                                     InspectorPlatformNames& out) noexcept {
    return static_cast<bool>(
        static_cast<const InspectorSource*>(user)->ReadPlatformNames(group, mapPath, out));
}

void InspectorSource::ReadPlatformHeaders() noexcept {
    InspectorPlatformNames names(allocator_);
    for (InspectorNode& node : table_.nodes) {
        // 다시 짓기를 기다리는 표는 읽지 않는다(없어진 원소·unset Optional 안일 수 있다).
        if (!node.platformHeader || node.pathStale || structureChanged_) {
            continue;
        }

        PlatformPath map(allocator_);
        auto read = map.Set(table_.PathOf(node), *node.platformMap, {});
        if (read) {
            read = ReadPlatformNames(node.group, map.View(), names);
        }

        // 이름·순서가 지을 때와 다르면(더하기·지우기·실행 취소·다른 쪽 편집) 다시 짓는다.
        structureChanged_ = (read ? names.hash : 0) != node.platformNames;
        node.platformUnreadable = !read;
        if (!read && !structureChanged_) {
            WarnReadFailure(node, read.Error(), 1);
        }
    }
}

bool InspectorSource::CanEditPlatforms(const InspectorNode& node) const noexcept {
    return CanEdit() && !IsReadOnlyNode(node) && !node.conditionOff && !node.rowOff &&
           !node.pathStale && !node.unreadable;
}

void InspectorSource::LoadPlatformList() const noexcept {
    if (platformListState_ != PlatformList::Unknown) {
        return;
    }

    platformList_.Clear();
    if (editors_ == nullptr) {
        platformListState_ = PlatformList::Missing;
        return;
    }

    const bool registered = editors_->HasPlatformNames();
    auto listed = editors_->PlatformNames(platformList_);
    if (listed) {
        platformListState_ = PlatformList::Ready;
        return;
    }

    platformList_.Clear();
    platformListState_ = registered ? PlatformList::Failed : PlatformList::Missing;
}

Result<void> InspectorSource::PlatformChoices(uint64 key, Array<String>& out) const noexcept {
    out.Clear();
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!node->platformHeader) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (editors_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 메뉴를 펼칠 때마다 새로 읽는다(프로파일 파일이 생기거나 지워졌을 수 있다).
    if (auto listed = editors_->PlatformNames(out); !listed) {
        out.Clear();
        return listed;
    }

    for (usize index = out.Size(); index > 0; --index) {
        for (const uint32 child : node->children) {
            if (EqualsIgnoringAsciiCase(table_.nodes[child].displayName.View(),
                                        out[index - 1].View())) {
                // 범위 안 번호라 실패하지 않는다.
                (void)out.TryRemoveAt(index - 1);
                break;
            }
        }
    }

    SortNames(out);
    return Result<void>::Success();
}

bool InspectorSource::CanAddPlatform(uint64 key) const noexcept {
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr || !node->platformHeader || !CanEditPlatforms(*node)) {
        return false;
    }

    LoadPlatformList();
    if (platformListState_ != PlatformList::Ready) {
        // 목록 읽기 실패는 단추를 켜 둔다(펼치면 까닭을 알린다). 등록이 없으면 끈다.
        return platformListState_ == PlatformList::Failed;
    }

    for (const String& name : platformList_) {
        bool used = false;
        for (const uint32 child : node->children) {
            used = used ||
                   EqualsIgnoringAsciiCase(table_.nodes[child].displayName.View(), name.View());
        }

        if (!used) {
            return true;
        }
    }

    return false;
}

bool InspectorSource::CanRemovePlatform(uint64 key) const noexcept {
    const InspectorNode* node = table_.Find(key);
    return node != nullptr && node->platformOverride && CanEditPlatforms(*node);
}

Result<const InspectorNode*> InspectorSource::PlatformCommandNode(uint64 key,
                                                                  bool header) const noexcept {
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr) {
        return Result<const InspectorNode*>::Failure(ErrorCode::NotFound);
    }

    if (header ? !node->platformHeader : !node->platformOverride) {
        return Result<const InspectorNode*>::Failure(ErrorCode::Unsupported);
    }

    if (!CanEditPlatforms(*node)) {
        return Result<const InspectorNode*>::Failure(ErrorCode::PermissionDenied);
    }

    if (dragKey_ != 0) {
        return Result<const InspectorNode*>::Failure(ErrorCode::Busy);
    }

    return Result<const InspectorNode*>::Success(node);
}

Result<CommandResult> InspectorSource::AddPlatform(uint64 key, StringView platform) noexcept {
    if (platform.IsEmpty()) {
        return Result<CommandResult>::Failure(ErrorCode::InvalidArgument);
    }

    auto found = PlatformCommandNode(key, true);
    if (!found) {
        return Result<CommandResult>::Failure(found.Error());
    }

    const InspectorNode& node = *found.Value();
    Array<uint8> wire(allocator_);
    if (auto made = AppendPathKey({.kind = ValueKind::Name, .text = platform}, wire); !made) {
        return Result<CommandResult>::Failure(made.Error());
    }

    PlatformPath added(allocator_);
    auto ready = added.Set(table_.PathOf(node), *node.platformMap, wire.View());
    if (ready) {
        ready = added.KeepWires();
    }

    // 첫 쓰기부터 이름 목록이 바뀌어, 화면에 붙지 않은 보기는 명령 안에서 표를 다시 짓는다 — 그
    // 뒤로는 node를 쓰지 않는다.
    String field(allocator_);
    if (ready) {
        ready = field.TryAssign(node.persistId.View());
    }

    if (!ready) {
        return Result<CommandResult>::Failure(ready.Error());
    }

    // 이름이 없는 대상과 그 기본값이다(메뉴가 열린 사이 이름이 생긴 대상은 그대로 둔다).
    ObjectRegistry& registry = Registry();
    Array<ObjectHandle> targets(allocator_);
    Array<FieldValue> values(allocator_);
    for (const ObjectHandle target : TargetsOf(node)) {
        auto present = PathContains(registry, Access(), target, added.View());
        if (!present) {
            return Result<CommandResult>::Failure(present.Error());
        }

        if (present.Value()) {
            continue;
        }

        FieldValue value(allocator_);
        auto kept = PathRead(registry, Access(), target, table_.PathOf(node), value);
        if (kept) {
            kept = targets.TryPushBack(target);
        }

        if (kept) {
            kept = values.TryPushBack(Move(value));
        }

        if (!kept) {
            return Result<CommandResult>::Failure(kept.Error());
        }
    }

    if (targets.IsEmpty()) {
        return Result<CommandResult>::Success(
            CommandResult{.status = CommandStatus::Success, .revision = readRevision_});
    }

    // 대상마다 값이 달라 대상 하나씩 쓴다(열린 Transaction 안이라 undo는 하나 — 비율 쓰기와 같다).
    const CommandResult begun =
        commands_->BeginTransaction(Header(readRevision_, 0), AddPlatformTitle);
    if (!begun.IsSuccess()) {
        AfterCommand(field.View(), begun, AddPlatformAction);
        return Result<CommandResult>::Success(begun);
    }

    // 다시 지은 뒤 머리 행을 펼친다(ApplyShowAdvanced).
    expandPlatform_ = key;
    for (usize index = 0; index < targets.Size(); ++index) {
        const CommandResult written = commands_->SetProperty(
            Header(AnyRevision, begun.transactionId), Span<const ObjectHandle>(&targets[index], 1),
            added.View(), values[index], nullptr, AddPlatformTitle);
        if (!written.IsSuccess()) {
            expandPlatform_ = 0;
            CancelMembers(field.View(), begun.transactionId);
            AfterCommand(field.View(), written, AddPlatformAction);
            return Result<CommandResult>::Success(written);
        }
    }

    const CommandResult ended = commands_->EndTransaction(Header(AnyRevision, begun.transactionId));
    if (!ended.IsSuccess()) {
        expandPlatform_ = 0;
        CancelMembers(field.View(), begun.transactionId);
    }

    AfterCommand(field.View(), ended, AddPlatformAction);
    return Result<CommandResult>::Success(ended);
}

Result<CommandResult> InspectorSource::RemovePlatform(uint64 key) noexcept {
    auto found = PlatformCommandNode(key, false);
    if (!found) {
        return Result<CommandResult>::Failure(found.Error());
    }

    // 이름이 있는 대상 모두에서 지운다(UE는 첫 대상에서만 지운다 — ST6d8 쓰기).
    const InspectorNode& node = *found.Value();
    // 명령 안에서 표가 다시 지어질 수 있어 경로와 이름을 베낀다(AddPlatform과 같다).
    PlatformPath removed(allocator_);
    removed.Copy(table_.PathOf(node));
    String field(allocator_);
    auto ready = removed.KeepWires();
    if (ready) {
        ready = field.TryAssign(node.persistId.View());
    }

    if (!ready) {
        return Result<CommandResult>::Failure(ready.Error());
    }

    const PropertyPath path = removed.View();
    Array<ObjectHandle> targets(allocator_);
    for (const ObjectHandle target : TargetsOf(node)) {
        auto present = PathContains(Registry(), Access(), target, path);
        if (!present) {
            return Result<CommandResult>::Failure(present.Error());
        }

        if (!present.Value()) {
            continue;
        }

        if (auto kept = targets.TryPushBack(target); !kept) {
            return Result<CommandResult>::Failure(kept.Error());
        }
    }

    if (targets.IsEmpty()) {
        return Result<CommandResult>::Success(
            CommandResult{.status = CommandStatus::Success, .revision = readRevision_});
    }

    const CommandResult result = commands_->EditContainer(
        Header(readRevision_, 0), targets.View(), path, ContainerOp::Delete, RemovePlatformTitle);
    AfterCommand(field.View(), result, RemovePlatformAction);
    return Result<CommandResult>::Success(result);
}

} // namespace rocks::editor
