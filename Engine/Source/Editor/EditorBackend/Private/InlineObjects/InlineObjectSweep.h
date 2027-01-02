#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/InlineObjects/InlineObjectEdits.h>

namespace rocks::editor {

class EditDocument;
class TransactionHistory;
struct CommandResult;

namespace detail {

// 편집 하나로 참조가 끊긴 안쪽 객체를
// 지운다(Docs/Design/RocksStrata/64-InlineObjects.ko.md 64.4절). 쓰기 전에 대상의 필드에서 안쪽
// 객체를 모으고 쓴 뒤 다시 모아, 빠진 것을 같은 Transaction에서 지운다. 아직 밖에서 강하게 가리키는
// 객체와 거기서 닿는 객체는 남긴다. 명령마다 하나 만든다.
//
// 사용 예(값 명령):
//   InlineObjectSweep sweep(allocator, document);
//   if (auto ready = sweep.Prepare(targets, fields); !ready) { /* 쓰기 전의 실패 */ }
//   auto begun = history.Begin(title);
//   ... 쓴다 ...
//   auto swept = sweep.Run();   // Transaction을 닫기 직전
class InlineObjectSweep final {
public:
    InlineObjectSweep(Allocator& allocator, EditDocument& document) noexcept;

    // targets마다 최상위 필드 fields의 안쪽 객체를 모은다. 문서가 안쪽 객체를 다루지 않거나 그
    // 필드들에 안쪽 객체가 없으면 아무 일도 하지 않고 Run도 그렇다. 오류: 읽기의 오류, 할당 실패.
    Result<void> Prepare(Span<const ObjectHandle> targets, Span<const Guid> fields) noexcept;

    // 이 명령이 만든 객체를 더한다. 쓰기가 실패해 아무 필드도 가리키지 않으면 Run이 지운다. 오류:
    // 할당 실패.
    Result<void> Track(const InlineObjectRemoval& created) noexcept;

    // 끊긴 객체를 지운다. 열린 Transaction의 마지막에 부른다. 오류: 읽기의 오류, 끊을 수 없는
    // 참조 Unsupported, InlineObjectEdits::Destroy의 오류, 할당 실패.
    Result<void> Run() noexcept;

private:
    // 지울 후보다. kept가 참이면 남긴다. outer는 이 후보를 안에 담은 가장 가까운 후보의
    // 번호다(없으면 NoOuter — 대상 하나가 다른 대상의 안쪽 객체일 때만 있다).
    static constexpr uint32 NoOuter = NumericLimits<uint32>::Max();
    struct Candidate {
        InlineObjectRemoval removal;
        bool kept = false;
        uint32 outer = NoOuter;
    };

    // 후보를 강하게 가리키는 참조 하나다.
    struct Edge {
        ObjectHandle owner{};
        uint32 candidate = 0;
    };

    // 대상과 필드의 짝 하나다.
    struct Place {
        ObjectHandle holder{};
        Guid field{};
    };

    // place의 안쪽 객체를 out 끝에 더한다.
    Result<void> Collect(const Place& place, Array<InlineObjectRemoval>& out) const noexcept;
    // 앞뒤를 견주어 candidates_를 채운다.
    Result<void> FindCandidates() noexcept;
    // 후보마다 outer를 정한다.
    Result<void> FindOuters() noexcept;
    // 후보와 그 안의 객체를 members_에 넣는다. 객체는 가장 안쪽 후보의 것이다.
    Result<void> CollectMembers() noexcept;
    // 후보를 가리키는 참조를 edges_에 모은다.
    Result<void> CollectEdges() noexcept;
    // 필드로 설명되지 않는 참조가 있을 때 쓰는 느린 길이다. 후보마다 모든 객체를 한 번 돈다.
    Result<void> CollectEdgesByCandidate() noexcept;
    // 남길 후보를 가린다.
    void KeepReachable() noexcept;
    // 지울 후보끼리의 참조를 기록하며 null로 쓴다.
    Result<void> CutLinks() noexcept;
    // owner가 든 후보의 번호다. 어느 후보의 것도 아니면 candidates_의 크기다.
    usize CandidateOf(ObjectHandle object) const noexcept;
    // owner와 target이 서로 다른 지울 후보의 객체인지다(CutStrongReferences의 간선 거르기).
    static bool LinksRemoved(void* user, ObjectHandle owner, ObjectHandle target) noexcept;

    Allocator& allocator_;
    EditDocument& document_;
    Array<Place> places_;
    Array<InlineObjectRemoval> before_;
    Array<Candidate> candidates_;
    Array<ObjectHandle> nodes_;
    HashMap<ObjectHandle, uint32> members_;
    Array<Edge> edges_;
};

// 값 명령이 연 Transaction을 닫는다. 먼저 sweep이 끊긴 객체를 지운다. 지우지 못하면 이 명령의
// Transaction이 가장 바깥일 때(nested가 거짓) 편집 전체를 취소하고 result를 실패로 채운다. 바깥
// Transaction 안이면 객체를 남기고 Warning을 적는다.
void CloseInlineEdit(InlineObjectSweep& sweep, TransactionHistory& history, uint64 transaction,
                     bool nested, StringView title, CommandResult& result) noexcept;

} // namespace detail

} // namespace rocks::editor
