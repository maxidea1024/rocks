#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshSocketEditing.h"

#include "../EditorMeshLog.h"
#include "../MeshNotice.h"
#include "../NoneName.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Localization/Loc.h>
#include <Mesh/Common/MeshSocket.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace mesh_socket_editing_file {

namespace {

// UE SSocketManager.cpp의 글이다.
constexpr TextLiteral NameEmptyText =
    Loc("MeshEditor.Sockets.NameEmpty", "Sockets must have a name!");
constexpr TextLiteral NameUsedText = Loc("MeshEditor.Sockets.NameUsed", "Socket name in use!");
constexpr TextLiteral NameNoneText =
    Loc("MeshEditor.Sockets.NameNone", "\"None\" cannot be used as a name.");
constexpr TextLiteral EditFailedText =
    Loc("MeshEditor.Sockets.EditFailed", "The sockets could not be changed.");

constexpr StringView SocketsField = "sockets";
constexpr StringView NewSocketName = "Socket";

Result<bool> Failed(const Result<void>& result) noexcept {
    return Result<bool>::Failure(result.Error());
}

bool IsUsed(Span<const SocketEntry> entries, Name name) noexcept {
    for (const SocketEntry& entry : entries) {
        if (entry.name == name) {
            return true;
        }
    }

    return false;
}

// base 뒤에 separator와 0부터의 번호를 붙여 비어 있는 첫 이름을 찾는다. tryBase면 base부터 본다.
Result<Name> FindFreeName(Allocator& allocator, NamePool& names, Span<const SocketEntry> entries,
                          StringView base, StringView separator, bool tryBase) noexcept {
    if (tryBase) {
        auto name = names.TryIntern(base);
        if (!name || !IsUsed(entries, name.Value())) {
            return name;
        }
    }

    // 쓰는 이름은 소켓 수만큼이므로 그보다 하나 많이 보면 반드시 찾는다.
    for (usize number = 0; number <= entries.Size(); ++number) {
        auto text = TryFormat(allocator, "{}{}{}", base, separator, number);
        if (!text) {
            return Result<Name>::Failure(text.Error());
        }

        auto name = names.TryIntern(text.Value().View());
        if (!name || !IsUsed(entries, name.Value())) {
            return name;
        }
    }

    return Result<Name>::Failure(ErrorCode::AlreadyExists);
}

} // namespace

} // namespace mesh_socket_editing_file

using namespace mesh_socket_editing_file;

MeshSocketEditing::MeshSocketEditing(Allocator& allocator) noexcept
    : allocator_(allocator), state_(allocator) {
}

MeshSocketEditing::~MeshSocketEditing() noexcept {
    Release();
}

