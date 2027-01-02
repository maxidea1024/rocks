#pragma once

#include <AnimationRuntime/SkinningMatrix.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class SkeletalMeshComponent;
struct SkinnedMeshShared;

} // namespace rocks

namespace rocks::editor {

class MeshEditorHost;
class SkeletalMeshEditing;

// 편집 중인 스킨 메시를 미리보기 장면에 그린다(Docs/Design/MeshModeling 3.2절). 도구가 꺼져 있고
// 에셋과 같으면 창의 메시를 그대로 두고, 아니면 그것을 숨기고 지금 자세를 입힌 편집 사본을 그린다.
// 자세나 메시가 바뀐 프레임에만 다시 입힌다. 적용한 뒤에는 새로 쿠킹한 메시가 올 때까지 사본을
// 그린다.
//
// 수명: host와 editing보다 먼저 부순다. 셸 UI 스레드 전용이다.
class EditedMeshPreview {
public:
    EditedMeshPreview(Allocator& allocator, MeshEditorHost& host,
                      const SkeletalMeshEditing& editing) noexcept;
    // 그리던 메시를 지우고 창의 메시를 다시 보인다.
    ~EditedMeshPreview() noexcept;

    EditedMeshPreview(const EditedMeshPreview&) = delete;
    EditedMeshPreview& operator=(const EditedMeshPreview&) = delete;

    // 프레임마다 미리보기의 자세를 맞춘 뒤에 부른다. 실패하면 창의 메시로 돌아가고, 까닭은 같은
    // 오류가 이어지는 동안 한 번만 Warning으로 남긴다.
    void Update() noexcept;

    // 편집 사본을 그리는 중인가다.
    bool IsShown() const noexcept {
        return shown_;
    }
    // 편집 사본을 그리는 컴포넌트다(만들기 전이면 빈 handle).
    ObjectHandle Component() const noexcept {
        return component_;
    }

private:
    SharedPtr<const SkinnedMeshShared> LoadedMesh() const noexcept;
    bool WantsEdited(const SharedPtr<const SkinnedMeshShared>& loaded) noexcept;
    Result<void> Show(const SharedPtr<const SkinnedMeshShared>& loaded) noexcept;
    Result<void> Spawn() noexcept;
    // 편집 사본의 모양과 색을 그리는 메시에 맞춘다. moved가 참이면 자세가 바뀌었다.
    Result<void> Redraw(bool moved) noexcept;
    // 지금 자세를 읽는다. 앞과 다르면 참이다.
    Result<bool> ReadPose() noexcept;
    Result<void> CollectPose(const SkeletalMeshComponent& source, Array<SkinningMatrix>& bones,
                             Array<float>& morphs) const noexcept;
    Result<void> AssignMaterials(const SkinnedMeshShared& loaded) noexcept;
    void Hide() noexcept;

    Allocator& allocator_;
    MeshEditorHost& host_;
    const SkeletalMeshEditing& editing_;
    ObjectHandle actor_{};
    ObjectHandle component_{};
    Array<SkinningMatrix> bones_;
    Array<float> morphs_;
    // 적용하기 전의 메시다. 이것과 다른 메시가 오면 새로 쿠킹한 것이다. 쥐고 있으므로 주소를 다시
    // 쓰지 않는다.
    SharedPtr<const SkinnedMeshShared> stale_{};
    uint64 shownRevision_ = 0;
    uint64 colorRevision_ = 0;
    uint64 sourceRevision_ = 0;
    // 머티리얼을 정한 원본과 창의 메시다. 슬롯의 머티리얼을 바꾸면 창의 메시가 새로 온다.
    uint64 materialRevision_ = 0;
    SharedPtr<const SkinnedMeshShared> materialsOf_{};
    bool shown_ = false;
    bool waits_ = false;
    bool hasPose_ = false;
    // 그리는 메시의 색 층이 편집 사본의 것이 아니라 도구가 보인 색이다.
    bool hasColors_ = false;
    ErrorCode reported_ = ErrorCode::None;
};

} // namespace rocks::editor
