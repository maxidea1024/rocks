#pragma once

#include "MorphTargetWeights.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <EditorBackend/Documents/DocumentListener.h>
#include <MeshTools/MorphTargetEditing.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class NamePool;
class SkeletalMeshComponent;
struct SkinnedMeshShared;

} // namespace rocks

namespace rocks::editor {

class EditDocument;

// 목록에 보이는 morph target 하나다.
struct MorphTargetInfo {
    // 문서의 원본에서 읽은 값이다.
    MorphTargetEntry entry{};
    // 화면의 메시에 있다. 저장하지 않은 편집은 화면에 없다.
    bool drawn = false;
    // 화면의 메시 LOD 0에서 옮기는 렌더 정점 수다. LOD 0에 없으면 빈 값이다.
    Optional<uint32> vertices{};

    bool operator==(const MorphTargetInfo&) const noexcept = default;
};

// 원본 LOD 하나에 파일로 넣은 morph target이다.
struct MorphTargetFile {
    explicit MorphTargetFile(Allocator& allocator) noexcept : path(allocator) {
    }

    Name target{};
    uint32 lod = 0;
    // 메시에 기록된 자리다(소스 폴더 안이면 상대 경로).
    String path;
};

// 스킨 메시 창의 morph target 상태다(Docs/Design/MeshEditor 17.10절): 문서의 morph target과 화면의
// 메시에서 읽은 값, 미리보기에 덮어쓴 가중치다. 문서가 바뀌면 다시 읽고, 없어진 morph의 가중치는
// 버린다. 이름은 문서의 pool 것이다. 소유 스레드 전용이다.
//
// 에셋을 읽지 못하면 목록을 비우고 Warning을 남긴다. 다시 읽을 때까지 되풀이하지 않는다.
//
// 사용 예:
//   auto state = SharedPtr<MorphTargetState>::TryMake(allocator, allocator);
//   state.Value()->Start({.document = document, .mesh = mesh});
//   state.Value()->ShowMesh(loadedMesh);                // 화면의 메시가 바뀔 때마다
//   state.Value()->SetWeight(selected, 0.5f);
//   state.Value()->WriteTo(previewComponent);           // 프레임마다
class MorphTargetState final : private DocumentListener {
public:
    // document는 Release까지 산다. mesh는 그 문서의 SkeletalMesh다.
    struct StartArgs {
        EditDocument* document = nullptr;
        ObjectHandle mesh{};
    };

    explicit MorphTargetState(Allocator& allocator) noexcept;
    ~MorphTargetState() noexcept;

    MorphTargetState(const MorphTargetState&) = delete;
    MorphTargetState& operator=(const MorphTargetState&) = delete;

    // 에셋을 읽고 듣기 시작한다. 읽지 못해도 시작하고 목록이 비어 있다. 오류: 재료가 모자람
    // InvalidArgument, 두 번 AlreadyExists, 구독의 오류.
    Result<void> Start(const StartArgs& args) noexcept;
    // 문서를 놓는다. 목록과 가중치는 마지막 값으로 남는다.
    void Release() noexcept;

    Span<const MorphTargetInfo> Targets() const noexcept {
        return targets_.View();
    }

    // 없으면 null이다. 목록이 바뀔 때까지 산다.
    const MorphTargetInfo* Find(Name target) const noexcept;
    // target을 LOD lod에 파일로 넣은 기록이다. 없으면 null이다. 목록이 바뀔 때까지 산다.
    const MorphTargetFile* FindFile(Name target, uint32 lod) const noexcept;

    // LOD lod에 morph를 넣을 원본이 있는지다(FindMorphTargetBase).
    bool HasSource(uint32 lod) const noexcept {
        return ((sourceLods_ >> lod) & 1u) != 0;
    }

    // target의 이름 글을 out 끝에 쓴다. 오류: Start 전 NotReady, 이름 읽기와 할당의 오류.
    Result<void> AppendName(Name target, String& out) const noexcept;

