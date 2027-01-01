#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/ConstructionContext.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabDroppedReferences.h>
#include <WorldBody/WorldBody.h>

// 원형 부분 그래프를 한 transaction에 함께 올리는 공용 부품이다(Docs/Design/Prefab/
// 30-Pf8cPartialGraphs.ko.md 16.38.1절 E5 — spawn·펼치기·쿠킹 평탄화가 쓰고, 원형을 임시 Registry에
// 올려 읽는 도구(번역 text-sync의 override 모으기 — Docs/Design/Localization 7.3절 "LZ5c3d2c 구현
// 규칙")도 쓴다). 그래프마다 Begin·Validate → 모든 그래프 Create → 그래프마다 Apply(import = 같은
// transaction의 다른 그래프 handle) → 호출자 콜백(override 적용) 한 번 → 그래프마다 Required
// 순서다. 그래프 하나인 원형도 같은 순서라 StageWorldBodyObjects + afterApply와 결과가 같다. 노드가
// MaxPrefabNodes를 넘는 원형은 그래프 여럿이고 그래프 사이 참조가 graph import라 그래프 하나씩 올릴
// 수 없으므로 이 부품을 쓴다. registry 소유 스레드 전용이다. 부품은 한 번만 쓴다(Begin → Stage →
// Commit → Finish).
namespace rocks {

// 모든 그래프 필드 적용 뒤·Required 검사 전 콜백이다(nodes는 원형 노드 순서의 handle — 삭제 노드는
// null). 실패하면 Stage가 transaction을 그 오류로 고정한다.
using PrefabGraphAfterFields = Result<void> (*)(ConstructionContext& transaction,
                                                Span<const ObjectHandle> nodes,
                                                void* user) noexcept;

class ROCKS_PREFAB_API PrefabGraphStage {
public:
    // allocator는 그래프 Stage·노드 handle 표·import 표를 둔다(부품보다 오래 산다).
    explicit PrefabGraphStage(Allocator& allocator) noexcept;
    PrefabGraphStage(const PrefabGraphStage&) = delete;
    PrefabGraphStage& operator=(const PrefabGraphStage&) = delete;

    // skip이 뺀 노드를 가리켜 비운 참조를 Stage가 out에 더하게 한다. Begin 앞에 부른다. 원형에 이미
    // 대상이 없는 참조는 더하지 않는다. out은 비어 있어야 하고 부품보다 오래 산다.
    void CollectDropped(PrefabDroppedReferences& out) noexcept {
        dropped_ = &out;
    }

    // Required 검사가 알린 빈 자리가 CollectDropped로 모은 것인지다. load.hooks의 Report 안에서
    // 부른다. 모으지 않으면 거짓이다.
    bool LeftEmpty(const FieldDiagnostic& diagnostic) const noexcept;

    // Begin이 원형을 해석할 때의 표 판정 대신 지금 클래스로 다시 판정하게 한다. 원형을 만든 뒤
    // 클래스가 선언을 지운 원형을 올릴 때 Begin 앞에 부른다(Docs/Design/Prefab/
    // 39-VanishedSubobjects.ko.md 16.46.6절).
    void JudgeAgain() noexcept {
        judgeAgain_ = true;
    }

    // archetype 그래프마다 BeginWorldBody·ValidateWorldBody를 한다. load는 공통 옵션이고 judged·
    // importTypes·skipNodes·afterApply는 그래프마다 여기서 정한다(호출자 값은 쓰지 않는다). skip은
    // 원형 전체 삭제 표지다(비면 없음 — 아니면 원형 노드 수 byte, 그래프 구간으로 자른다).
    // archetype과 skip은 Stage가 사는 동안 살아야 한다. 노드 0개 원형은 그래프가 없어 아무것도 열지
    // 않는다. 객체 노드를 모두 표지한 그래프도 열지 않는다. 루트 하나만 만들 때 원형 전체를 읽지
    // 않기 위해서다.
    //
    // 사용 예:
    //   PrefabGraphStage stage(allocator);
    //   auto begun = stage.Begin(registry, types, access, archetype, load, skip);
    //   if (!begun) { return begun; }
    //   auto nodes = stage.Stage(transaction, &AfterFields, user);
    //   ... transaction.Commit(rootHandles, held) ...
    //   if (auto finished = stage.Finish(); !finished) { return finished; }
    //
    // 삭제 노드를 가리키는 import 표지는 모든 그래프를 연 뒤 대상 그래프 요약의 removed로 만든다
    // (표지 노드의 Outer 자손 포함 — 16.38.1절 E5).
    // 오류: 두 번 부름·skip 길이가 원형 노드 수와 다름 InvalidArgument(계약 위반 — Error 로그),
    // BeginWorldBody·ValidateWorldBody의 오류(진단은 load.diagnostic), 할당 실패. 실패한 부품은
    // 다시 쓰지 못한다(뒤의 Begin·Stage·RemovedReferences는 InvalidArgument).
    Result<void> Begin(ObjectRegistry& registry, TypeRegistry& types,
                       const ObjectAccessContext& access, const PrefabArchetype& archetype,
                       const WorldBodyLoadOptions& load, Span<const uint8> skip) noexcept;

