#pragma once

#include "ShownVertices.h"

#include <Animation/BoneHierarchy.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <MeshModelingTools/MeshToolHost.h>
#include <MeshModelingTools/MeshToolSession.h>
#include <MeshModelingTools/SkinnedEditMesh.h>
#include <MeshSource/MeshSource.h>

namespace rocks::editor {

class MeshEditorHost;
class MeshModelingWorkers;
class MeshToolRegistry;

// 스킨 메시 편집기 창 하나의 편집 사본과 도구 세션이다(Docs/Design/MeshModeling 3.3절, 3.4절).
// 고르는 LOD의 원본을 읽어 사본을 만들고, 도구의 결과를 쌓고, 적용할 때 에셋에 쓴다. 사본 밖에서
// 원본이 바뀌면 사본을 새로 만든다.
//
// 사용 예(창의 확장):
//   SkeletalMeshEditing editing(allocator, host, registry, workers);
//   if (auto opened = editing.Open(); !opened) { ... }
//   editing.Tick(seconds);                              // 프레임마다
//   (void)editing.Session().Start("Smooth");
//   if (auto applied = editing.Apply(); !applied) { ... }  // Apply 단추
//
// 수명: host, registry, workers보다 먼저 부순다. 부술 때 기록부가 쉬고 있어야 한다. 셸 UI 스레드
// 전용이다.
class SkeletalMeshEditing final : public MeshToolHost {
public:
    SkeletalMeshEditing(Allocator& allocator, MeshEditorHost& host, MeshToolRegistry& registry,
                        MeshModelingWorkers& workers) noexcept;
    ~SkeletalMeshEditing() noexcept;

    SkeletalMeshEditing(const SkeletalMeshEditing&) = delete;
    SkeletalMeshEditing& operator=(const SkeletalMeshEditing&) = delete;

    // 세션을 열고 지금 LOD의 사본을 만든다. 고칠 수 없는 LOD면 사본 없이 성공한다. 오류: 세션을
    // 여는 오류.
    Result<void> Open() noexcept;

    MeshToolSession& Session() noexcept {
        return session_;
    }
    const MeshToolSession& Session() const noexcept {
        return session_;
    }

    // 사본이 있어 도구를 켤 수 있는가다.
    bool IsReady() const noexcept {
        return loaded_;
    }
    // 사본의 LOD다. 사본이 없으면 뜻이 없다.
    uint32 Lod() const noexcept {
        return lod_;
    }
    // 사본을 처음 읽은 원본이다. 사본의 머티리얼 번호는 그 다각형 묶음의 번호다.
    const MeshSource& Original() const noexcept {
        return original_;
    }
    // 도구가 보이는 메시다(넘기지 않은 결과, 없으면 편집 중인 메시).
    const DynamicMesh& ShownMesh() const noexcept;
    // ShownMesh가 바뀔 때마다 커진다.
    uint64 ShownRevision() const noexcept {
        return shownRevision_;
    }
    // 머티리얼 대신 보일 정점 색이다. 비었거나 길이가 ShownMesh의 VertexIdLimit이다.
    Span<const LinearColor> VertexColors() const noexcept {
        return colors_.View();
    }
    // VertexColors가 바뀔 때마다 커진다.
    uint64 ColorRevision() const noexcept {
        return colorRevision_;
    }
    // ShownRevision과 ColorRevision이 같은 동안 바뀐 정점과, 그린 정점의 자리다. 미리보기가 쓴다.
    ShownVertices& Shown() noexcept {
        return shown_;
    }
    // 에셋의 원본이 사본의 것과 달라질 때마다(적용과 그 되돌리기, 새로 읽기) 커진다. 미리보기가
    // 새로 쿠킹한 메시를 기다릴지 본다.
    uint64 SourceRevision() const noexcept {
        return sourceRevision_;
    }
    uint32 UnappliedCount() const noexcept {
        return loaded_ ? edited_.UnappliedCount() : 0;
    }
    // 도구가 보인 글이다(없으면 비었다).
    const Text& Notice() const noexcept {
        return notice_;
    }

    // 도구가 포인터 옆에 보일 글과, viewport 왼쪽 위에서 잰 그 자리(논리 픽셀)다.
    const Text& PointerText() const noexcept {
        return pointerText_;
    }
    Vec2d PointerTextPlace() const noexcept {
        return pointerTextPlace_;
    }

    // 도구를 쓸지다. 끄면 켜진 도구를 끝내고 사본을 놓는다. 오류: 끄는데 도구가 남거나 적용하지
    // 않은 변경이 있으면 Busy(먼저 Apply나 Discard).
    Result<void> SetEnabled(bool enabled) noexcept;
    bool IsEnabled() const noexcept {
        return enabled_;
    }

    // 창의 LOD와 에셋의 원본을 사본과 맞추고 도구의 Tick을 부른다. 기록부가 바쁘면 맞추기를
    // 다음으로 미룬다.
    void Tick(double seconds) noexcept;
    // 사본이 에셋과 맞는지 바로 본다. 같은 문서 판과 LOD는 한 번만 본다. 오류: 기록부가 바쁘면
    // Busy(다음에 다시 본다), LOD를 바꾸기 전 적용의 오류와 메시 빌리기의 오류(문서나 LOD가 바뀌면
    // 다시 본다).
    Result<void> Sync() noexcept;

