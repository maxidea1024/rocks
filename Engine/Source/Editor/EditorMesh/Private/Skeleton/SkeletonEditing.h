#pragma once

#include "../Sockets/SocketFields.h"

#include <Animation/Skeleton.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Object/ObjectHandle.h>
#include <SkeletonView/SkeletonItemRef.h>
#include <UiFramework/Application/Platform.h>

namespace rocks {

class EditorPackageSet;
class NamePool;
class String;

} // namespace rocks

namespace rocks::editor {

class AssetEditorWindow;
class EditDocument;
class SkeletonSheet;
class SkeletonState;

// 스킨 메시 창의 소켓·가상 본·translation retargeting·블렌드 프로필 편집이다(MeshEditor 17.7·17.9절
// — UE FEditableSkeleton·SSkeletonTree). 메시의 소켓과 스켈레톤의 소켓을 함께 다룬다. 명령 하나가
// 실행 취소 하나이고, 끝나면 고른 것(SkeletonState::Selection)을 맞춘다. 실패하면 두 에셋과 고른
// 것은 그대로이고 알림과 Warning으로 알린다. 소유 스레드 전용이다.
//
// 사용 예:
//   editing.Start({.document = document, .packages = &packages, .mesh = mesh, .state = state});
//   if (editing.CanAdd() && editing.Add()) {
//       BeginRename(state->Selection().Items()[0]);
//   }
class SkeletonEditing final {
public:
    // 포인터는 Release까지 산다. window는 없어도 된다(알림을 띄우지 않는다). platform의 클립보드
    // 함수가 없으면 복사와 붙여넣기가 꺼진다.
    struct StartArgs {
        EditDocument* document = nullptr;
        EditorPackageSet* packages = nullptr;
        ObjectHandle mesh{};
        SharedPtr<SkeletonState> state{};
        AssetEditorWindow* window = nullptr;
        ui::Platform platform{};
        // 참을 돌려주는 동안 아무것도 고칠 수 없다(메시 도구가 켜진 동안). 없어도 된다.
        Delegate<bool()> blocked{};
    };

