#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Result.h>
#include <EditorBackend/Selection/SelectionListener.h>
#include <EditorBackend/Selection/SelectionTypes.h>

namespace rocks::editor {

class EditDocument;
struct ObjectRemapInput;

namespace detail {
class SelectionStep;
} // namespace detail

// 문서 하나의 선택이다(Docs/Design/RocksStrata/18-SelectionAndCommands/ 18.4절 — UE
// UTypedElementSelectionSet). 원소는 문서 Registry 객체의 handle이고 고른 순서를 지키는 유일
// 목록이다(마지막이 가장 최근 — gizmo 기준점). EditDocument가 소유한다. 소유 스레드 전용이다.
//
// 기록(STD21): 문서 기록부에 열린 Transaction이 있으면 바꾸면서 선택 단계를 기록한다(같은
// Transaction의 마지막 단계가 이 집합의 선택 단계면 그 단계를 고친다). 기록할 수 없는 상태(적용 중·
// 기록 통지 중·구조 진입 도중, 열린 Transaction이 있으면 관찰자 콜백 안·끌기 중)면 바꾸지 않고
// Busy다. 열린 Transaction이 없으면 기록하지 않으므로 관찰자 콜백 안·끌기 중에도 바꾼다(UE Modify와
// 같다). 선택은 문서 revision을 올리지 않는다.
//
// 수명: 이 집합을 가리키는 선택 단계가 기록부에 남아 있는 동안 살아야 한다(남은 채 소멸하면 Fatal).
// World 문서는 기록부를 문서와 함께 부순다. 기록부를 나눠 쓰는 문서(ST4e 에셋 문서)는 닫을 때
// 기록부를 비운다.
//
// 사용 예(Outliner 클릭):
//   TransactionScope scope(document.History(), "Select");
//   const ObjectHandle picked[] = {actor};
//   auto changed = document.Selection().Apply({SelectionMode::Replace, picked});
class ROCKS_EDITORBACKEND_API SelectionSet {
public:
    SelectionSet(Allocator& allocator, EditDocument& document) noexcept;
    ~SelectionSet();

    SelectionSet(const SelectionSet&) = delete;
    SelectionSet& operator=(const SelectionSet&) = delete;

    // 고른 순서의 원소다(다음 변경까지 유효하다).
    Span<const ObjectHandle> Elements() const noexcept {
        return elements_.View();
    }

    bool Contains(ObjectHandle handle) const noexcept {
        return index_.Contains(handle);
    }

    usize Count() const noexcept {
        return elements_.Size();
    }

    // 바뀔 때마다 오른다(화면 캐시용 — 0부터).
    uint64 Serial() const noexcept {
        return serial_;
    }

    // 선택을 바꾼다. 먼저 살아 있지 않은 원소를 기록 없이 뺀다(Prune). 바뀐 것이 없으면 기록·통지가
    // 없다. 오류: 기록부 구조 진입 검사 거부(열린 Transaction 없음 제외 — Busy 등)·문서의 선택 진입
    // 거부(구조 진입 도중)는 그 오류, 할당 실패 OutOfMemory. 검사에서 거부하면 선택은 그대로다
    // (할당 실패면 살아 있지 않은 원소만 빠졌을 수 있다). filter가 있고 묶여 있으면 새로 넣을
    // 대상마다 묻는다(지금 골라져 있는 것·빼는 것은 묻지 않는다). 넣을 것이 거부로 하나도 남지 않은
    // Replace는 선택을 그대로 둔다.
    Result<SelectionOutcome> Apply(const SelectionEdit& edit,
                                   const SelectionFilter* filter = nullptr) noexcept;

    // edit을 Apply하면 선택이 바뀌는지를 바꾸지 않고 본다(18.4절 — Select 명령이 범위를 열기 전에
    // 부른다). Apply와 같은 계산을 살아 있는 원소만 남긴 지역 목록으로 한다(Apply가 먼저 하는
    // Prune과 같은 결과 — 이 집합은 바꾸지 않고 통지하지 않는다). outcome이 있으면 Apply가 낼
    // 결과를 채운다. 오류: 할당 실패 OutOfMemory.
    //
    // 사용 예:
    //   auto changes = selection.WouldChange({SelectionMode::Add, picked});
    //   if (changes && !changes.Value()) { return; }   // 이미 골라져 있다
    Result<bool> WouldChange(const SelectionEdit& edit, SelectionOutcome* outcome = nullptr,
                             const SelectionFilter* filter = nullptr) const noexcept;

    // 문서의 살아 있는 객체가 아닌 원소를 기록 없이 빼고 뺀 수를 낸다(뺐으면 cause Prune 통지).
    // 기록부 적용 중에도 돈다(같은 Transaction의 선택 단계가 적용 결과를 덮어쓴다).
    usize Prune() noexcept;

    // Prune과 같고, 살아 있지만 이제 고를 수 없는 원소(EditDocument::IsSelectable이 거짓)도 뺀다.
    // 목록에서 빠진 Actor를 고른 채로 두지 않는다(WorldDocument::SyncActorList).
    usize PruneUnselectable() noexcept;

