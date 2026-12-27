#pragma once

#include "CurveInfoAccess.h"
#include "CurveInfoState.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Object/ObjectHandle.h>
#include <UiFramework/Application/Platform.h>

namespace rocks {

class EditorPackageSet;
class NamePool;

} // namespace rocks

namespace rocks::editor {

class AssetEditorWindow;
class EditDocument;

// 커브의 종류 표시다. 한 커브가 둘 다 가질 수 있다.
enum class CurveInfoFlag : uint8 {
    MorphTarget,
    Material,
};

// 메시나 스켈레톤 하나의 커브 정보 편집이다(Docs/Design/MeshEditor 17.11절 MX9g2 — UE
// UAnimCurveMetaData·SAnimCurveMetadataEditor). 명령 하나가 실행 취소 하나이고, 바뀌는 것이 없으면
// 기록도 없다. 실패하면 에셋은 그대로이고 알림과 Warning으로 알린다. 소유 스레드 전용이다.
//
// 사용 예:
//   edits.Start({.document = document, .packages = &packages, .owner = mesh, .state = state});
//   if (edits.CanEdit() && edits.NameProblem({}, typed).IsEmpty()) { (void)edits.Add(typed); }
class CurveInfoEdits final {
public:
    // 포인터는 Release까지 산다. window는 없어도 된다(알림을 띄우지 않는다). platform의 클립보드
    // 함수가 없으면 복사와 붙여넣기가 꺼진다.
    struct StartArgs {
        EditDocument* document = nullptr;
        EditorPackageSet* packages = nullptr;
        ObjectHandle owner{};
        SharedPtr<CurveInfoState> state{};
        AssetEditorWindow* window = nullptr;
        ui::Platform platform{};
    };

    explicit CurveInfoEdits(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    CurveInfoEdits(const CurveInfoEdits&) = delete;
    CurveInfoEdits& operator=(const CurveInfoEdits&) = delete;

    // 오류: document·state가 없거나 owner가 null InvalidArgument, 두 번 AlreadyExists. packages가
    // 없으면 시작하지만 아무것도 고칠 수 없다.
    Result<void> Start(StartArgs&& args) noexcept;
    // 그 뒤에는 모든 명령이 꺼진다.
    void Release() noexcept;

    // 커브를 가진 에셋을 고칠 수 있는지다.
    bool CanEdit() const noexcept;

    // ---- 이름 ----

    // curve에 앞뒤 빈칸을 뗀 typed를 줄 수 없는 까닭이다. 줄 수 있으면 빈 글이다. curve가 None이면
    // 새 커브의 이름을 본다.
    Text NameProblem(Name curve, StringView typed) const noexcept;
    // 커브를 더하고 그것만 고른다. 오류: 고칠 수 없음 PermissionDenied, 쓸 수 없는 이름
    // InvalidArgument, 편집의 오류.
    Result<void> Add(StringView typed) noexcept;
    // 글이 그대로면 아무것도 하지 않는다. 고른 커브면 새 이름으로 고른 채다. morph target과
    // 애니메이션의 이름은 그대로다. 오류: Add와 같고, 없는 커브는 NotFound다.
    Result<void> Rename(Name curve, StringView typed) noexcept;

    // ---- 고치기 ----

    // 없는 커브는 건너뛴다. 오류: 고칠 수 없음 PermissionDenied, 편집의 오류.
    Result<void> Delete(Span<const Name> curves) noexcept;
    // 오류: 없는 커브 NotFound, 그 밖에는 Delete와 같다.
    Result<void> SetFlag(Name curve, CurveInfoFlag flag, bool set) noexcept;
    // curves 모두에 쓴다. 아래의 연결 본도 같다. 오류: SetFlag와 같다.
    Result<void> SetMaxLod(Span<const Name> curves, uint8 lod) noexcept;

    // 연결 본의 끝에 빈 본(None)을 더한다.
    Result<void> AddBone(Span<const Name> curves) noexcept;
    Result<void> ClearBones(Span<const Name> curves) noexcept;
    // index 앞에 빈 본을 끼운다. 어느 커브에든 index가 없으면 InvalidArgument고 모두 그대로다.
    // 아래도 같다.
    Result<void> InsertBone(Span<const Name> curves, uint32 index) noexcept;
    Result<void> RemoveBone(Span<const Name> curves, uint32 index) noexcept;
    Result<void> DuplicateBone(Span<const Name> curves, uint32 index) noexcept;
    Result<void> SetBone(Span<const Name> curves, uint32 index, Name bone) noexcept;

    // ---- 클립보드 ----

    // 클립보드에 쓸 수 있는지다.
    bool CanCopy() const noexcept;
    // curves를 목록의 차례로 복사한다. 없는 커브는 건너뛴다. 오류: 복사할 수 없거나 빈 curves
    // InvalidArgument, 쓰기의 오류.
    Result<void> Copy(Span<const Name> curves) noexcept;
    bool CanPaste() const noexcept;
    // 있는 이름이면 표시·연결 본·Max LOD를 덮고 없으면 더한 뒤, 붙인 것을 고른다. 커브의 글이
    // 아니면 아무것도 하지 않는다. 오류: 고칠 수 없음 PermissionDenied, 글과 편집의 오류.
    Result<void> Paste() noexcept;

    // None이면 "None"이다. 오류: 이름 읽기와 할당의 오류.
    Result<void> CopyNameText(Name name, String& out) const noexcept;

private:
    using BoneWrite = Delegate<Result<void>(Array<Name>&)>;

    NamePool* Names() const noexcept;
    // 에셋을 실행 취소 기록 하나로 고친다. write는 이름이 겹치지 않는 배열을 받는다.
    Result<void> Edit(StringView title, const CurveInfoWriter& write) noexcept;
    Result<void> EditBones(Span<const Name> curves, const BoneWrite& write) noexcept;
    Result<void> NotifyFailed(StringView action, ErrorCode error) noexcept;

    Allocator& allocator_;
    StartArgs args_{};
};

} // namespace rocks::editor