    explicit SkeletonEditing(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    SkeletonEditing(const SkeletonEditing&) = delete;
    SkeletonEditing& operator=(const SkeletonEditing&) = delete;

    // 오류: document·state가 없거나 mesh가 null InvalidArgument, 두 번 AlreadyExists. packages가
    // 없으면 시작하지만 아무것도 고칠 수 없다.
    Result<void> Start(StartArgs&& args) noexcept;
    // 그 뒤에는 모든 명령이 꺼진다.
    void Release() noexcept;

    // 편집이 새로 고른 것이 있을 때마다 부른다. 트리가 찾는 글에 걸러진 소켓을 보이게 하는 데 쓴다.
    // 하나만 듣는다. 비우면 그만 듣는다.
    void SetOnPicked(Delegate<void()>&& picked) noexcept;

    // kind 항목을 가진 에셋을 고칠 수 있는지다. MeshSocket은 메시, 나머지는 스켈레톤이다.
    bool CanEdit(SkeletonItemKind kind) const noexcept;

    // ---- 고른 것에 대한 명령 ----

    // 고른 본이나 가상 본 하나에 스켈레톤 소켓을 더하고 고른다. 이름은 "{본}Socket"이다.
    bool CanAdd() const noexcept;
    Result<void> Add() noexcept;
    // 고른 소켓과 가상 본을 모두 지운다. 고른 본은 고른 채로 남는다. 지운 가상 본에 이어진 가상
    // 본과 소켓은 그 소스와 타깃을 물려받는다(17.9절 MX9e1 4). 오류: 같은 두 본을 잇는 가상 본이
    // 둘이 됨 AlreadyExists.
    bool CanDelete() const noexcept;
    Result<void> DeleteSelected() noexcept;
    // 스켈레톤 소켓 하나를 메시에 같은 이름으로 복사하고 고른다.
    bool CanCreateMeshSocket() const noexcept;
    Result<void> CreateMeshSocket() noexcept;
    // 스켈레톤 소켓을 덮은 메시 소켓을 지우고 스켈레톤 소켓을 고른다.
    bool CanRemoveMeshSocket() const noexcept;
    Result<void> RemoveMeshSocket() noexcept;
    // 메시에만 있는 소켓을 스켈레톤에 복사한다. 메시 소켓은 남는다.
    bool CanPromote() const noexcept;
    Result<void> Promote() noexcept;
    // 고른 것이 소켓이나 가상 본 하나이고 이름을 바꿀 수 있으면 그것이다.
    Optional<SkeletonItemRef> RenameTarget() const noexcept;

    // 고른 본과 가상 본마다 스켈레톤의 본 target을 향하는 가상 본을 더하고 고른다. 이름은 "VB
    // {소스}_{타깃}"이다. 이미 있는 쌍은 건너뛰고 알린다. 고른 본이 모두 스켈레톤에 있어야 켜진다.
    // 오류: 꺼져 있거나 target이 스켈레톤의 본이 아님 InvalidArgument, Edit의 오류.
    bool CanAddVirtualBones() const noexcept;
    Result<void> AddVirtualBones(Name target) noexcept;

    // 고른 본과 스켈레톤 계층의 모든 자손의 translation retargeting 방식을 바꾼다. 가상 본과 소켓은
    // 보지 않는다. 본을 골랐고 고른 본이 모두 스켈레톤에 있어야 켜진다. 이미 그 방식이면 기록하지
    // 않는다. 오류: 꺼져 있음 InvalidArgument, Edit의 오류.
    bool CanSetRetargetModeRecursive() const noexcept;
    Result<void> SetRetargetModeRecursive(BoneTranslationRetarget mode) noexcept;

    // 고른 소켓을 클립보드에 쓴다.
    bool CanCopy() const noexcept;
    Result<void> CopySelected() noexcept;
    // 클립보드의 소켓을 붙이고 고른다. toSelectedBone이면 고른 본 하나에, 아니면 복사한 본에
    // 붙인다. 붙일 본이 그 에셋에 없으면 뿌리 본이다. 클립보드에 소켓 글이 없으면 아무것도 하지
    // 않는다. CanPaste는 글의 시작만 본다.
    bool CanPaste(bool toSelectedBone) const noexcept;
    Result<void> Paste(bool toSelectedBone) noexcept;

    // ---- 항목을 정한 명령 ----

    // 소켓이나 가상 본 item의 이름으로 쓸 수 있는 글인지다. 아니면 error에 까닭을 준다. 소켓은 같은
    // 에셋의 소켓만, 가상 본은 모든 본과 가상 본을 본다. 가상 본의 글은 접두사 "VB "를 뺀 것이다.
    bool ValidateName(const SkeletonItemRef& item, StringView text, Text& error) const noexcept;
    // 앞뒤 빈칸을 뗀 text로 바꾸고, pick이면 고른다. 아니면 고른 것은 그대로다(고른 소켓이면 고른
    // 채로 남는다). 가상 본에 이어진 가상 본과 소켓은 새 이름을 따른다. 오류: 쓸 수 없는 이름이나
    // 없는 항목 InvalidArgument, 이름 풀·쓰기의 오류.
    Result<void> Rename(const SkeletonItemRef& item, StringView text, bool pick = true) noexcept;

    // 스켈레톤의 본 bone의 translation retargeting 방식을 바꾼다. 고른 것은 그대로다. 이미 그
    // 방식이면 기록하지 않는다. 오류: 스켈레톤에 없는 본 InvalidArgument, Edit의 오류.
    Result<void> SetRetargetMode(Name bone, BoneTranslationRetarget mode) noexcept;

    // ---- 블렌드 프로필(17.9절 MX9e3) ----

    // text를 프로필 이름으로 쓸 수 있는지다. 아니면 error에 까닭을 준다. current는 지금 이름이고
    // 빈 이름이면 새 프로필이다.
    bool ValidateBlendProfileName(Name current, StringView text, Text& error) const noexcept;
    // 앞뒤 빈칸을 뗀 text의 빈 프로필을 더하고 그 이름을 돌려준다. 있는 이름이면 더하지 않고 있는
    // 프로필의 이름을 돌려준다(방식은 보지 않는다). 오류: 쓸 수 없는 이름 InvalidArgument, Edit의
    // 오류.
    Result<Name> CreateBlendProfile(StringView text, BoneBlendProfileMode mode) noexcept;
    // 새 이름을 돌려준다. 같은 글이면 기록하지 않는다. 이 이름을 쓰는 컴포지션은 고치지 않는다.
    // 오류: 쓸 수 없는 이름이나 없는 프로필 InvalidArgument, Edit의 오류.
    Result<Name> RenameBlendProfile(Name profile, StringView text) noexcept;
    // 오류: 없는 프로필 InvalidArgument, Edit의 오류.
    Result<void> RemoveBlendProfile(Name profile) noexcept;
    // 본이나 가상 본 joint 하나의 값을 바꾼다. dragged는 실행 취소 글을 정한다. 이미 그 값이면
    // 기록하지 않는다. 오류: 스켈레톤에 없는 것이나 없는 프로필 InvalidArgument, Edit의 오류.
    Result<void> SetBlendScale(Name profile, const SkeletonItemRef& joint, float scale,
                               bool dragged) noexcept;
    // 고른 본의 값을 스켈레톤 계층의 모든 자손과 그 본들에서 나온 가상 본에 쓴다. 고른 것 가운데
    // 본이 하나이고 그 본이 스켈레톤에 있어야 켜진다. 오류: 꺼져 있음 InvalidArgument, Edit의 오류.
    bool CanSetBlendScaleRecursive(Name profile) const noexcept;
    Result<void> SetBlendScaleRecursive(Name profile) noexcept;
    // 고른 것 가운데 본(가상 본이 아닌)이 하나면 그것이다.
    Optional<Name> SingleBlendBone() const noexcept;

    // socket을 bone(본이나 가상 본)에 놓을 수 있는지다. 옮기기는 지금 부모에 놓을 수 없고 복제는
    // 된다.
    bool CanDrop(const SkeletonItemRef& socket, const SkeletonItemRef& bone,
                 bool duplicate) const noexcept;
    // 부모를 바꾼다. keepPlace면 기준 자세에서 제자리에 있게 상대 변환도 바꾼다.
    Result<void> Reparent(const SkeletonItemRef& socket, const SkeletonItemRef& bone,
                          bool keepPlace) noexcept;
    // bone에 복제하고 복제한 것을 고른다.
    Result<void> DuplicateTo(const SkeletonItemRef& socket, const SkeletonItemRef& bone) noexcept;
    // 소켓 종류 kind의 에셋에서 소켓의 부모가 될 수 있는 본과 가상 본을 모델의 차례로 out에 더한다.
    // 오류: 할당 실패.
    Result<void> AppendParents(SkeletonItemKind kind, Array<SkeletonItemRef>& out) const noexcept;
    // 에셋의 이름 name의 글을 out에 담는다(빈 이름은 "None"). 오류: Start 전 NotReady, 이름
    // 풀·할당의 오류.
    Result<void> CopyNameText(Name name, String& out) const noexcept;

    // ---- 값(17.8절) ----

    // 에셋에 있는 소켓의 값이다. 끄는 동안의 값은 보지 않는다. 오류: Start 전 NotReady, 없는 소켓
    // NotFound, 에셋 읽기의 오류.
    Result<BoneSocket> ReadSocket(const SkeletonItemRef& socket) const noexcept;
    // sockets 가운데 있는 것의 값을 out에 채운다. 미리 보는 소켓의 변환은 끄는 동안의 값이다. 오류:
    // ReadSocket과 같다(없는 소켓은 뺀다).
    Result<void> ReadSockets(Span<const SkeletonItemRef> sockets,
                             Array<BoneSocket>& out) const noexcept;

    // sockets의 값을 함께 고친다. 없는 소켓은 건너뛰고, 바뀐 것이 없으면 기록하지 않는다. 실행 취소
    // 글은 Inspector의 값 행과 같다("Edit {필드}"). 오류: Edit의 오류(두 에셋은 그대로다).
    Result<void> SetComponent(Span<const SkeletonItemRef> sockets, SocketField field,
                              uint32 component, double value) noexcept;
    Result<void> ResetField(Span<const SkeletonItemRef> sockets, SocketField field) noexcept;
    Result<void> SetAlwaysAnimated(Span<const SkeletonItemRef> sockets, bool animated) noexcept;

    // 끄던 값(SkeletonState::Preview)을 실행 취소 기록 title 하나로 쓰고 미리 보기를 끝낸다.
    // 복제하던 것이면 새 소켓을 더하고 고른다. 에셋과 같은 자리이거나 미리 보는 것이 없으면
    // 기록하지 않는다. 오류: Edit의 오류(두 에셋은 그대로다).
    Result<void> CommitPreview(StringView title) noexcept;

private:
    using SheetEdit = Delegate<Result<void>(SkeletonSheet&, Array<SkeletonItemRef>& select)>;
    // 소켓 하나를 고치고 바뀌었는지 돌려준다.
    using ValueEdit = Delegate<bool(BoneSocket&)>;

    // 고치는 것이다. 실패했을 때의 알림이 다르다.
    enum class Subject : uint8 {
        Sockets,
        VirtualBones,
        RetargetModes,
        BlendProfiles
    };

    // 두 에셋을 읽어 apply로 고치고 title로 쓴 뒤 select를 고른다. select가 비면 고른 것을 그대로
    // 둔다. 실패하면 알린다.
    Result<void> Edit(StringView title, const SheetEdit& apply,
                      Subject subject = Subject::Sockets) noexcept;
    Result<void> EditSheet(StringView title, const SheetEdit& apply) noexcept;
    Result<void> EditValues(Span<const SkeletonItemRef> sockets, StringView field,
                            const ValueEdit& apply) noexcept;
    Result<void> NotifyFailed(StringView action, ErrorCode error,
                              Subject subject = Subject::Sockets) noexcept;
    Result<void> NotifyFailed(StringView action, ErrorCode error, Text&& notice) noexcept;

    // 고른 것이 소켓 하나뿐이면 그것이다.
    Optional<SkeletonItemRef> SingleSocket() const noexcept;
    // 고른 것이 본이나 가상 본 하나뿐이면 그것이다.
    Optional<SkeletonItemRef> SingleBone() const noexcept;
    // 소켓 종류 kind의 에셋에서 bone이 소켓의 부모가 될 수 있는지다.
    bool CanHold(SkeletonItemKind kind, const SkeletonItemRef& bone) const noexcept;
    bool CanHold(SkeletonItemKind kind, Name bone) const noexcept;
    // socket의 부모 본이 kind의 에셋에서도 부모가 될 수 있는지다.
    bool ParentFits(const SkeletonItemRef& socket, SkeletonItemKind kind) const noexcept;
    // 두 에셋 어디에도 없는 이름이다. tryBase면 base부터, 아니면 번호를 붙인 이름만 본다. Name을
    // 주면 그 이름부터 보고, 쓰는 이름이면 밑이름에 번호를 붙인다.
    Result<Name> FreeName(const SkeletonSheet& sheet, StringView base, bool tryBase) const noexcept;
    Result<Name> FreeName(const SkeletonSheet& sheet, Name base) const noexcept;
    // 본도 가상 본도 쓰지 않는 "VB {source}_{target}"이다. 쓰는 이름이면 번호를 붙인다.
    Result<Name> FreeVirtualBoneName(const SkeletonSheet& sheet, Name source,
                                     Name target) const noexcept;
    bool ValidateVirtualBoneName(const SkeletonItemRef& bone, StringView text,
                                 Text& error) const noexcept;
    Result<void> RenameVirtualBone(const SkeletonItemRef& bone, StringView text,
                                   bool pick) noexcept;
    // 이름을 바꾼 뒤 고를 것을 select에 더한다. pick이면 next 하나, 아니면 고른 것 가운데 있던
    // from의 자리를 next가 잇는다(없었으면 더하지 않는다).
    Result<void> SelectRenamed(const SkeletonItemRef& from, const SkeletonItemRef& next, bool pick,
                               Array<SkeletonItemRef>& select) const noexcept;
    // kind의 에셋의 뿌리 본(0번 본)이다. 오류: 본이 없음 NotFound.
    Result<Name> RootBone(SkeletonItemKind kind) const noexcept;
    Result<void> PasteText(StringView text, Name bone) noexcept;
    ObjectHandle ObjectOf(SkeletonItemKind kind) const noexcept;
    NamePool* Names() const noexcept;

    Allocator& allocator_;
    StartArgs args_{};
    Delegate<void()> picked_;
};

} // namespace rocks::editor
