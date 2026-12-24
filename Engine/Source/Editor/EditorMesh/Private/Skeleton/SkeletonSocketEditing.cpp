#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletonSocketEditing.h"

#include "../EditorMeshLog.h"
#include "../MeshNotice.h"
#include "../Sockets/SocketNames.h"
#include "SkeletonSocketClip.h"
#include "SkeletonSocketSheet.h"
#include "SkeletonState.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace skeleton_socket_editing_file {

namespace {

// 새 소켓의 이름에 붙이는 글이다(UE FEditableSkeleton::HandleAddSocket).
constexpr StringView NewSocketSuffix = "Socket";
constexpr StringView NumberSeparator = "_";

bool IsBone(const SkeletonItemRef& ref) noexcept {
    return !ref.IsSocket();
}

} // namespace

} // namespace skeleton_socket_editing_file

using namespace skeleton_socket_editing_file;

Result<void> SkeletonSocketEditing::Start(StartArgs&& args) noexcept {
    if (args_.document != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.document == nullptr || args.mesh.IsNull() || !args.state) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = Move(args);
    return Result<void>::Success();
}

void SkeletonSocketEditing::Release() noexcept {
    args_ = {};
    picked_ = {};
}

void SkeletonSocketEditing::SetOnPicked(Delegate<void()>&& picked) noexcept {
    picked_ = Move(picked);
}

NamePool* SkeletonSocketEditing::Names() const noexcept {
    return args_.document != nullptr ? args_.document->History().Registry().Names() : nullptr;
}

ObjectHandle SkeletonSocketEditing::ObjectOf(SkeletonItemKind kind) const noexcept {
    if (args_.document == nullptr || kind == SkeletonItemKind::MeshSocket) {
        return args_.mesh;
    }

    const TransactionHistory& history = args_.document->History();
    auto borrowed =
        args_.document->History().Registry().Resolve<SkeletalMesh>(history.Access(), args_.mesh);
    if (!borrowed) {
        return {};
    }

    const auto mesh = borrowed.Value().Get();
    return mesh ? mesh.Value()->skeleton.Handle() : ObjectHandle{};
}

bool SkeletonSocketEditing::CanEdit(SkeletonItemKind kind) const noexcept {
    if (args_.document == nullptr || args_.packages == nullptr ||
        (kind == SkeletonItemKind::MeshSocket && args_.document->IsReadOnly())) {
        return false;
    }

    const ObjectHandle object = ObjectOf(kind);
    if (object.IsNull()) {
        return false;
    }

    // EditRecorded가 거절할 패키지면 미리 꺼 둔다.
    const auto outermost =
        args_.packages->Registry().GetOutermost(args_.packages->Access(), object);
    const EditorPackageInfo* const info =
        outermost ? args_.packages->FindByPackage(outermost.Value()) : nullptr;
    return info != nullptr && !info->readOnly && !info->writeProtected;
}

// ---- 고른 것과 부모 ----

Optional<SkeletonItemRef> SkeletonSocketEditing::SingleSocket() const noexcept {
    if (!args_.state) {
        return {};
    }

    const Span<const SkeletonItemRef> items = args_.state->Selection().Items();
    return items.Size() == 1 && items[0].IsSocket() ? Optional<SkeletonItemRef>(items[0])
                                                    : Optional<SkeletonItemRef>();
}

Optional<SkeletonItemRef> SkeletonSocketEditing::SingleBone() const noexcept {
    if (!args_.state) {
        return {};
    }

    const Span<const SkeletonItemRef> items = args_.state->Selection().Items();
    return items.Size() == 1 && IsBone(items[0]) ? Optional<SkeletonItemRef>(items[0])
                                                 : Optional<SkeletonItemRef>();
}

bool SkeletonSocketEditing::CanHold(SkeletonItemKind kind,
                                    const SkeletonItemRef& bone) const noexcept {
    if (!args_.state || !IsBone(bone)) {
        return false;
    }

    const SkeletonModel& model = args_.state->Model();
    const uint32 item = model.Find(bone);
    if (item == NoSkeletonItem) {
        return false;
    }

    // 가상 본은 두 에셋의 소켓이 모두 붙을 수 있다. 번호가 없는 본은 스켈레톤에 없다.
    const SkeletonItem& found = model.Items()[item];
    return bone.kind == SkeletonItemKind::VirtualBone ||
           (kind == SkeletonItemKind::MeshSocket
                ? found.inMesh
                : model.HasSkeleton() && found.number != NoSkeletonItem);
}

