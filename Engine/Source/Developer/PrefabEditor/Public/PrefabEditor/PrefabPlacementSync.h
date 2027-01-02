#pragma once

#include <Core/Containers/HashMap.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <PrefabEditor/PrefabOverrideCollect.h>

// 편집기 레벨 배치 동기화다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.7절 PF5e2). 저장 직전
// (LevelEditing PrepareLevelSave — World::SyncLevelPlacements) Level의 추적 프리팹 인스턴스마다
// override를 수집해 PrefabPlacement 원소로 배치 기록을 다시 만든다. 펼친 Actor는 저장하지 않는다.
//
// 사용 예(편집기 — 배치 hook 뒤에):
//   auto sync = PrefabPlacementSync::Create(allocator, *placements);
//   auto saved = SaveLevel(allocator, set, lock, world, level, levelId);   // sync가 불린다
//
// 스레드: 편집기 게임 스레드(World 소유 스레드) 전용이다.
namespace rocks {

// 인스턴스 하나를 기록할 때 편집 세션이 주는 수집 입력이다(nodes·added·instanceGuid는 추적 항목에서
// 온다 — PrefabCollectInput의 같은 이름 칸과 뜻이 같다).
struct PrefabPlacementCaptureInput {
    // 편집 중 이 인스턴스에 더한 최상위 Actor다.
    Span<const ObjectHandle> addedRoots{};
    // 새 추가 노드의 NodeGuid 콜백이다(비면 새 추가 노드가 있을 때 수집 오류 —
    // PrefabPlacementSync는 자기 기본 대응표를 넣는다).
    PrefabNodeGuids guids;
    // 명시 override다(null 가능).
    const PrefabExplicitOverrides* explicitOverrides = nullptr;
    // 선택 출력: 주소 번호 대응이다(null 가능 — PrefabCollectInput::numbers와 같다, 들어올 때
    // 비우고 실패하면 빈다).
    HashMap<ObjectHandle, uint32>* numbers = nullptr;
    // 선택 출력: 앵커 frame 불일치 root 수다(null 가능 — PrefabCollectInput::frameMismatches와
    // 같다).
    uint32* frameMismatches = nullptr;
    // 흡수한 추가 중첩 층 G다(PrefabCollectInput::absorbedNested와 같다 — 전파가 다음 기록을
    // 모을 때만 준다).
    Span<const Guid> absorbedNested{};
};

// 추적 인스턴스 instance를 배치 기록 out으로 만든다(sync의 한 인스턴스 몫, 편집 undo의 삭제 전
// 기록). out에 {지역 instanceGuid, 원형 에셋(경로 빈 Soft 값 — 대표 객체), resolvedRevision,
// transform}과 CollectPrefabOverrides 집합을 채운다(out의 앞 값은 버린다 — 실패하면 out은 정해지지
// 않는다). transform은 레벨 좌표다(옮긴 Level이면 인스턴스의 World 값에 레벨 Transform 역변환 —
// Docs/Design/Prefab 16.42절 T4). issues·failure는 CollectPrefabOverrides와 같다.
//
// 사용 예(편집 undo — 배치 인스턴스 삭제):
//   PrefabPlacement captured(allocator);
//   if (auto made = CapturePrefabPlacement(prefabs, id, {}, captured); !made) { return made; }
//   ... 인스턴스 Actor 파괴 ...   // undo: SpawnPrefabPlacement(placements, level, captured)
//
// 오류: 추적하지 않은 spawn의 id Unsupported, 낡은 id StaleHandle, 부착 부모가 있는 인스턴스
// InvalidArgument(Error 로그 — 1차 배치 기록은 부착을 저장하지 않는다), Soft 값 대입 오류,
// CollectPrefabOverrides의 오류.
ROCKS_PREFABEDITOR_API Result<void>
CapturePrefabPlacement(PrefabWorld& prefabs, PrefabInstanceId instance,
                       const PrefabPlacementCaptureInput& input, PrefabPlacement& out,
                       Array<PrefabOverrideIssue>* issues = nullptr,
                       AssetDiagnostic* failure = nullptr) noexcept;

// 배치를 기록하다가 만난 것 하나다.
struct PrefabPlacementIssue {
    PrefabInstanceId instance;
    // 진단이 난 노드의 주소다. node가 영이면 어느 노드인지 모른다.
    PrefabOverrideIssue override;
    // 이 인스턴스를 기록하지 못한 오류다. None이면 기록은 했고 그 항목만 버리거나 그대로 옮겼다.
    ErrorCode error = ErrorCode::None;
};

// 편집 세션 입력 콜백이다. sync가 인스턴스마다 부른다(input은 guids가 기본 대응표인 채로 들어온다).
// 오류를 돌려주면 그 오류로 sync(저장)가 실패한다. 준 addedRoots Span은 그 인스턴스를 Capture할
// 때까지만 산다고 본다(전파 RebasePrefabWorldInstances는 fill 직후 복사한다). addedRoots는
// 인스턴스마다 겹치지 않아야 한다(같은 Actor를 두 인스턴스에 주면 전파가 그 둘을 InvalidArgument로
// 거부한다).
struct PrefabPlacementInputs {
    Result<void> (*fill)(PrefabInstanceId instance, const PrefabInstanceRecord& record,
                         PrefabPlacementCaptureInput& input, void* user) noexcept = nullptr;
    // 콜백에 그대로 넘긴다. PrefabPlacementSync보다 오래 산다.
    void* user = nullptr;
    // Collect가 인스턴스를 모두 본 뒤 한 번 부른다(없어도 된다). issues는 호출 동안만 산다. 비어
    // 있으면 문제가 없었다.
    void (*report)(Span<const PrefabPlacementIssue> issues, void* user) noexcept = nullptr;
};

// PrefabLevelPlacements에 편집기 sync 몫을 둔다(SetSync — 소멸이 ClearSync). sync는
// PrefabWorld::CollectInstances(level) 순(지역 instanceGuid 순 — 같은 상태면 같은 저장 byte)으로
// 인스턴스마다 CapturePrefabPlacement하고, 모두 성공하면 PrefabPlacement 원소를 spawn 실패로
// 보관한 원소(PrefabLevelPlacements::CollectFailed — 원래 byte 그대로, Docs/Design/Prefab
// 16.6a절)와 instanceGuid 순으로 섞어 낸다(추적 항목은 바꾸지 않는다). 한 인스턴스라도 실패하면 첫
// 오류로 sync가 실패한다(저장 실패 — 집합을 조용히 비우지 않는다, out은 그대로). 안전 지점(settled)
// 전제다 — 저장은 IsSettled 뒤에 부른다.
//
// 새 추가 노드(편집 중 더한 Component 등)의 NodeGuid는 처음 물을 때 무작위로 발급해 기억한다(같은
// 노드에 같은 값 — PrefabEditSession과 같은 규칙). NodeGuid 출처는 하나여야 한다: 명시 override는
// 추가 노드를 NodeGuid로 찾으므로 세션은 추가 노드 NodeGuid를 NodeGuid()에서 받거나 fill에서
// guids를 자기 표로 바꾼다(편집 undo의 CapturePrefabPlacement도 같은 guids). 한계: 표는 handle
// 열쇠로 자란다(레벨 닫기 정리는 ST).
//
// 수명: PrefabLevelPlacements보다 먼저 없앤다. sync 몫 실행 중에 없애지 않는다(ClearSync Fatal).
class ROCKS_PREFABEDITOR_API PrefabPlacementSync {
public:
    // placements에 sync 몫을 둔다. 오류: sync 몫 실행 중 Busy, 이미 다른 몫이 있음 AlreadyExists
    // (PrefabLevelPlacements::SetSync), 할당 실패. 실패하면 placements의 몫은 그대로다.
    static Result<UniquePtr<PrefabPlacementSync>>
    Create(Allocator& allocator, PrefabLevelPlacements& placements,
           const PrefabPlacementInputs& inputs = {}) noexcept;