    // 켜진 도구를 끝내고(수락할 수 있으면 수락) 남은 변경을 에셋에 적용한다. 되돌리기 하나다. 오류:
    // 기록부가 바쁘거나 도구가 끝나지 않으면 Busy, 도구를 끝내는 오류, 적용의 오류. 실패하면 남은
    // 변경은 그대로다.
    Result<void> FinishAndApply() noexcept;
    // 남은 변경을 에셋에 적용한다. 도구는 그대로다. 남은 것이 없으면 아무 일도 없다.
    Result<void> Apply() noexcept;
    // 남은 변경을 버린다. 되돌릴 수 있다. 도구가 켜져 있으면 먼저 취소한다.
    Result<void> Discard() noexcept;

    // 사본, 알릴 글, 쓸 수 있는가가 바뀐 뒤 불린다. 기록부가 되돌리는 동안에도 불린다.
    void SetOnChanged(Delegate<void()>&& changed) noexcept {
        changed_ = Move(changed);
    }

    // --- MeshToolHost ---
    TransactionHistory& History() noexcept override;
    const DynamicMesh& Mesh() const noexcept override {
        return edited_.Mesh();
    }
    Result<void> Commit(DynamicMesh&& mesh) noexcept override;
    Result<void> ApplyToAsset() noexcept override;
    void SettleEdits(bool keeps) noexcept override;
    ObjectHandle SettingsOuter() const noexcept override;
    const BoneHierarchy* Bones() const noexcept override;
    Optional<uint32> CurrentBone() const noexcept override;
    Result<void> ReadSelectedBones(Array<uint32>& bones) const noexcept override;
    void SelectBone(uint32 bone) noexcept override;
    Result<void> ReadClipboardText(String& text) const noexcept override;
    Result<void> WriteClipboardText(StringView text) noexcept override;
    EditorPreviewViewport* Viewport() noexcept override;
    Result<WorkerScheduler*> Workers() noexcept override;
    void ShowNotice(const Text& notice) noexcept override;
    void ShowPointerText(const Text& text, const Vec2d& pixel) noexcept override;
    void ShowPreview(const DynamicMesh* mesh) noexcept override;
    Result<void> ShowVertexColors(Span<const LinearColor> colors) noexcept override;
    Result<void> NoteShownWeights(Span<const uint32> vertices) noexcept override;
    Result<void> UpdateVertexColors(Span<const uint32> vertices,
                                    Span<const LinearColor> colors) noexcept override;
    Result<uint64> ReadShownPositions(uint64 revision, Array<Vec3d>& positions,
                                      Array<uint32>& moved) const noexcept override;
    void FocusViewport() noexcept override;
    void RequestUpdate() noexcept override;

    // 세부 판이 하던 편집을 끝내는 함수다(SettleEdits가 부른다). 참이면 확정, 거짓이면 버린다.
    void SetEditSettler(Delegate<void(bool)>&& settle) noexcept {
        settle_ = Move(settle);
    }

private:
    Result<void> Load(uint32 lod) noexcept;
    // 사본을 비운다. 단계를 떼지 못하면 Busy다.
    Result<void> Unload() noexcept;
    Result<void> WriteAsset() noexcept;
    Result<void> ListenToBones() noexcept;
    Result<void> CopyBones(BoneHierarchy& bones) const noexcept;
    // 고른 본이 바뀌었으면 세션에 알린다.
    void OnBonePicked() noexcept;
    Result<void> SyncLod(uint32 lod) noexcept;
    void OnEditedChanged() noexcept;
    void NoteChanged() noexcept;
    void NoteShown() noexcept;

    Allocator& allocator_;
    MeshEditorHost& host_;
    MeshModelingWorkers& workers_;
    SkinnedEditMesh edited_;
    // 사본을 처음 읽은 원본이다. 사본에 담을 자리가 없는 속성을 적용할 때 여기서 옮긴다.
    MeshSource original_;
    // 사본을 읽은 때의 본이다.
    BoneHierarchy bones_;
    Array<LinearColor> colors_;
    ShownVertices shown_;
    MeshToolSession session_;
    const DynamicMesh* preview_ = nullptr;
    Text notice_{};
    Text pointerText_{};
    Vec2d pointerTextPlace_{};
    Delegate<void()> changed_{};
    Delegate<void(bool)> settle_{};
    DelegateHandle picked_{};
    DelegateHandle skeletonChanged_{};
    // 세션에 마지막으로 알린 지금 본이다.
    Optional<uint32> notedBone_{};
    uint64 shownRevision_ = 1;
    uint64 colorRevision_ = 1;
    uint64 sourceRevision_ = 1;
    // sourceRevision_를 마지막으로 키운 때의 원본이다.
    ContentHash source_{};
    // 마지막으로 에셋과 견준 문서 판과 LOD다.
    uint64 documentRevision_ = 0;
    uint32 checkedLod_ = 0;
    uint32 lod_ = 0;
    bool loaded_ = false;
    bool enabled_ = true;
    bool checked_ = false;
    // 이 원본은 읽지 못했다. 에셋이나 LOD가 바뀔 때까지 다시 읽지 않는다.
    bool failed_ = false;
};

} // namespace rocks::editor