    // Targets나 파일 기록, 원본이 있는 LOD가 달라질 때마다 부른다.
    MulticastDelegate<void()>& OnTargetsChanged() noexcept {
        return targetsChanged_;
    }

    // 화면이 mesh를 그린다. mesh의 이름은 다른 pool의 것일 수 있다. 실패는 Warning으로 남긴다.
    void ShowMesh(const SkinnedMeshShared& mesh) noexcept;

    // ---- 가중치 ----

    // 덮어쓴 값이다. 빈 값이면 Auto다.
    Optional<float> Weight(Name target) const noexcept {
        return weights_.Find(target);
    }

    // 치는 값의 상한이다(부호 양쪽). CVar render.morph_target.max_blend_weight를 읽는다.
    static float MaxWeight() noexcept;

    // targets 모두에 weight를 상한 안으로 잘라 쓴다. 문서에 없는 이름은 건너뛴다. 할당에 실패하면
    // Warning을 남기고 그대로 둔다.
    void SetWeight(Span<const Name> targets, float weight) noexcept;

    // targets를 Auto로 되돌리거나(automatic 참), 지금 보이는 값으로 덮어쓴다. 이미 덮어쓴 것은
    // 그대로다.
    void SetAutomatic(Span<const Name> targets, bool automatic) noexcept;

    // 모두 Auto로 되돌린다.
    void ClearWeights() noexcept;

    // 덮어쓴 가중치가 달라질 때마다 부른다.
    MulticastDelegate<void()>& OnWeightsChanged() noexcept {
        return weightsChanged_;
    }

    // 덮어쓴 가중치를 component에 맞춘다. 앞에 쓴 뒤 가중치도 메시도 그대로면 아무것도 하지 않는다.
    // component의 메시에 없는 morph는 건너뛴다. component는 늘 같은 것이다. 오류: 이름 읽기와
    // 할당의 오류(다음에 다시 쓴다).
    Result<void> WriteTo(SkeletalMeshComponent& component) noexcept;

private:
    // 화면의 메시에 있는 morph다.
    struct Drawn {
        Name target{};
        Optional<uint32> vertices{};
    };

    // 문서에서 읽은 값이다.
    struct Read {
        explicit Read(Allocator& allocator) noexcept : entries(allocator), files(allocator) {
        }

        Array<MorphTargetEntry> entries;
        Array<MorphTargetFile> files;
        // LOD 번호의 비트다.
        uint32 sourceLods = 0;
    };

    void OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept override;
    Result<void> ReadMesh(Read& out) noexcept;
    Result<void> ReadDrawn(const SkinnedMeshShared& mesh, Array<Drawn>& out) const noexcept;
    // 문서를 다시 읽는다.
    void Refresh() noexcept;
    // entries_와 drawn_으로 목록을 만들고, 달라졌거나 changed면 알린다.
    void Rebuild(bool changed) noexcept;
    void DropLostWeights() noexcept;
    void NotifyWeights() noexcept;

    Allocator& allocator_;
    EditDocument* document_ = nullptr;
    NamePool* names_ = nullptr;
    ObjectHandle mesh_{};
    Array<MorphTargetEntry> entries_;
    Array<MorphTargetFile> files_;
    uint32 sourceLods_ = 0;
    Array<Drawn> drawn_;
    Array<MorphTargetInfo> targets_;
    MorphTargetWeights weights_;
    // 가중치가 달라질 때마다 오른다.
    uint64 weightsRevision_ = 1;
    // component에 마지막으로 쓴 메시(SkinnedMeshShared::generation)와 가중치 번호다.
    uint64 writtenGeneration_ = 0;
    uint64 writtenRevision_ = 0;
    bool readFailed_ = false;
    MulticastDelegate<void()> targetsChanged_;
    MulticastDelegate<void()> weightsChanged_;
};

} // namespace rocks::editor