    // placements에 걸린 PrefabPlacementSync다. 걸린 것이 없거나 다른 몫이면 null이다.
    static PrefabPlacementSync* Find(const PrefabLevelPlacements& placements) noexcept;

    // UniquePtr::TryMake가 쓴다(Create로 만든다).
    PrefabPlacementSync(Allocator& allocator, PrefabLevelPlacements& placements,
                        const PrefabPlacementInputs& inputs) noexcept;
    ~PrefabPlacementSync();
    PrefabPlacementSync(const PrefabPlacementSync&) = delete;
    PrefabPlacementSync& operator=(const PrefabPlacementSync&) = delete;

    // node의 기본 NodeGuid다(없으면 발급해 기억한다). 오류: null node InvalidArgument, 발급·할당
    // 실패.
    Result<Guid> NodeGuid(ObjectHandle node) noexcept;

    // 기본 대응표 콜백이다(이 객체를 가리킨다).
    PrefabNodeGuids Guids() noexcept;

    // 인스턴스 하나를 기록할 수집 입력을 채운다(sync 몫과 DuplicatePrefabPlacement가 함께 쓴다 —
    // 복사본 = 저장 기록): input.guids = Guids() 뒤 편집 세션 fill(있으면)을 부른다. record는
    // instance의 추적 항목이다. 오류: fill의 오류.
    Result<void> FillCaptureInput(PrefabInstanceId instance, const PrefabInstanceRecord& record,
                                  PrefabPlacementCaptureInput& input) noexcept;

    // sync 몫을 둔 배치 서비스다.
    PrefabLevelPlacements& Placements() const noexcept {
        return *placements_;
    }