bool SkeletonSocketEditing::CanHold(SkeletonItemKind kind, Name bone) const noexcept {
    return CanHold(kind, SkeletonItemRef{.kind = SkeletonItemKind::Bone, .name = bone}) ||
           CanHold(kind, SkeletonItemRef{.kind = SkeletonItemKind::VirtualBone, .name = bone});
}

bool SkeletonSocketEditing::ParentFits(const SkeletonItemRef& socket,
                                       SkeletonItemKind kind) const noexcept {
    const SkeletonModel& model = args_.state->Model();
    const uint32 item = model.Find(socket);
    if (item == NoSkeletonItem || model.Items()[item].parent == NoSkeletonItem) {
        return false;
    }

    return CanHold(kind, model.Items()[model.Items()[item].parent].ref);
}

Result<Name> SkeletonSocketEditing::RootBone(SkeletonItemKind kind) const noexcept {
    // 항목은 메시의 본부터 있으므로 메시의 0번 본은 첫 항목이다. 스켈레톤의 번호는 number에 있다.
    const Span<const SkeletonItem> items = args_.state->Model().Items();
    for (usize index = 0; index < items.Size(); ++index) {
        const SkeletonItem& item = items[index];
        const bool first =
            kind == SkeletonItemKind::MeshSocket ? index == 0 && item.inMesh : item.number == 0;
        if (item.ref.kind == SkeletonItemKind::Bone && first) {
            return Result<Name>::Success(item.ref.name);
        }
    }

    return Result<Name>::Failure(ErrorCode::NotFound);
}

Result<Name> SkeletonSocketEditing::FreeName(const SkeletonSocketSheet& sheet, StringView base,
                                             bool tryBase) const noexcept {
    return FindFreeSocketName(allocator_, *Names(), base, NumberSeparator, tryBase, sheet.Count(),
                              SocketNameUsed::CreateLambda(
                                  [&sheet](Name name) noexcept { return sheet.IsNameUsed(name); }));
}

Result<Name> SkeletonSocketEditing::FreeName(const SkeletonSocketSheet& sheet,
                                             Name base) const noexcept {
    if (!sheet.IsNameUsed(base)) {
        return Result<Name>::Success(base);
    }

    const auto text = Names()->Acquire(base);
    if (!text) {
        return Result<Name>::Failure(text.Error());
    }

    // 번호가 있는 이름은 번호를 떼고 다시 센다("Grip_0" → "Grip_1"). 밑이름은 비어 있어도 쓰지
    // 않는다: 복제한 것의 이름이 원래 것보다 앞서 보인다.
    return FreeName(sheet, SplitNameText(text.Value().View()).base, false);
}

// ---- 고치기 ----