    // 모든 그래프 Create → 그래프마다 Apply(imports — PrefabGraphImportNone·삭제 노드는 null) →
    // after(있으면) → 그래프마다 Required. 반환 view는 원형 노드 순서의 handle이다(Nodes()와 같다 —
    // 부품이 사는 동안 유효하다).
    // 오류: Begin 전·두 번 부름 InvalidArgument(transaction 고정), WorldBody 단계의 오류, after의
    // 오류(transaction을 그 오류로 고정한다), 할당 실패(transaction 고정).
    Result<Span<const ObjectHandle>> Stage(ConstructionContext& transaction,
                                           PrefabGraphAfterFields after, void* user) noexcept;

    // transaction.Commit 성공 뒤 한 번 부른다: 그래프마다 FinishWorldBodyCommit(이벤트 바인딩 연결·
    // 건너뛴 노드 Warning). 오류: 첫 실패의 오류 — Stage 전·단계 실패 뒤·두 번째 호출은
    // FinishWorldBodyCommit의 InvalidArgument다(그래프 없는 노드 0개 원형은 늘 성공).
    Result<void> Finish() noexcept;

    // 원형 노드 node가 삭제 노드를 가리키는 값 수다(그래프 안 참조 NodeSummary().removedReferences
    // + 삭제 노드를 가리키는 import 출현 CountWorldBodyImportReferences — 13.6.2절 진단). 건너뛴
    // 노드는 0이다. 오류: Begin 전·범위 밖 InvalidArgument, 요약 조회의 오류.
    Result<uint32> RemovedReferences(uint32 node) const noexcept;

    // 원형 노드 순서의 handle이다(Stage 뒤 — 삭제 노드는 null).
    Span<const ObjectHandle> Nodes() const noexcept {
        return nodes_.View();
    }

    // 원형 노드 수다(Begin 뒤).
    uint32 NodeCount() const noexcept {
        return archetype_ != nullptr ? archetype_->NodeCount() : 0;
    }

    // 연 그래프 Stage 수다(Begin 뒤 — 노드 0개 원형은 0). 열지 않은 그래프는 세지 않는다.
    usize GraphCount() const noexcept;

private:
    // WorldBodyLoadOptions::droppedReference다. user는 이 부품이다.
    static Result<void> NoteDropped(const GraphDroppedReference& dropped, void* user) noexcept;

    Allocator& allocator_;
    PrefabDroppedReferences* dropped_ = nullptr;
    // 지금 필드를 적용하거나 Required를 보는 그래프다.
    usize graph_ = 0;
    // Begin이 성공하면 둔다(실패하면 null — Stage·RemovedReferences가 거부한다).
    const PrefabArchetype* archetype_ = nullptr;
    // Begin을 불렀는지다(실패해도 참 — 다시 Begin하지 못한다).
    bool begun_ = false;
    bool judgeAgain_ = false;
    // 그래프마다 하나다. 열지 않은 그래프의 자리는 null이다.
    Array<UniquePtr<WorldBodyStage>> stages_;
    // 그래프마다 삭제 노드를 가리키는 import 표지다(그래프 외부 수 byte — 삭제가 없으면 빈다).
    Array<Array<uint8>> removedImports_;
    Array<ObjectHandle> nodes_;
    Array<ObjectHandle> imports_;
    bool staged_ = false;
};

} // namespace rocks