Result<void> MeshSocketEditing::Start(const StartArgs& args) noexcept {
    if (args.document == nullptr || args.commands == nullptr || args.mesh.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (document_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    target_.Set(MeshEditorKind::Static, *args.document, *args.commands, args.mesh);
    Array<SocketEntry> entries(allocator_);
    auto started = ReadEntries(entries);
    if (started) {
        started = args.document->AddListener(*this);
    }

    if (!started) {
        target_.Reset();
        return started;
    }

    document_ = args.document;
    window_ = args.window;
    state_.Replace(Move(entries));
    return Result<void>::Success();
}

void MeshSocketEditing::Release() noexcept {
    if (document_ == nullptr) {
        return;
    }

    document_->RemoveListener(*this);
    document_ = nullptr;
    window_ = nullptr;
    target_.Reset();
    state_.OnChanged().Clear();
    state_.SetOnSelected({});
    state_.Replace(Array<SocketEntry>(allocator_));
}

NamePool* MeshSocketEditing::Names() const noexcept {
    return document_ != nullptr ? document_->History().Registry().Names() : nullptr;
}

// ---- 읽기 ----

Result<void> MeshSocketEditing::ReadEntries(Array<SocketEntry>& out) const noexcept {
    const auto read = target_.Visit(
        false, MeshVisitor::CreateLambda([&out](const MeshView& view) noexcept -> Result<bool> {
            const Array<MeshSocket>& sockets = view.staticMesh->sockets;
            if (auto reserved = out.TryReserve(sockets.Size()); !reserved) {
                return Failed(reserved);
            }

            for (const MeshSocket& socket : sockets) {
                const SocketEntry entry{.name = socket.name, .imported = socket.createdAtImport};
                if (auto added = out.TryPushBack(entry); !added) {
                    return Failed(added);
                }
            }

            return Result<bool>::Success(true);
        }));
    return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
}

Result<void> MeshSocketEditing::NameText(uint32 socket, String& out) const noexcept {
    NamePool* names = Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const Span<const SocketEntry> entries = state_.Entries();
    if (socket >= entries.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (entries[socket].name.IsNone()) {
        return out.TryAssign("None");
    }

    auto lease = names->Acquire(entries[socket].name);
    return lease ? out.TryAssign(lease.Value().View()) : Result<void>::Failure(lease.Error());
}

Result<void> MeshSocketEditing::ReadSelected(SharedSocketValues& out) const noexcept {
    const auto read = target_.Visit(
        false,
        MeshVisitor::CreateLambda([this, &out](const MeshView& view) noexcept -> Result<bool> {
            const Array<MeshSocket>& sockets = view.staticMesh->sockets;
            const MeshSocket* first = nullptr;
            for (const uint32 index : state_.Selected()) {
                if (index >= sockets.Size()) {
                    continue;
                }

                const MeshSocket& socket = sockets[index];
                for (uint32 slot = 0; slot < SocketFieldCount; ++slot) {
                    const SocketField field = static_cast<SocketField>(slot);
                    out.changed[slot] = out.changed[slot] || !IsSocketFieldDefault(socket, field);
                    for (uint32 component = 0; component < SocketComponentCount; ++component) {
                        Optional<double>& shared = out.components[slot][component];
                        const double value = SocketComponent(socket, field, component);
                        if (first == nullptr) {
                            shared = value;
                        } else if (shared.HasValue() && shared.Value() != value) {
                            shared.Reset();
                        }
                    }
                }

                if (first == nullptr) {
                    if (auto copied = out.tag.TryAssign(socket.tag.View()); !copied) {
                        return Failed(copied);
                    }

                    out.sharesTag = true;
                    first = &socket;
                } else if (first->tag.View() != socket.tag.View()) {
                    out.sharesTag = false;
                }
            }

            return Result<bool>::Success(first != nullptr);
        }));
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    return read.Value() ? Result<void>::Success() : Result<void>::Failure(ErrorCode::NotFound);
}

// ---- 고치기 ----

Result<void> MeshSocketEditing::Edit(StringView title, const SocketsEdit& apply) noexcept {
    const StringView fields[] = {SocketsField};
    auto edited = target_.Edit(fields, title,
                               MeshVisitor::CreateLambda([&apply](const MeshView& view) noexcept {
                                   return apply.Execute(view.staticMesh->sockets);
                               }));
    return edited ? Move(edited) : NotifyEditFailed(edited.Error());
}

Result<void> MeshSocketEditing::Create() noexcept {
    constexpr StringView Title = "Create Socket";
    NamePool* names = Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const auto name =
        FindFreeName(allocator_, *names, state_.Entries(), NewSocketName, StringView{}, true);
    if (!name) {
        return NotifyFailed(Title, name.Error());
    }

    Array<uint32> created(allocator_);
    if (auto reserved = created.TryReserve(1); !reserved) {
        return NotifyFailed(Title, reserved.Error());
    }

    auto added = Edit(Title, SocketsEdit::CreateLambda(
                                 [&name](Array<MeshSocket>& sockets) noexcept -> Result<bool> {
                                     MeshSocket socket(sockets.GetAllocator());
                                     socket.name = name.Value();
                                     const auto pushed = sockets.TryPushBack(Move(socket));
                                     return pushed ? Result<bool>::Success(true) : Failed(pushed);
                                 }));
    if (added) {
        (void)created.TryPushBack(static_cast<uint32>(state_.Entries().Size() - 1));
        state_.Select(Move(created));
    }

    return added;
}

Result<void> MeshSocketEditing::DuplicateSelected() noexcept {
    constexpr StringView Title = "Duplicate Socket";
    NamePool* names = Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 이름은 고치기 전에 모두 정한다. entries에 새 이름을 이어 붙여 서로도 겹치지 않는다.
    Array<uint32> picked(allocator_);
    Array<uint32> sources(allocator_);
    Array<SocketEntry> entries(allocator_);
    auto ready = picked.TryAppend(state_.Selected());
    if (ready) {
        ready = sources.TryAppend(state_.Selected());
    }

    if (ready) {
        ready = entries.TryAppend(state_.Entries());
    }

    if (ready && sources.IsEmpty()) {
        return Result<void>::Success();
    }

    sources.Sort();
    const usize before = entries.Size();
    String text(allocator_);
    for (const uint32 source : sources) {
        if (ready) {
            ready = NameText(source, text);
        }

        if (ready) {
            const auto name = FindFreeName(allocator_, *names, entries.View(),
                                           SplitNameText(text.View()).base, "_", false);
            ready = name ? entries.TryPushBack({.name = name.Value()})
                         : Result<void>::Failure(name.Error());
        }
    }

    if (!ready) {
        return NotifyFailed(Title, ready.Error());
    }

    auto duplicated =
        Edit(Title,
             SocketsEdit::CreateLambda(
                 [&sources, &entries, before](Array<MeshSocket>& sockets) noexcept -> Result<bool> {
                     // 사본을 다 만든 뒤에 넣는다. 도중에 실패해도 메시는 그대로다.
                     Array<MeshSocket> copies(sockets.GetAllocator());
                     for (usize index = 0; index < sources.Size(); ++index) {
                         if (sources[index] >= sockets.Size()) {
                             return Result<bool>::Failure(ErrorCode::NotFound);
                         }

                         MeshSocket copy(sockets.GetAllocator());
                         auto copied = CopySocket(sockets[sources[index]], copy);
                         copy.name = entries[before + index].name;
                         // 재임포트가 지우지 않게 사용자가 만든 것으로 적는다.
                         copy.createdAtImport = false;
                         if (copied) {
                             copied = copies.TryPushBack(Move(copy));
                         }

                         if (!copied) {
                             return Failed(copied);
                         }
                     }

                     const auto appended = sockets.TryAppend(Move(copies));
                     return appended ? Result<bool>::Success(true) : Failed(appended);
                 }));
    if (duplicated) {
        // 고른 차례를 지킨다. gizmo는 처음 고른 소켓에 선다.
        for (uint32& socket : picked) {
            usize copy = 0;
            while (sources[copy] != socket) {
                ++copy;
            }

            socket = static_cast<uint32>(before + copy);
        }

        state_.Select(Move(picked));
    }

    return duplicated;
}

Result<void> MeshSocketEditing::DeleteSelected() noexcept {
    constexpr StringView Title = "Delete Sockets";
    // 문서 알림이 고른 것을 줄이므로 사본으로 지운다.
    Array<uint32> doomed(allocator_);
    if (auto copied = doomed.TryAppend(state_.Selected()); !copied) {
        return NotifyFailed(Title, copied.Error());
    }

    if (doomed.IsEmpty()) {
        return Result<void>::Success();
    }

    doomed.Sort();
    auto removed = Edit(
        Title,
        SocketsEdit::CreateLambda([&doomed](Array<MeshSocket>& sockets) noexcept -> Result<bool> {
            bool any = false;
            for (usize index = doomed.Size(); index > 0; --index) {
                any = sockets.TryRemoveAt(doomed[index - 1]).IsOk() || any;
            }

            return Result<bool>::Success(any);
        }));
    if (removed) {
        // 지운 것과 이름이 같은 소켓이 남아 있을 수 있다.
        state_.Clear();
    }

    return removed;
}

bool MeshSocketEditing::ValidateName(uint32 socket, StringView text, Text& error) const noexcept {
    const StringView name = text.TrimAscii();
    if (name.IsEmpty()) {
        error = Text(NameEmptyText);
        return false;
    }

    if (IsNoneName(name)) {
        error = Text(NameNoneText);
        return false;
    }

    // 풀에 없는 글이면 쓰는 소켓도 없다.
    NamePool* names = Names();
    const Result<Name> known =
        names != nullptr ? names->TryFind(name) : Result<Name>::Failure(ErrorCode::NotReady);
    const Span<const SocketEntry> entries = state_.Entries();
    for (uint32 index = 0; known && index < entries.Size(); ++index) {
        if (index != socket && entries[index].name == known.Value()) {
            error = Text(NameUsedText);
            return false;
        }
    }

    return true;
}

Result<void> MeshSocketEditing::Rename(uint32 socket, StringView name) noexcept {
    constexpr StringView Title = "Set Socket Name";
    NamePool* names = Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Text error;
    if (socket >= state_.Entries().Size() || !ValidateName(socket, name, error)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto next = names->TryIntern(name.TrimAscii());
    if (!next) {
        return NotifyFailed(Title, next.Error());
    }

    return Edit(
        Title, SocketsEdit::CreateLambda([socket, renamed = next.Value()](
                                             Array<MeshSocket>& sockets) noexcept -> Result<bool> {
            if (socket >= sockets.Size()) {
                return Result<bool>::Failure(ErrorCode::NotFound);
            }

            // 대소문자만 바꾼 이름은 같은 이름이지만 보이는 글이 다르다.
            Name& current = sockets[socket].name;
            const bool changed = current != renamed || current.displayId != renamed.displayId;
            current = renamed;
            return Result<bool>::Success(changed);
        }));
}

Result<void>
MeshSocketEditing::EditSelected(SocketField field,
                                const Delegate<Result<bool>(MeshSocket&)>& apply) noexcept {
    // Inspector의 값 행과 같은 글이다("Edit {필드}").
    auto title = TryFormat(allocator_, "Edit {}", SocketFieldName(field));
    if (!title) {
        return NotifyFailed(SocketFieldName(field), title.Error());
    }

    return Edit(title.Value().View(),
                SocketsEdit::CreateLambda(
                    [this, &apply](Array<MeshSocket>& sockets) noexcept -> Result<bool> {
                        bool changed = false;
                        for (const uint32 index : state_.Selected()) {
                            if (index >= sockets.Size()) {
                                continue;
                            }

                            auto applied = apply.Execute(sockets[index]);
                            if (!applied) {
                                return applied;
                            }

                            changed = changed || applied.Value();
                        }

                        return Result<bool>::Success(changed);
                    }));
}

Result<void> MeshSocketEditing::SetComponent(SocketField field, uint32 component,
                                             double value) noexcept {
    return EditSelected(field, Delegate<Result<bool>(MeshSocket&)>::CreateLambda(
                                   [field, component, value](MeshSocket& socket) noexcept {
                                       return Result<bool>::Success(
                                           SetSocketComponent(socket, field, component, value));
                                   }));
}

Result<void> MeshSocketEditing::SetTag(StringView tag) noexcept {
    return EditSelected(SocketField::Tag, Delegate<Result<bool>(MeshSocket&)>::CreateLambda(
                                              [tag](MeshSocket& socket) noexcept -> Result<bool> {
                                                  if (socket.tag.View() == tag) {
                                                      return Result<bool>::Success(false);
                                                  }

                                                  const auto set = socket.tag.TryAssign(tag);
                                                  return set ? Result<bool>::Success(true)
                                                             : Failed(set);
                                              }));
}

Result<void> MeshSocketEditing::ResetField(SocketField field) noexcept {
    return EditSelected(field, Delegate<Result<bool>(MeshSocket&)>::CreateLambda(
                                   [field](MeshSocket& socket) noexcept {
                                       const bool changed = !IsSocketFieldDefault(socket, field);
                                       ResetSocketField(socket, field);
                                       return Result<bool>::Success(changed);
                                   }));
}

Result<void> MeshSocketEditing::ReadPoses(Array<SocketPose>& out) const noexcept {
    out.Clear();
    const auto read = target_.Visit(
        false,
        MeshVisitor::CreateLambda([this, &out](const MeshView& view) noexcept -> Result<bool> {
            const Array<MeshSocket>& sockets = view.staticMesh->sockets;
            for (const uint32 index : state_.Selected()) {
                if (index >= sockets.Size()) {
                    continue;
                }

                const auto added = out.TryPushBack({.socket = index,
                                                    .location = sockets[index].relativeLocation,
                                                    .rotation = sockets[index].relativeRotation});
                if (!added) {
                    return Failed(added);
                }
            }

            return Result<bool>::Success(true);
        }));
    return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
}

Result<void> MeshSocketEditing::SetPoses(Span<const SocketPose> poses, StringView title) noexcept {
    return Edit(title, SocketsEdit::CreateLambda(
                           [poses](Array<MeshSocket>& sockets) noexcept -> Result<bool> {
                               for (const SocketPose& pose : poses) {
                                   if (pose.socket >= sockets.Size()) {
                                       return Result<bool>::Failure(ErrorCode::NotFound);
                                   }
                               }

                               bool changed = false;
                               for (const SocketPose& pose : poses) {
                                   MeshSocket& socket = sockets[pose.socket];
                                   changed = changed || socket.relativeLocation != pose.location ||
                                             socket.relativeRotation != pose.rotation;
                                   socket.relativeLocation = pose.location;
                                   socket.relativeRotation = pose.rotation;
                               }

                               return Result<bool>::Success(changed);
                           }));
}

// ---- 알림 ----

void MeshSocketEditing::OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept {
    (void)document;
    (void)revision;
    Array<SocketEntry> next(allocator_);
    if (auto read = ReadEntries(next); !read) {
        // 옛 번호로 다른 소켓을 고치지 않게 비운다.
        Log::Warning(LogEditorMesh, "The sockets of the mesh could not be read: {Error}",
                     ErrorCodeName(read.Error()));
        next.Clear();
    }

    state_.Replace(Move(next));
}

Result<void> MeshSocketEditing::NotifyFailed(StringView action, ErrorCode error) noexcept {
    Log::Warning(LogEditorMesh, "\"{Action}\" did not change the sockets: {Error}", action,
                 ErrorCodeName(error));
    return NotifyEditFailed(error);
}

Result<void> MeshSocketEditing::NotifyEditFailed(ErrorCode error) noexcept {
    ShowMeshNotice(allocator_, window_, Text(EditFailedText));
    return Result<void>::Failure(error);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