Result<void> SkeletonSocketEditing::Edit(StringView title, const SheetEdit& apply) noexcept {
    if (args_.document == nullptr || args_.packages == nullptr || Names() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto edited = EditSheet(title, apply);
    return edited ? Move(edited) : NotifyFailed(title, edited.Error());
}

Result<void> SkeletonSocketEditing::EditSheet(StringView title, const SheetEdit& apply) noexcept {
    // 알림이 창을 닫을 수 있으므로 상태를 쥔다.
    const SharedPtr<SkeletonState> state = args_.state;
    SkeletonSocketSheet sheet(allocator_);
    Array<SkeletonItemRef> select(allocator_);
    if (auto read = sheet.Read(*args_.document, args_.mesh); !read) {
        return read;
    }

    if (auto applied = apply.Execute(sheet, select); !applied) {
        return applied;
    }

    for (const SkeletonItemKind kind :
         {SkeletonItemKind::SkeletonSocket, SkeletonItemKind::MeshSocket}) {
        if (sheet.Side(kind).changed && !CanEdit(kind)) {
            return Result<void>::Failure(ErrorCode::PermissionDenied);
        }
    }

    if (auto written = sheet.Write(*args_.document, *args_.packages, title); !written) {
        return written;
    }

    // 상태는 쓰는 동안 새 소켓을 읽었다.
    if (!select.IsEmpty()) {
        state->Selection().Select(Move(select));
        picked_.ExecuteIfBound();
    }

    return Result<void>::Success();
}

Result<void> SkeletonSocketEditing::NotifyFailed(StringView action, ErrorCode error) noexcept {
    Log::Warning(LogEditorMesh, "\"{Action}\" did not change the sockets: {Error}", action,
                 ErrorCodeName(error));
    ShowMeshNotice(allocator_, args_.window, SocketEditFailedText());
    return Result<void>::Failure(error);
}

bool SkeletonSocketEditing::CanAdd() const noexcept {
    const Optional<SkeletonItemRef> bone = SingleBone();
    // 만들어도 보이지 않는 거르기에서는 끈다(UE와 같다).
    if (!bone.HasValue() || args_.state->SocketFilter() == SkeletonSocketFilter::Mesh ||
        args_.state->SocketFilter() == SkeletonSocketFilter::None) {
        return false;
    }

    return CanHold(SkeletonItemKind::SkeletonSocket, bone.Value()) &&
           CanEdit(SkeletonItemKind::SkeletonSocket);
}

Result<void> SkeletonSocketEditing::Add() noexcept {
    if (!CanAdd()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Name bone = SingleBone().Value().name;
    return Edit("Add Socket to Skeleton",
                SheetEdit::CreateLambda([this, bone](SkeletonSocketSheet& sheet,
                                                     Array<SkeletonItemRef>& select) noexcept {
                    const auto text = Names()->Acquire(bone);
                    if (!text) {
                        return Result<void>::Failure(text.Error());
                    }

                    const auto base =
                        TryFormat(allocator_, "{}{}", text.Value().View(), NewSocketSuffix);
                    if (!base) {
                        return Result<void>::Failure(base.Error());
                    }

                    const auto name = FreeName(sheet, base.Value().View(), true);
                    if (!name) {
                        return Result<void>::Failure(name.Error());
                    }

                    BoneSocket socket;
                    socket.name = name.Value();
                    socket.boneName = bone;
                    if (auto added = sheet.Add(SkeletonItemKind::SkeletonSocket, socket); !added) {
                        return added;
                    }

                    return select.TryPushBack(
                        {.kind = SkeletonItemKind::SkeletonSocket, .name = socket.name});
                }));
}

bool SkeletonSocketEditing::CanDelete() const noexcept {
    if (!args_.state) {
        return false;
    }

    bool any = false;
    for (const SkeletonItemRef& ref : args_.state->Selection().Items()) {
        if (ref.IsSocket()) {
            any = true;
            if (!CanEdit(ref.kind)) {
                return false;
            }
        }
    }

    return any;
}

Result<void> SkeletonSocketEditing::DeleteSelected() noexcept {
    if (!CanDelete()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Edit("Delete Sockets", SheetEdit::CreateLambda([this](SkeletonSocketSheet& sheet,
                                                                 Array<SkeletonItemRef>&) noexcept {
                    // 지운 소켓은 상태가 고른 것에서 뺀다.
                    for (const SkeletonItemRef& ref : args_.state->Selection().Items()) {
                        if (ref.IsSocket()) {
                            (void)sheet.Remove(ref);
                        }
                    }

                    return Result<void>::Success();
                }));
}

bool SkeletonSocketEditing::CanCreateMeshSocket() const noexcept {
    const Optional<SkeletonItemRef> socket = SingleSocket();
    if (!socket.HasValue() || socket.Value().kind != SkeletonItemKind::SkeletonSocket) {
        return false;
    }

    const SkeletonModel& model = args_.state->Model();
    const uint32 item = model.Find(socket.Value());
    return item != NoSkeletonItem && !model.Items()[item].shared &&
           ParentFits(socket.Value(), SkeletonItemKind::MeshSocket) &&
           CanEdit(SkeletonItemKind::MeshSocket);
}

Result<void> SkeletonSocketEditing::CreateMeshSocket() noexcept {
    if (!CanCreateMeshSocket()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const SkeletonItemRef from = SingleSocket().Value();
    return Edit("Create Mesh Socket",
                SheetEdit::CreateLambda(
                    [from](SkeletonSocketSheet& sheet, Array<SkeletonItemRef>& select) noexcept {
                        const BoneSocket* const socket = sheet.Find(from);
                        if (socket == nullptr) {
                            return Result<void>::Failure(ErrorCode::NotFound);
                        }

                        if (auto added = sheet.Add(SkeletonItemKind::MeshSocket, *socket); !added) {
                            return added;
                        }

                        return select.TryPushBack(
                            {.kind = SkeletonItemKind::MeshSocket, .name = from.name});
                    }));
}

bool SkeletonSocketEditing::CanRemoveMeshSocket() const noexcept {
    const Optional<SkeletonItemRef> socket = SingleSocket();
    if (!socket.HasValue() || socket.Value().kind != SkeletonItemKind::MeshSocket) {
        return false;
    }

    const SkeletonModel& model = args_.state->Model();
    const uint32 item = model.Find(socket.Value());
    return item != NoSkeletonItem && model.Items()[item].shared &&
           CanEdit(SkeletonItemKind::MeshSocket);
}

Result<void> SkeletonSocketEditing::RemoveMeshSocket() noexcept {
    if (!CanRemoveMeshSocket()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const SkeletonItemRef from = SingleSocket().Value();
    return Edit("Delete Sockets",
                SheetEdit::CreateLambda(
                    [from](SkeletonSocketSheet& sheet, Array<SkeletonItemRef>& select) noexcept {
                        if (!sheet.Remove(from)) {
                            return Result<void>::Failure(ErrorCode::NotFound);
                        }

                        return select.TryPushBack(
                            {.kind = SkeletonItemKind::SkeletonSocket, .name = from.name});
                    }));
}

bool SkeletonSocketEditing::CanPromote() const noexcept {
    const Optional<SkeletonItemRef> socket = SingleSocket();
    if (!socket.HasValue() || socket.Value().kind != SkeletonItemKind::MeshSocket) {
        return false;
    }

    const SkeletonModel& model = args_.state->Model();
    const uint32 item = model.Find(socket.Value());
    return item != NoSkeletonItem && !model.Items()[item].shared &&
           ParentFits(socket.Value(), SkeletonItemKind::SkeletonSocket) &&
           CanEdit(SkeletonItemKind::SkeletonSocket);
}

Result<void> SkeletonSocketEditing::Promote() noexcept {
    if (!CanPromote()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const SkeletonItemRef from = SingleSocket().Value();
    return Edit("Promote Socket", SheetEdit::CreateLambda([from](SkeletonSocketSheet& sheet,
                                                                 Array<SkeletonItemRef>&) noexcept {
                    const BoneSocket* const socket = sheet.Find(from);
                    return socket != nullptr ? sheet.Add(SkeletonItemKind::SkeletonSocket, *socket)
                                             : Result<void>::Failure(ErrorCode::NotFound);
                }));
}

// ---- 이름과 부모 ----

Optional<SkeletonItemRef> SkeletonSocketEditing::RenameTarget() const noexcept {
    const Optional<SkeletonItemRef> socket = SingleSocket();
    return socket.HasValue() && CanEdit(socket.Value().kind) ? socket : Optional<SkeletonItemRef>();
}

bool SkeletonSocketEditing::ValidateName(const SkeletonItemRef& socket, StringView text,
                                         Text& error) const noexcept {
    const auto used = SocketNameUsed::CreateLambda([this, &socket](Name name) noexcept {
        const SkeletonItemRef other{.kind = socket.kind, .name = name};
        return other != socket && args_.state->Model().Find(other) != NoSkeletonItem;
    });
    return ValidateSocketName(Names(), text, used, error);
}

Result<void> SkeletonSocketEditing::Rename(const SkeletonItemRef& socket, StringView text,
                                           bool pick) noexcept {
    NamePool* const names = Names();
    Text error;
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (args_.state->Model().Find(socket) == NoSkeletonItem || !ValidateName(socket, text, error)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    constexpr StringView Title = "Rename Socket";
    const auto renamed = names->TryIntern(text.TrimAscii());
    if (!renamed) {
        return NotifyFailed(Title, renamed.Error());
    }

    const Name name = renamed.Value();
    return Edit(Title, SheetEdit::CreateLambda([this, &socket, pick,
                                                &name](SkeletonSocketSheet& sheet,
                                                       Array<SkeletonItemRef>& select) noexcept {
                    BoneSocket* const found = sheet.Find(socket);
                    if (found == nullptr) {
                        return Result<void>::Failure(ErrorCode::NotFound);
                    }

                    // 대소문자만 바꾼 이름은 같은 이름이지만 보이는 글이 다르다.
                    if (found->name.displayId != name.displayId) {
                        found->name = name;
                        sheet.Side(socket.kind).changed = true;
                    }

                    const SkeletonItemRef next{.kind = socket.kind, .name = name};
                    if (pick) {
                        return select.TryPushBack(next);
                    }

                    // 고른 것 가운데 있으면 그 자리를 새 이름이 잇는다.
                    const SkeletonSelection& picked = args_.state->Selection();
                    if (picked.IsSelected(socket)) {
                        for (const SkeletonItemRef& item : picked.Items()) {
                            if (auto added = select.TryPushBack(item == socket ? next : item);
                                !added) {
                                return added;
                            }
                        }
                    }

                    return Result<void>::Success();
                }));
}

bool SkeletonSocketEditing::CanDrop(const SkeletonItemRef& socket, const SkeletonItemRef& bone,
                                    bool duplicate) const noexcept {
    if (!socket.IsSocket() || !CanHold(socket.kind, bone) || !CanEdit(socket.kind)) {
        return false;
    }

    const SkeletonModel& model = args_.state->Model();
    const uint32 item = model.Find(socket);
    if (item == NoSkeletonItem) {
        return false;
    }

    const uint32 parent = model.Items()[item].parent;
    return duplicate || parent == NoSkeletonItem || model.Items()[parent].ref != bone;
}

Result<void> SkeletonSocketEditing::Reparent(const SkeletonItemRef& socket,
                                             const SkeletonItemRef& bone, bool keepPlace) noexcept {
    if (!CanDrop(socket, bone, false)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Edit("Re-parent Socket", SheetEdit::CreateLambda([this, &socket, &bone, keepPlace](
                                                                SkeletonSocketSheet& sheet,
                                                                Array<SkeletonItemRef>&) noexcept {
                    BoneSocket* const found = sheet.Find(socket);
                    if (found == nullptr) {
                        return Result<void>::Failure(ErrorCode::NotFound);
                    }

                    if (keepPlace) {
                        if (auto kept = KeepSocketPlace(*args_.document, args_.mesh, socket.kind,
                                                        bone.name, *found);
                            !kept) {
                            return kept;
                        }
                    }

                    found->boneName = bone.name;
                    sheet.Side(socket.kind).changed = true;
                    return Result<void>::Success();
                }));
}

Result<void> SkeletonSocketEditing::DuplicateTo(const SkeletonItemRef& socket,
                                                const SkeletonItemRef& bone) noexcept {
    if (!CanDrop(socket, bone, true)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Edit(
        "Copy Socket",
        SheetEdit::CreateLambda([this, &socket, &bone](SkeletonSocketSheet& sheet,
                                                       Array<SkeletonItemRef>& select) noexcept {
            const BoneSocket* const found = sheet.Find(socket);
            if (found == nullptr) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            BoneSocket copy = *found;
            const auto name = FreeName(sheet, copy.name);
            if (!name) {
                return Result<void>::Failure(name.Error());
            }

            copy.name = name.Value();
            copy.boneName = bone.name;
            if (auto added = sheet.Add(socket.kind, copy); !added) {
                return added;
            }

            return select.TryPushBack({.kind = socket.kind, .name = copy.name});
        }));
}

Result<void> SkeletonSocketEditing::AppendParents(SkeletonItemKind kind,
                                                  Array<SkeletonItemRef>& out) const noexcept {
    if (!args_.state) {
        return Result<void>::Success();
    }

    for (const SkeletonItem& item : args_.state->Model().Items()) {
        if (CanHold(kind, item.ref)) {
            if (auto added = out.TryPushBack(item.ref); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

// ---- 클립보드 ----

bool SkeletonSocketEditing::CanCopy() const noexcept {
    if (!args_.state || args_.platform.writeClipboardText == nullptr) {
        return false;
    }

    for (const SkeletonItemRef& ref : args_.state->Selection().Items()) {
        if (ref.IsSocket()) {
            return true;
        }
    }

    return false;
}

Result<void> SkeletonSocketEditing::CopySelected() noexcept {
    if (!CanCopy() || Names() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SkeletonSocketSheet sheet(allocator_);
    Array<SkeletonSocketClipEntry> entries(allocator_);
    Result<void> copied = sheet.Read(*args_.document, args_.mesh);
    for (const SkeletonItemRef& ref : args_.state->Selection().Items()) {
        const BoneSocket* const socket = copied ? sheet.Find(ref) : nullptr;
        if (socket != nullptr) {
            copied = entries.TryPushBack(
                {.onSkeleton = ref.kind == SkeletonItemKind::SkeletonSocket, .socket = *socket});
        }
    }

    StringBuilder<512> text(allocator_);
    if (copied) {
        const Array<SkeletonSocketClipEntry>& written = entries;
        copied = WriteSkeletonSocketText(written.View(), *Names(), text);
    }

    if (copied) {
        copied = args_.platform.writeClipboardText(text.View());
    }

    if (!copied) {
        Log::Warning(LogEditorMesh, "The selected sockets could not be copied: {Error}",
                     ErrorCodeName(copied.Error()));
        ShowMeshNotice(allocator_, args_.window, SocketCopyFailedText());
    }

    return copied;
}

bool SkeletonSocketEditing::CanPaste(bool toSelectedBone) const noexcept {
    if (args_.document == nullptr || args_.platform.readClipboardText == nullptr ||
        (toSelectedBone && !SingleBone().HasValue()) ||
        (!CanEdit(SkeletonItemKind::MeshSocket) && !CanEdit(SkeletonItemKind::SkeletonSocket))) {
        return false;
    }

    // 메뉴를 그릴 때마다 묻는 것이라 읽지 못해도 알리지 않는다. 실행할 때 알린다.
    String text(allocator_);
    return args_.platform.readClipboardText(text).IsOk() && IsSkeletonSocketText(text.View());
}

Result<void> SkeletonSocketEditing::Paste(bool toSelectedBone) noexcept {
    if (args_.document == nullptr || args_.platform.readClipboardText == nullptr ||
        (toSelectedBone && !SingleBone().HasValue())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    String text(allocator_);
    if (auto read = args_.platform.readClipboardText(text); !read) {
        return NotifyFailed("Paste Sockets", read.Error());
    }

    if (!IsSkeletonSocketText(text.View())) {
        return Result<void>::Success();
    }

    return PasteText(text.View(), toSelectedBone ? SingleBone().Value().name : Name());
}

Result<void> SkeletonSocketEditing::PasteText(StringView text, Name bone) noexcept {
    return Edit(
        "Paste Sockets",
        SheetEdit::CreateLambda([this, text, &bone](SkeletonSocketSheet& sheet,
                                                    Array<SkeletonItemRef>& select) noexcept {
            Array<SkeletonSocketClipEntry> entries(allocator_);
            if (auto read = ReadSkeletonSocketText(text, *Names(), entries); !read) {
                return read;
            }

            for (const SkeletonSocketClipEntry& entry : entries) {
                const SkeletonItemKind kind = entry.onSkeleton && args_.state->Model().HasSkeleton()
                                                  ? SkeletonItemKind::SkeletonSocket
                                                  : SkeletonItemKind::MeshSocket;
                BoneSocket socket = entry.socket;
                const auto name = FreeName(sheet, socket.name);
                if (!name) {
                    return Result<void>::Failure(name.Error());
                }

                socket.name = name.Value();
                if (!bone.IsNone()) {
                    socket.boneName = bone;
                }

                if (!CanHold(kind, socket.boneName)) {
                    const auto root = RootBone(kind);
                    if (!root) {
                        return Result<void>::Failure(root.Error());
                    }

                    socket.boneName = root.Value();
                }

                if (auto added = sheet.Add(kind, socket); !added) {
                    return added;
                }

                if (auto added = select.TryPushBack({.kind = kind, .name = socket.name}); !added) {
                    return added;
                }
            }

            return Result<void>::Success();
        }));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
