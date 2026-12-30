#pragma once

#include "../MeshEditTarget.h"
#include "SocketFields.h"
#include "SocketPose.h"
#include "SocketViewState.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Documents/DocumentListener.h>
#include <Localization/Text.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class NamePool;
struct MeshSocket;

} // namespace rocks

namespace rocks::editor {

class AssetEditorWindow;
class EditCommands;
class EditDocument;

// 정적 메시 창의 소켓 편집이다(Docs/Design/MeshEditor 16.5절 4–6 — UE SSocketManager의 명령들).
// 명령 하나가 실행 취소 하나이고, 끝나면 고른 것(SocketViewState)을 맞춘다. 실패하면 메시와 고른
// 것은 그대로이고 알림과 Warning으로 알린다. 소유 스레드 전용이다.
//
// 사용 예:
//   editing.Start({.document = document, .commands = commands, .mesh = mesh, .window = window});
//   if (editing.Create()) {
//       (void)editing.Rename(editing.State().Selected()[0], "Muzzle");
//   }
class MeshSocketEditing final : private DocumentListener {
public:
    // 포인터는 Release까지 산다. window는 없어도 된다(알림을 띄우지 않는다).
    struct StartArgs {
        EditDocument* document = nullptr;
        EditCommands* commands = nullptr;
        ObjectHandle mesh{};
        AssetEditorWindow* window = nullptr;
    };

    explicit MeshSocketEditing(Allocator& allocator) noexcept;
    ~MeshSocketEditing() noexcept;

    MeshSocketEditing(const MeshSocketEditing&) = delete;
    MeshSocketEditing& operator=(const MeshSocketEditing&) = delete;

    // 소켓을 읽고 문서를 듣기 시작한다. 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists,
    // 메시 읽기의 오류.
    Result<void> Start(const StartArgs& args) noexcept;
    // 문서를 놓는다. 그 뒤에는 소켓이 없고 명령은 NotReady다.
    void Release() noexcept;

    SocketViewState& State() noexcept {
        return state_;
    }

    const SocketViewState& State() const noexcept {
        return state_;
    }

    bool CanEdit() const noexcept {
        return target_.IsSet() && target_.CanEdit();
    }

    // 끝에 새 소켓을 더하고 고른다.
    Result<void> Create() noexcept;
    // 고른 소켓을 끝에 복제하고 새것을 같은 차례로 고른다. 고른 것이 없으면 아무것도 하지 않는다.
    Result<void> DuplicateSelected() noexcept;
    Result<void> DeleteSelected() noexcept;
    // 앞뒤 빈칸을 뗀 name으로 바꾼다. 오류: 쓸 수 없는 이름이나 없는 번호 InvalidArgument, 이름
    // 풀·명령의 오류.
    Result<void> Rename(uint32 socket, StringView name) noexcept;
    // socket의 이름으로 쓸 수 있는 글인지다. 아니면 error에 까닭을 준다.
    bool ValidateName(uint32 socket, StringView text, Text& error) const noexcept;
    // socket의 이름 글이다(빈 이름은 "None"). 오류: Release 뒤 NotReady, 없는 번호
    // InvalidArgument, 이름 풀·할당의 오류.
    Result<void> NameText(uint32 socket, String& out) const noexcept;

    // 고른 소켓들이 함께 가진 값을 읽는다. 오류: 고른 것이 없음 NotFound, 읽기·할당의 오류.
    Result<void> ReadSelected(SharedSocketValues& out) const noexcept;
    // 고른 소켓 모두의 성분 하나를 바꾼다.
    Result<void> SetComponent(SocketField field, uint32 component, double value) noexcept;
    Result<void> SetTag(StringView tag) noexcept;
    Result<void> ResetField(SocketField field) noexcept;

    // 고른 소켓들의 위치와 회전을 고른 차례로 out에 담는다(앞 내용은 버린다). 오류: 읽기·할당의
    // 오류.
    Result<void> ReadPoses(Array<SocketPose>& out) const noexcept;
    // poses의 소켓마다 위치와 회전을 쓴다(viewport의 gizmo와 정점 클릭). 오류: 없는 소켓이 있으면
    // NotFound이고 모두 그대로다.
    Result<void> SetPoses(Span<const SocketPose> poses, StringView title) noexcept;

private:
    using SocketsEdit = Delegate<Result<bool>(Array<MeshSocket>&)>;

    void OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept override;
    Result<void> ReadEntries(Array<SocketEntry>& out) const noexcept;
    // sockets 필드 하나를 고친다. 실패하면 알린다.
    Result<void> Edit(StringView title, const SocketsEdit& apply) noexcept;
    // 고른 소켓마다 apply를 부른다(바꿨으면 참).
    Result<void> EditSelected(SocketField field,
                              const Delegate<Result<bool>(MeshSocket&)>& apply) noexcept;
    // 고치기 전의 실패를 Warning과 알림으로 알린다.
    Result<void> NotifyFailed(StringView action, ErrorCode error) noexcept;
    // 고치기의 실패를 알린다. 로그는 MeshEditTarget이 남겼다.
    Result<void> NotifyEditFailed(ErrorCode error) noexcept;
    NamePool* Names() const noexcept;

    Allocator& allocator_;
    EditDocument* document_ = nullptr;
    AssetEditorWindow* window_ = nullptr;
    MeshEditTarget target_;
    SocketViewState state_;
};

} // namespace rocks::editor
