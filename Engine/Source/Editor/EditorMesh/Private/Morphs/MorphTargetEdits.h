#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Object/ObjectHandle.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

class EditorPackageSet;
class SkeletalMesh;

} // namespace rocks

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

class AssetEditorWindow;
class EditDocument;
class MeshEditorExtensions;
class MorphTargetRenameDialog;
class MorphTargetState;

// 스킨 메시 창의 morph target 편집이다(Docs/Design/MeshEditor 17.10절 MX9f2): 이름 바꾸기와 지우기.
// 모든 원본 LOD를 함께 고치고, 명령 하나가 실행 취소 하나다. 덮어쓴 가중치는 새 이름을 따른다.
// 실패하면 메시는 그대로이고 알림과 Warning으로 알린다. 소유 스레드 전용이다.
//
// 사용 예:
//   edits.Start({.document = document, .packages = &packages, .mesh = mesh, .state = state,
//                .shaper = shaper});
//   if (edits.CanEdit()) { edits.BeginRename(selected, list); }
class MorphTargetEdits final {
public:
    // 이름이 바뀔 때마다 부른다.
    using Renamed = Delegate<void(Name from, Name to)>;

    // 포인터는 Release까지 산다. window는 없어도 된다(알림을 띄우지 않는다).
    struct StartArgs {
        EditDocument* document = nullptr;
        EditorPackageSet* packages = nullptr;
        ObjectHandle mesh{};
        SharedPtr<MorphTargetState> state{};
        AssetEditorWindow* window = nullptr;
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
        // 메시를 고치기 전에 알릴 확장들이다(Docs/Design/MeshModeling 3.4절 — 없어도 된다).
        MeshEditorExtensions* extensions = nullptr;
    };

    explicit MorphTargetEdits(Allocator& allocator) noexcept;
    ~MorphTargetEdits() noexcept;

    MorphTargetEdits(const MorphTargetEdits&) = delete;
    MorphTargetEdits& operator=(const MorphTargetEdits&) = delete;

    // 오류: document·state가 없거나 mesh가 null InvalidArgument, 두 번 AlreadyExists. packages가
    // 없으면 시작하지만 아무것도 고칠 수 없다.
    Result<void> Start(StartArgs&& args) noexcept;
    // 열린 대화상자를 닫는다. 그 뒤에는 모든 명령이 꺼진다.
    void Release() noexcept;

    void SetOnRenamed(Renamed&& renamed) noexcept;

    // 메시를 고칠 수 있는지다.
    bool CanEdit() const noexcept;

    // targets마다 차례로 새 이름을 묻는다. 취소하면 다음 것을 묻는다(UE와 같다). from은 대화상자가
    // 뜰 창의 요소다. 앞의 물음이 열려 있으면 아무것도 하지 않는다. 실패는 알린다.
    void BeginRename(Span<const Name> targets, const SharedPtr<ui::Element>& from) noexcept;

    // target에 앞뒤 빈칸을 뗀 typed를 줄 수 없는 까닭이다. 줄 수 있으면 빈 글이다.
    Text NameProblem(Name target, StringView typed) const noexcept;
    // 이름을 앞뒤 빈칸을 뗀 typed로 바꾼다. 글이 그대로면 아무것도 하지 않는다. 오류: 고칠 수 없음
    // PermissionDenied, 쓸 수 없는 이름 InvalidArgument, 편집의 오류.
    Result<void> Rename(Name target, StringView typed) noexcept;
    // targets를 모든 LOD에서 지운다. 없는 이름은 건너뛴다. 오류: 고칠 수 없음 PermissionDenied,
    // 편집의 오류.
    Result<void> Delete(Span<const Name> targets) noexcept;

    // 열린 대화상자다(없으면 null).
    MorphTargetRenameDialog* Dialog() const noexcept;

private:
    using MeshWrite = Delegate<Result<void>(SkeletalMesh&)>;

    // 메시를 실행 취소 기록 하나로 고친다.
    Result<void> Edit(StringView title, const MeshWrite& write) noexcept;
    Result<void> NotifyFailed(StringView action, ErrorCode error) noexcept;
    // 기다리는 이름의 대화상자를 연다. 없으면 끝낸다.
    void AskNext() noexcept;
    Result<void> Ask(Name target, const ui::Element& from) noexcept;
    void HandleReply(Name target, bool renamed, StringView name) noexcept;

    Allocator& allocator_;
    StartArgs args_{};
    Renamed renamed_;
    UniquePtr<MorphTargetRenameDialog> dialog_;
    // 이름을 물을 morph들이다. waitingIndex_부터 남았다.
    Array<Name> waiting_;
    usize waitingIndex_ = 0;
    WeakPtr<ui::Element> from_;
};

} // namespace rocks::editor
