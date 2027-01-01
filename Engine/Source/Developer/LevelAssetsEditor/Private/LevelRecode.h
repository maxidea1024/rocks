#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectAccessContext.h>
#include <Object/SoftObjectRef.h>
#include <LevelAssets/LevelBody.h>
#include <LevelAssets/LevelEntityLookup.h>
#include <World/EntityRef.h>
#include <World/Level.h>
#include <World/LevelStrip.h>

// 편집 구성 레벨 본문을 Cooked 구성으로 다시 쓴다(Docs/Design/LevelPackage 4.1절 쿠킹, Docs/Design/
// RocksStrata/35-Tryout.ko.md STD176 Tryout 복제 — 같은 변환).
namespace rocks::level_detail {

// 다시 쓰기의 결과 진단이다.
struct LevelRecodeReport {
    // 실패한 본문 진단이다(해석·검증 실패의 에셋 진단 코드 — 그 밖은 None).
    AssetDiagnosticCode code{};
    // 쿠킹 검증 위반 수다(위반으로 실패했을 때만 0이 아니다).
    uint64 violations = 0;
    // 뺀 EditorOnly 객체 수다(성공했을 때).
    LevelStripResult stripped{};
};

// 쿠킹의 배치 기록 고치기다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B2). Tryout 복제는 주지
// 않는다(배치를 고치지 않는다).
struct LevelRecodePlacements {
    // Strip 뒤·인코딩 전에 꺼낸 배치 기록을 고친다(null이면 고치지 않는다). 실패하면 다시 쓰기가
    // 그 오류로 실패한다(진단은 cook이 둔다).
    Result<void> (*cook)(Array<InstancedStruct<>>& placements, void* user) noexcept = nullptr;
    void* user = nullptr;
    // 배치 값 hook 표다(Soft 값·Entity 값 hook을 같이 찾는다). 주면 고친 배치 원소 payload 안 Soft
    // 쓰임을 이 표의 배치 Soft 값 hook으로 softUses(정렬·같은 값 하나)에 합친다
    // (Docs/Design/Prefab/28-Pf7gOverrideMigration.ko.md 16.36.3절 N3 — 표에 hook이 없는 원소
    // 타입은 Warning).
    const AssetTypeHookTable* hooks = nullptr;
    Array<WorldBodySoftUse>* softUses = nullptr;
    // 주면 고친 배치 원소 payload 안 Entity 값(LevelPlacementEntityValue::value)을 hooks 표의
    // 배치 Entity 값 hook으로 entityValues 끝에 모은다(순서·중복 자유 — 쿠킹이 남길 entityLevels
    // 행을 고른다, Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 PA1f3c4).
    Array<Guid>* entityValues = nullptr;
    // 주면 고친 배치 원소가 더하는 노드 타입과 그 값이 고른 클래스를 hooks 표의 배치 타입 hook으로
    // 채운다(TypeId 순·중복 없음 — 본문마다 스크립트 에셋을 상주시킬 클래스, Docs/Design/
    // SparksRelease.ko.md 4.1.1절).
    Array<TypeId>* classTypes = nullptr;
    // 주면 배치 원소가 펼치는 에셋을 hooks 표의 배치 타입 hook으로 합친다(id 순·중복 없음 — 모든
    // 본문의 것을 함께 모은다).
    Array<AssetId>* sources = nullptr;
};

// 다시 쓴 본문에 노드가 실리는지 본다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.8절 4 —
// Tryout native 편집 데이터 노드 고르기). nodes는 편집 구성 본문 객체의 이름 경로(같은 레벨 값
// entityGuid와 Actor 아래 이름 — World::MakeEntityRef)이고, carried에 nodes와 같은 순서로 Cooked
// 본문에 실리면 1, Strip·쿠킹 발견이 뺐으면(EditorOnly 클래스 아래·EditorOnly 필드로만 닿음) 0을
// 둔다. 편집 구성 본문을 해석한 임시 Registry에서 경로가 풀리지 않으면 다시 쓰기가
// InvalidArgument로 실패한다(Error 로그 — 노드 이름이 본문과 어긋났다).
struct LevelRecodeNodeCheck {
    Span<const EntityRef> nodes{};
    Array<uint8>* carried = nullptr;
};

// 쿠킹의 componentData 행 쿠킹이다(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.4절). Tryout
// 복제는 주지 않는다. 둘 다 임시 Registry 접근 범위 안에서 한 번씩 불린다(null이면 건너뛴다).
// locate는 Commit 뒤·Strip 전에(level = 해석한 Level — Strip이 빼기 전이라 행의 노드를 모두 찾을
// 수 있다, stage = 그 본문 — 사라진 선언 Component의 행을 가른다), cook은 Strip·배치·Cooked
// 인코딩이 모두 성공한 뒤·임시 Registry를 닫기 전에(level = 다시 쓴 Level, nodes = Cooked 본문에
// 실린 노드 out.nodes) 불린다. 실패하면 다시 쓰기가 그 오류로 실패한다(진단은 콜백이 둔다).
struct LevelRecodeComponentData {
    Result<void> (*locate)(ObjectRegistry& registry, const ObjectAccessContext& access,
                           ObjectHandle level, const WorldBodyStage& stage,
                           void* user) noexcept = nullptr;
    Result<void> (*cook)(ObjectRegistry& registry, const ObjectAccessContext& access,
                         ObjectHandle level, Span<const ObjectHandle> nodes,
                         void* user) noexcept = nullptr;
    void* user = nullptr;
};

// 나눈 본문 하나다(LevelRecodeCells).
struct LevelRecodePart {
    explicit LevelRecodePart(Allocator& allocator) noexcept
        : body(allocator), placementSoft(allocator), placementTypes(allocator) {
    }

