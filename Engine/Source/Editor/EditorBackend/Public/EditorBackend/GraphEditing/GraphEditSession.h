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

    // 등록표 변경으로 기록부의 이 세션 단계가 낡았는데 기록부를 아직 비우지 못했다(그동안 낡은
    // 단계의 적용은 쓰기 전에 거부된다 — GraphPatchStep::CheckApply).
    bool IsHistoryStale() const noexcept {
        return historyStale_;
    }

    // mutator가 DependencyFailed다(등록표 검사·할당 실패 — 패키지를 다시 열 때까지 명령을
    // 거부한다).
    bool IsBroken() const noexcept {
        return broken_;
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
    bool historyStale_ = false;
    bool broken_ = false;
};

} // namespace rocks::editor
