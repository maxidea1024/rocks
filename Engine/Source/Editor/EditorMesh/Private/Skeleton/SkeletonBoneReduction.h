#pragma once

#include "../MeshEditTarget.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class SkeletalMesh;

} // namespace rocks

namespace rocks::editor {

class AssetEditorWindow;
class EditCommands;
class EditDocument;
class SkeletonState;

// 고른 본에서 뺄 본을 정하는 방법이다.
enum class BoneReductionTarget : uint8 {
    // 고른 본이다.
    Selected,
    // 고른 본의 바로 아래 자식이다. 그 아래는 쿠킹이 함께 뺀다.
    Children,
};

// Skeleton 탭의 LOD Bone Reduction 메뉴가 하는 일이다(Docs/Design/MeshEditor 19.8절 — UE
// SSkeletonTree::RemoveFromLOD): 메시의 LOD마다 뺄 본 목록(bonesToRemove)에 본을 더한다. 명령
// 하나가 실행 취소 하나이고, 실패하면 알림과 Warning을 남긴다. 되돌리려면 실행 취소하거나 Details의
// Bones to Remove에서 지운다. 소유 스레드 전용이다.
//
// 사용 예:
//   reduction.Start({.document = document, .commands = commands, .mesh = mesh, .state = state});
//   reduction.SetShownLod(1);   // 미리보기의 LOD가 바뀔 때마다
//   if (reduction.CanRemove(BoneReductionTarget::Selected)) {
//       reduction.Remove(BoneReductionTarget::Selected, reduction.ShownLod(), true);
//   }
class SkeletonBoneReduction final {
public:
    // 포인터는 Release까지 산다. commands가 없으면 아무것도 고칠 수 없고, window가 없으면 알림을
    // 띄우지 않는다.
    struct StartArgs {
        EditDocument* document = nullptr;
        EditCommands* commands = nullptr;
        ObjectHandle mesh{};
        SharedPtr<SkeletonState> state{};
        AssetEditorWindow* window = nullptr;
    };

    explicit SkeletonBoneReduction(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    SkeletonBoneReduction(const SkeletonBoneReduction&) = delete;
    SkeletonBoneReduction& operator=(const SkeletonBoneReduction&) = delete;

    // 오류: document나 state가 없음 InvalidArgument, 두 번 AlreadyExists.
    Result<void> Start(StartArgs&& args) noexcept;
    // 그 뒤에는 모든 명령이 꺼진다.
    void Release() noexcept;

    // 미리보기가 그리는 LOD다. 메뉴의 LOD다.
    void SetShownLod(uint32 lod) noexcept {
        shownLod_ = lod;
    }

    uint32 ShownLod() const noexcept {
        return shownLod_;
    }

    // 메시를 고칠 수 있는지다.
    bool CanEdit() const noexcept {
        return target_.CanEdit();
    }

    // 뺄 본이 하나라도 있는지다. 뿌리 본과 메시에 없는 본은 뺄 수 없다.
    bool CanRemove(BoneReductionTarget target) const noexcept;
    // LOD lod(andBelow면 뒤 LOD 모두)에서 본을 뺀다. 이미 빠진 본뿐이면 기록하지 않는다. 오류:
    // 꺼져 있거나 없는 LOD InvalidArgument, LOD 설정 에셋이 그 LOD의 본을 정함 PermissionDenied,
    // 쓰기의 오류.
    Result<void> Remove(BoneReductionTarget target, uint32 lod, bool andBelow) noexcept;
    // 어느 LOD의 원본에서도 쓰지 않는 본을 모든 LOD에서 뺀다. 그런 본이 없으면 알린다. 오류: 고칠
    // 수 없거나 LOD 설정 에셋이 있음 PermissionDenied, 원본 읽기·쓰기의 오류(메시는 그대로다).
    Result<void> RemoveUnused() noexcept;

private:
    Result<void> AppendTargets(BoneReductionTarget target, Array<Name>& out) const noexcept;
    // 모든 원본을 읽어 쓰이지 않는 본을 out에 더한다.
    Result<void> AppendUnused(Array<Name>& out) const noexcept;
    Result<void> AppendUnusedOf(const SkeletalMesh& mesh, Array<Name>& out) const noexcept;
    Result<void> Write(const Array<Name>& bones, uint32 lod, bool andBelow) noexcept;
    Result<void> NotifyFailed(ErrorCode error) noexcept;

    Allocator& allocator_;
    MeshEditTarget target_;
    SharedPtr<SkeletonState> state_;
    AssetEditorWindow* window_ = nullptr;
    uint32 shownLod_ = 0;
};

} // namespace rocks::editor