    LevelBodyEncodeResult body;
    // 이 본문의 배치 원소 payload 안 Soft 쓰임이다(LevelRecodePlacements::softUses를 줄 때만).
    Array<WorldBodySoftUse> placementSoft;
    // 이 본문의 배치가 만들 수 있는 타입이다(LevelRecodePlacements::classTypes를 줄 때만).
    Array<TypeId> placementTypes;
};

// 쿠킹이 레벨 본문을 여러 본문으로 나누는 자리다(Docs/Design/WorldStreaming 3.6절 — 스트리밍 셀).
// Tryout 복제도 쓴다. split은 배치 기록 고치기 뒤·인코딩 전에 한 번 불려, level의 Actor
// 일부를 새 Level들로 옮기고 cells에 더한다(더하지 않으면 나누지 않은 것이다). 본문마다 셀 검증
// (LevelCheckPoint::CookedCell)과 인코딩을 하고 parts에 cells 순서로 둔다. 본문이 다른 본문의
// Actor까지 담으면 — 강한 참조가 셀을 넘으면 — 다시 쓰기가 CorruptData로 실패한다
// (report.code StreamingDescriptorsStale).
struct LevelRecodeCells {
    Result<void> (*split)(ObjectRegistry& registry, const ObjectAccessContext& access,
                          ObjectHandle level, Array<RootRef<Level>>& cells,
                          void* user) noexcept = nullptr;
    void* user = nullptr;
    // split 바로 앞에 부른다(null이면 건너뛴다): level의 레벨 인스턴스가 가리키는 안쪽 레벨을
    // level에 합친다(Docs/Design/WorldStreaming 3.8절). 실패하면 다시 쓰기가 그 오류로
    // 실패한다(진단은 embed가 둔다).
    Result<void> (*embed)(ObjectRegistry& registry, const ObjectAccessContext& access,
                          ObjectHandle level, void* user) noexcept = nullptr;
    void* embedUser = nullptr;
    // 남은 주 본문을 인코딩하는 구성이다. Editor는 합치기만 하고 본문을 다시 편집 본문으로 쓰는
    // 길이며(Tryout — 3.8절 11), 그때 split은 null이어야 한다(셀은 늘 Cooked다).
    LevelSaveConfig config = LevelSaveConfig::Cooked;
    // split을 주고 splitOnly가 아니면 null이 아니다.
    Array<LevelRecodePart>* parts = nullptr;
    // 인코딩한 본문마다 한 번 부른다(null이면 건너뛴다): 주 본문이 먼저이고 셀은 parts 순서다.
    // 나누지 않아도 주 본문으로 한 번 불린다. nodes는 그 본문에 실린 노드이고 임시 Registry의
    // 것이라 부른 동안만 유효하다. 실패하면 다시 쓰기가 그 오류로 실패한다.
    Result<void> (*visitNodes)(ObjectRegistry& registry, const ObjectAccessContext& access,
                               Span<const ObjectHandle> nodes, void* user) noexcept = nullptr;
    void* visitUser = nullptr;
    // 참이면 split까지만 하고 어떤 본문도 인코딩하지 않는다(셀 번호만 알고 싶을 때). out은
    // 그대로이고 visitNodes·nodeCheck·componentData->cook도 부르지 않는다.
    bool splitOnly = false;
};

// level(임시 Registry의 Strip한 Level)의 배치 기록을 꺼내 placements.cook으로 고친 뒤 다시 넣는다.
// 고치기가 실패해도 기록은 다시 넣는다(임시 Registry는 버리지만 Level 상태를 섞지 않는다). 오류:
// cook의 오류, 객체 접근 오류.
Result<void> CookRecodedPlacements(Allocator& allocator, ObjectRegistry& registry,
                                   const ObjectAccessContext& access, ObjectHandle level,
                                   const LevelRecodePlacements& placements) noexcept;

// editorBytes(편집 구성 graph v2 본문, tables는 그 타입 표)를 registry의 타입·이름 pool로 정책 없는
// 임시 Registry에 해석하고 EditorOnly 클래스 객체를 뺀 뒤(StripEditorOnlyLevelObjects) Cooked
// 구성으로 다시 인코딩해 out에 둔다. 임시 Registry는 이 호출 안에서 context로 만들고
// 닫는다(용도마다 다른 값 — 쿠커와 Tryout의 문맥을 나눈다). use는 로그에 쓰는 용도
// 이름이다("cooking", "tryout"). placements를 주면 Strip 뒤 배치 기록을 꺼내 placements->cook으로
// 고치고 다시 넣은 뒤 인코딩하고, 고친 원소의 payload 안 Soft 값·Entity 값을 모은다(쿠킹 —
// 16.37.3절 B2, 16.39.2절 PA1f3c4). nodeCheck를 주면 인코딩 뒤 그 노드가 Cooked 본문에 실리는지
// carried에 둔다(LevelRecodeNodeCheck). componentData를 주면 Strip 전에 componentData->locate를,
// 인코딩·nodeCheck 뒤에 componentData->cook을 부른다(LevelRecodeComponentData — 나누었으면 모든
// 본문의 노드로 한 번). cells를 주면 본문을 나누고 out에는 남은 주 본문을 둔다(LevelRecodeCells).
// hook은 null이면 하지 않는다. profileId(쿠킹 — 대상 프로파일 id)를 주면 모든 본문의 플랫폼별 값을
// 그 프로파일의 값으로 쓴다(EncodeLevelBody). Tryout은 비운다. 소유 스레드(registry 소유) 전용이다.
//
// 오류: 본문 해석·검증 오류(report.code에 진단 — CorruptPackage 등, 모르는 타입 NotFound),
// 쿠킹 검증 위반 InvalidArgument(위반마다 Error 로그, report.violations), Strip·인코딩 오류,
// 배치 기록 꺼내기·고치기(cook)·Soft 값·Entity 값 모으기 오류(Error 로그), nodeCheck 노드가 본문에
// 없음 InvalidArgument(Error 로그), componentData->locate·cook의 오류, 임시 Registry 닫기 오류,
// 할당 실패.
Result<void> RecodeLevelBodyCooked(
    Allocator& allocator, ObjectRegistry& registry, AssetId asset, Span<const uint8> editorBytes,
    const WorldBodyTables& tables, ContextId context, StringView use, LevelBodyEncodeResult& out,
    LevelRecodeReport& report, const LevelRecodePlacements* placements,
    const LevelRecodeNodeCheck* nodeCheck, const LevelRecodeComponentData* componentData,
    const LevelRecodeCells* cells, StringView profileId = {}) noexcept;

} // namespace rocks::level_detail