    // Sparks reload 뒤 원소를 다시 잇는다(Docs/Design/RocksStrata/18-SelectionAndCommands/ 18.4절
    // reload remap, 15장 15.13절 2 — 기록부 교체 구간 안에서만). 원소가 pairs의 old면 새 handle로
    // 바꾸고(순서 유지 — 새 handle이 이미 있으면 옛 자리를 뺀다) ended와 살아 있지 않은 원소를
    // 뺀다. 기록하지 않는다. 바뀐 것이 있거나 남은 원소의 형이 revisedTypes에 들면 cause
    // Reinstanced로 한 번 알리고 참이다(남은 원소의 형을 읽지 못하면 Warning 뒤 알린다). 할당
    // 실패면 선택을 비우고 Warning 뒤 알린다(옛 handle을 남기지 않는다). 오류(바뀌지 않는다):
    // 교체 구간 밖, 입력 검사(TransactionHistory::RemapObjects와 같다 — pairs의 null·from 중복·to
    // 중복·to가 from에 있음·from이나 to가 ended에도 있음·ended의 null) InvalidArgument.
    //
    // 사용 예(셸 — 기록부 RemapObjects 다음):
    //   (void)selection.Remap(input);
    Result<bool> Remap(const ObjectRemapInput& input) noexcept;

    // Sparks reload 결과가 미완일 때 선택을 기록 없이 비운다(Docs/Design/ScriptRuntime/
    // 38-EI6f3b.ko.md 32.128절 b-D8 — 기록부 RequestReset과 함께 옛 handle을 남기지 않는 물러나기,
    // 기록부 교체 구간 안에서만). 원소가 있었으면 cause Reinstanced로 한 번 알리고 참, 비었으면
    // 통지 없이 거짓이다. 오류(바뀌지 않는다): 교체 구간 밖 InvalidArgument.
    //
    // 사용 예(셸 — DrainEditChanges가 incomplete일 때):
    //   history.RequestReset();
    //   (void)selection.ClearReinstanced();
    Result<bool> ClearReinstanced() noexcept;

    // 구독자를 더한다(이미 있으면 InvalidArgument, 할당 실패 OutOfMemory). Remove까지 살아야 한다.
    Result<void> AddListener(SelectionListener& listener) noexcept;
    void RemoveListener(SelectionListener& listener) noexcept;

    // 통지 묶음이다(SelectionBatch가 부른다). 가장 바깥 End에서 바뀐 것이 있었으면 한 번 알린다.
    // cause는 묶음 안에 Command가 있었으면 Command, 아니면 마지막 것이다.
    void BeginBatch() noexcept;
    void EndBatch() noexcept;

private:
    friend class detail::SelectionStep;

    // keeps(handle)이 거짓인 원소를 기록 없이 빼고 뺀 수를 준다.
    template <class Keeps>
    usize PruneWith(Keeps keeps) noexcept;

    // list로 바꾼다(선택 단계 적용 — 살아 있지 않은 handle은 건너뛰고 경고). 바꿨으면 참이다.
    // 오류: 할당 실패 OutOfMemory(선택은 그대로다).
    Result<bool> Assign(Span<const ObjectHandle> list, SelectionCause cause) noexcept;

    // edit을 적용한 다음 목록을 next에 만들고 결과를 낸다(바꾸지 않는다 — Apply·WouldChange 공용).
    // 오류: 할당 실패 OutOfMemory.
    // current는 지금 목록(Apply는 Prune 뒤 elements_, WouldChange는 살아 있는 원소만 남긴
    // 사본)이다.
    Result<SelectionOutcome> BuildNext(const SelectionEdit& edit, Span<const ObjectHandle> current,
                                       const SelectionFilter* filter,
                                       Array<ObjectHandle>& next) const noexcept;

    // next로 바꾸고 색인을 다시 만든다(index_는 next 크기만큼 확보돼 있어야 한다).
    void Replace(Array<ObjectHandle>& next) noexcept;

    // 바뀐 뒤의 통지다(묶음 중이면 미룬다).
    void Changed(SelectionCause cause) noexcept;

    EditDocument& document_;
    Allocator& allocator_;
    Array<ObjectHandle> elements_;
    HashSet<ObjectHandle> index_;
    Array<SelectionListener*> listeners_;
    // 마지막으로 기록한 선택 단계와 그 Transaction이다(같은 Transaction이면 합친다).
    detail::SelectionStep* lastStep_ = nullptr;
    uint64 lastTransaction_ = 0;
    // 이 집합을 가리키는 살아 있는 선택 단계 수다(SelectionStep이 센다 — 소멸 때 0이어야 한다).
    usize liveSteps_ = 0;
    uint64 serial_ = 0;
    uint32 emitting_ = 0;
    uint32 batchDepth_ = 0;
    SelectionCause pendingCause_ = SelectionCause::Command;
    bool pending_ = false;
    bool listenerRemoved_ = false;
};

} // namespace rocks::editor
