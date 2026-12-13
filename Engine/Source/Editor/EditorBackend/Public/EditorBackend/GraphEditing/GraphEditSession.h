#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/GraphEditing/GraphBinding.h>
#include <EditorBackend/GraphEditing/GraphEditListener.h>
#include <EditorBackend/GraphEditing/GraphSessionRead.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <NodeGraph/GraphMutator.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class GraphCommands;
class GraphEditing;

namespace detail {
class GraphPatchStep;
} // namespace detail

// 에셋 객체 하나의 그래프 편집 세션이다(Docs/Design/NodeGraph 8.7절). 객체의 그래프 필드 위에
// GraphMutator를 세우고, 변경은 GraphCommands가 기록부(TransactionHistory)의 Transaction으로
// 넣는다. GraphEditing이 만들고 소유한다(Open — 직접 만들지 않는다). 키는 (패키지 AssetId, 객체)다.
// 문서 창을 닫아도 남고, 패키지가 닫히거나 다시 열릴 때 사라진다(기록부를 비운 뒤라 세션을
// 가리키는 기록 단계가 남지 않는다).
//
// mutator는 필드 참조를 세션 수명 동안 쥐지만 문서를 만지는 호출(명령·undo·redo·읽기)은 늘 그
// 객체의 Borrow 안에서 한다. Borrow를 잡을 때마다 필드 주소가 처음과 같은지 본다.
//
// 스레드: 에디터 소유 스레드 전용이다.
//
// 사용 예(그래프 화면):
//   auto opened = graphs.Open(document.Id(), material, binding);
//   if (!opened) { return Result<void>::Failure(opened.Error()); }
//   GraphEditSession& session = *opened.Value();
//   (void)session.AddListener(canvas);
class ROCKS_EDITORBACKEND_API GraphEditSession final : private nodegraph::GraphChangeListener {
public:
    // GraphEditing::Open만 부른다(UniquePtr::TryMake가 공개 생성자를 요구한다). fields는
    // binding으로 꺼낸 object의 그래프 필드다.
    GraphEditSession(Allocator& allocator, TransactionHistory& history, EditorPackageSet& set,
                     AssetId asset, ObjectHandle object, const GraphBinding& binding,
                     GraphFields fields) noexcept;
    ~GraphEditSession() noexcept override;

    GraphEditSession(const GraphEditSession&) = delete;
    GraphEditSession& operator=(const GraphEditSession&) = delete;

    AssetId GetAssetId() const noexcept {
        return assetId_;
    }

    ObjectHandle GetObject() const noexcept {
        return object_;
    }

    const GraphBinding& Binding() const noexcept {
        return binding_;
    }

    // mutator가 쓰는 id 공급자다(binding.ids, 없으면 세션의 RandomGraphIdSource). 화면의 노드 생성
    // 메뉴가 새 노드 id를 여기서 받는다. 세션 수명 동안 유효하다.
    nodegraph::GraphIdSource& Ids() noexcept {
        return binding_.ids != nullptr ? *binding_.ids : randomIds_;
    }

    // 그래프 문서 revision이다(mutator — 문서 revision과 다르다. 명령의 expected revision은 문서
    // revision이다).
    uint64 GraphRevision() const noexcept {
        return mutator_->Revision();
    }

    // 읽기 잡기를 만든다. 오류: 객체 조회 오류(StaleHandle·WrongThread 등), 필드 주소가 바뀜
    // InvalidArgument(계약 위반 — Error 로그, 세션은 고장).
    Result<GraphSessionRead> Read() noexcept;

    // 배타 bracket이 열려 있는지다(GraphCommands::BeginInteraction).
    bool InteractionOpen() const noexcept {
        return mutator_->InteractionOpen();
    }

    // 이력 세대다. 등록표 변경이 문서 도메인에 닿을 때마다 오른다 — 그 전에 기록한 단계는 적용을
    // 쓰기 전에 거부한다(GraphPatchStep::CheckApply StaleHandle, 기록부는 RequestReset으로 비운다).
    uint64 HistoryEpoch() const noexcept {
        return epoch_;
    }

    // 세션이 고장이다: mutator DependencyFailed(등록표 검사·할당 실패 — 미룬 반영 포함), 객체를
    // 잡지 못해 등록표 변경을 반영하지 못함, 필드 주소가 바뀜. 패키지를 다시 열 때까지 명령을
    // 거부한다.
    bool IsBroken() const noexcept {
        return broken_ || (mutator_.Get() != nullptr && mutator_->IsBroken());
    }

    // 통지 구독이다. 발행 중 추가는 다음 발행부터, 제거는 즉시다. 오류: 할당 실패 OutOfMemory.
    Result<void> AddListener(GraphEditListener& listener) noexcept;
    void RemoveListener(GraphEditListener& listener) noexcept;

private:
    friend class GraphCommands;
    friend class GraphEditing;
    friend class detail::GraphPatchStep;

    // mutator를 세우고(Initialize) 옛 버전 노드를 옮긴다(Migrate — 기록 없는 변경).
    Result<void> Start() noexcept;

    // 쓰기용 Borrow를 잡는다(인코딩 고정 중 Busy). 필드 주소가 처음과 다르면 InvalidArgument다.
    Result<Borrow<Object>> Hold() noexcept;

    // 그래프·배치 필드의 override를 기록한다(실패는 Warning).
    void RecordOverrides() noexcept;

    // 세션을 고장으로 둔다(Error 로그 — 처음 한 번). 이 세션 단계가 공유 기록부의 undo를 막지 않게
    // 기록부 비우기를 예약한다(RequestReset).
    void MarkBroken(StringView reason, ErrorCode error) noexcept;

    // mutator가 스스로 고장이 됐으면(미룬 등록표 반영 실패) 세션에도 반영한다(MarkBroken).
    void SyncBroken() noexcept;

    void OnGraphChanged(const nodegraph::GraphChangeBatch& batch) noexcept override;

    nodegraph::GraphMutator& Mutator() noexcept {
        return *mutator_;
    }

    Allocator& allocator_;
    TransactionHistory& history_;
    EditorPackageSet& set_;
    AssetId assetId_;
    ObjectHandle object_;
    GraphBinding binding_;
    GraphFields fields_;
    nodegraph::RandomGraphIdSource randomIds_;
    UniquePtr<nodegraph::GraphMutator> mutator_;
    Array<GraphEditListener*> listeners_;
    // 발행 중 깊이와 발행 중 뺀 구독자가 있었는지다(뺀 칸은 null — 발행이 끝나면 지운다).
    uint32 notifying_ = 0;
    bool removedWhileNotifying_ = false;
    bool broken_ = false;
    uint64 epoch_ = 0;
    // 문서 도메인이다(Start에서 읽는다 — 등록표 변경 통지가 객체를 잡기 전에 거른다).
    Name domain_;
};

} // namespace rocks::editor
