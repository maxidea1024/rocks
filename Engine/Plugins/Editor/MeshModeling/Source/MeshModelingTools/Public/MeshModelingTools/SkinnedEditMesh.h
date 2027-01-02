#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <DynamicMesh/DynamicMesh.h>

namespace rocks::editor {

class TransactionHistory;

namespace detail {

class SkinnedEditMeshStep;

} // namespace detail

// 스킨 메시 LOD 하나의 편집 사본이다(Docs/Design/MeshModeling 3.2절 — UE
// USkeletalMeshEditingCache). 도구의 결과는 에셋이 아니라 여기에 쌓이고, 적용할 때 에셋을 한 번
// 고친다. 마지막으로 읽었거나 적용한 메시(기준)도 쥐고 있어 남은 변경을 버릴 수 있다. 에셋은
// 모른다.
//
// 사용 예(MeshToolHost):
//   Result<void> Commit(DynamicMesh&& mesh) noexcept override { return edited_.Commit(Move(mesh));
//   } Result<void> ApplyToAsset() noexcept override {
//       ...에셋의 원본을 edited_.Mesh()로 고친다(열린 Transaction 안)...
//       return edited_.NoteApplied(SourceHashOf(asset));
//   }
//
// 수명: 기록부보다 먼저 부순다. 부술 때 기록부가 쉬고 있어야 한다. 셸 UI 스레드 전용이다.
class ROCKS_MESHMODELINGTOOLS_API SkinnedEditMesh {
public:
    SkinnedEditMesh(Allocator& allocator, TransactionHistory& history) noexcept;
    // 기록부가 바빠 제 단계를 떼지 못하면 Fatal이다(먼저 Detach를 부른다).
    ~SkinnedEditMesh() noexcept;

    SkinnedEditMesh(const SkinnedEditMesh&) = delete;
    SkinnedEditMesh& operator=(const SkinnedEditMesh&) = delete;

    // mesh를 새 기준이자 지금 메시로 삼는다. 남은 변경은 사라진다. 앞 사본의 단계는 번호가 맞지
    // 않아 되돌릴 수 없으므로 기록부에서 먼저 뗀다. 오류: 기록부가 바쁘면 Busy, 할당 실패(메시는
    // 그대로다).
    //
    // source는 mesh를 읽은 원본의 해시다. SourceHash가 에셋의 지금 원본과 다르면 이 사본 밖에서
    // 원본이 바뀐 것이다.
    Result<void> Load(DynamicMesh&& mesh, const ContentHash& source = {}) noexcept;
    // 제 단계를 기록부에서 뗀다. 메시는 그대로다. 오류: 기록부가 바쁘면 Busy.
    Result<void> Detach() noexcept;

    const DynamicMesh& Mesh() const noexcept {
        return mesh_;
    }
    // 메시가 바뀔 때마다 커진다. 미리보기가 다시 그릴지 본다.
    uint64 Revision() const noexcept {
        return revision_;
    }
    // 기준이 담긴 원본의 해시다(Load나 NoteApplied가 받은 값). 적용을 되돌리면 그 앞의 값이다.
    const ContentHash& SourceHash() const noexcept {
        return source_;
    }
    // 적용하지 않은 변경의 수다. 되돌리면 준다.
    uint32 UnappliedCount() const noexcept {
        return unapplied_;
    }

    // 지금 메시를 edited로 바꾸고 열린 Transaction에 단계 하나를 넣는다. 같은 메시면 아무 일도
    // 없다. 오류: 열린 Transaction이 없으면 NotFound, 할당 실패, 기록부의 오류. 실패하면 그대로다.
    Result<void> Commit(DynamicMesh&& edited) noexcept;
    // 지금 메시를 에셋에 적용했다고 적는다. source는 적용한 원본의 해시다. 남은 변경이 0이 되고
    // 기준이 지금 메시가 된다. 에셋을 고친 Transaction 안에서 부른다. 그것을 되돌리면 적용하기 전의
    // 수와 기준으로 돌아간다. 오류는 Commit과 같다.
    Result<void> NoteApplied(const ContentHash& source = {}) noexcept;
    // 남은 변경을 버려 기준으로 돌아간다. title의 되돌리기 하나가 된다. 남은 변경이 없으면 아무
    // 일도 없다. 오류: Commit과 같고, Transaction을 열지 못하면 그 오류다.
    Result<void> Discard(StringView title) noexcept;

    // 메시나 남은 변경의 수가 바뀐 뒤 불린다. 기록부가 되돌리는 동안에도 불리므로 그 안에서
    // 기록하지 않는다.
    void SetOnChanged(Delegate<void()>&& changed) noexcept;

private:
    friend class detail::SkinnedEditMeshStep;

    // 지금 상태에서 다음으로 가는 단계를 기록한다. 기록할 것이 없으면 거짓이다.
    Result<bool> Record(const DynamicMesh& nextMesh, const DynamicMesh& nextBase,
                        uint32 nextUnapplied, const ContentHash& nextSource) noexcept;
    void NoteChanged() noexcept;

    Allocator& allocator_;
    TransactionHistory& history_;
    DynamicMesh mesh_;
    DynamicMesh base_;
    Delegate<void()> changed_{};
    ContentHash source_{};
    uint64 revision_ = 0;
    uint32 unapplied_ = 0;
};

} // namespace rocks::editor