    // sync 몫 한 번이다(World 배치 sync hook이 부르는 것과 같다 — 저장 없이 기록을 미리 보거나
    // Tryout 복제 전에 쓴다): level의 추적 인스턴스마다 기록한 PrefabPlacement 원소와 보관 원소를
    // instanceGuid 순으로 out 끝에 더한다. 하나라도 실패하면 그 오류이고 out은 그대로다.
    // purpose(Save 레벨 에셋 기록·Tryout 복제)와 무관하게 같은 기록이다 — 추가
    // 중첩(NestedInstance)도 그대로 쓴다(레벨 배치의 P6-D8 해제 —
    // Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B9 1). 기록의 layerRevisions는 비운다(레벨
    // 쿠커가 채운다 — B9 4). 오류: CollectInstances·fill· CapturePrefabPlacement의 오류, 할당
    // 실패(보관하지 못한 원소는 World가 Save sync를 먼저 거부한다 — Prefab 16.6a절).
    //
    // 사용 예:
    //   Array<InstancedStruct<>> preview(allocator);
    //   if (auto made = sync->Collect(level, LevelPlacementSyncPurpose::Save, preview); !made) {
    //       return made;
    //   }
    Result<void> Collect(ObjectHandle level, LevelPlacementSyncPurpose purpose,
                         Array<InstancedStruct<>>& out) noexcept;

private:
    // 인스턴스 하나를 기록하고 만난 것을 found 끝에 더한다.
    Result<void> CaptureOne(PrefabInstanceId id, PrefabPlacement& out,
                            Array<PrefabPlacementIssue>& found) noexcept;
    static Result<void> OnSync(PrefabLevelPlacements& placements, ObjectHandle level,
                               LevelPlacementSyncPurpose purpose, Array<InstancedStruct<>>& out,
                               void* user) noexcept;
    static Result<Guid> Lookup(ObjectHandle node, void* user) noexcept;

    Allocator& allocator_;
    PrefabLevelPlacements* placements_ = nullptr;
    PrefabPlacementInputs inputs_;
    HashMap<ObjectHandle, Guid> guids_;
    // SetSync가 성공했는지다(소멸은 자기 몫만 지운다).
    bool set_ = false;
};

// 편집기 인스턴스 복사다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.9절 PF5g2 — 복사·붙여넣기·
// Alt 끌기): 추적 인스턴스 source를 저장 길의 sync와 같은 입력(FillCaptureInput — 기본 guids 뒤
// 편집 세션 fill: 세션이 더한 최상위 Actor·명시 override·세션 guids)으로 CapturePrefabPlacement한
// 뒤 instanceGuid·transform만 바꿔 source와 같은 Level에 SpawnPrefabPlacement한다(복사본은 source를
// 지금 저장할 때의 기록과 같다). 복사본은 새 추적
// 열쇠와 파생 Entity ID(DerivePrefabEntityId(instanceGuid, 노드 Entity) — 복사본은 파생 틀을
// 비운다, Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.2절 O4)를 갖고 override(NodeGuid 공간
// — 추가 노드 포함)를 그대로 옮긴다. 다른 Level로는 복사하지 않는다(override의 레벨 Actor 값은 그
// Level 값이다 — 다른 Level 복사는 Entity 값 다시 매기기와 함께 ST). 복사본을 가리키는 referrer는
// 없다. 복사본의 명시 override 표지와 인스턴스 단위 undo는 편집 세션 몫(ST)이다. 새 Guid는 호출자가
// 준다(붙여넣기는 무작위 — TryNewGuid). transform은 World 좌표다(옮긴 Level이면 레벨 좌표로 바꿔
// 기록하고 다시 곱해 펼친다 — 16.42절 T4). 사본은 source가 지금 쓰는 원형으로 펼친다. prefab이
// 그 뒤 바뀌었어도 source와 같은 모양이고, 전파(RebasePrefabWorldInstances)가 둘을 함께 바꾼다.
//
// 사용 예(편집기 복제 명령):
//   auto guid = TryNewGuid();
//   auto copy = DuplicatePrefabPlacement(*sync, selected, guid.Value(), moved);
//
// 오류: 빈 instanceGuid InvalidArgument(Error 로그), fill의 오류, CapturePrefabPlacement의
// 오류(추적 하지 않은 id Unsupported·낡은 id StaleHandle·부착 인스턴스 InvalidArgument 등),
// SpawnPrefabPlacement의 오류(같은 열쇠의 추적 인스턴스 AlreadyExists 등). 실패하면 World는
// 그대로고 issues는 들어올 때 크기로 되돌린다. 성공하면 issues 끝에 Capture 진단(원본에서
// 복사본으로 옮기지 못한 것) 뒤 Spawn 진단이 붙는다. failure는 마지막에 실패한 단계의
// 것이다(단계마다 비우고 채운다).
ROCKS_PREFABEDITOR_API Result<PrefabInstanceId>
DuplicatePrefabPlacement(PrefabPlacementSync& sync, PrefabInstanceId source, Guid instanceGuid,
                         const Transform& transform, Array<PrefabOverrideIssue>* issues = nullptr,
                         AssetDiagnostic* failure = nullptr) noexcept;

} // namespace rocks
