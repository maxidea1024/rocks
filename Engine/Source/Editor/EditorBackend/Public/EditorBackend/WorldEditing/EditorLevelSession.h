#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <EditorBackend/WorldEditing/PlacedPrefabIssue.h>
#include <EditorBackend/AssetEditing/AssetPackageCloser.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/WorldEditing/EditorLevelSessionListener.h>
#include <EditorBackend/WorldEditing/EditorWorldSource.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <World/World.h>
#include <World/WorldSubsystemCatalog.h>

// 편집 레벨 세션이다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md STD60·STD61, UE UEditorEngine
// 편집 World·FEditorFileUtils::LoadMap·SaveCurrentLevel). 열린 레벨 하나를 편집 World(WorldKind::
// Editor)에 편입하고 그 World 문서(TrackLevels = 에셋 세션 집합)를 자기 문서 테이블에 등록해 편집
// 명령(EditCommands·WorldCommands)과 함께 화면에 빌려 준다. 다른 레벨을 열면 앞 것을 닫는다.
// 저장은 에셋 세션 쓰기 구간 안에서 한다. 에셋 세션이 열린 패키지를 지우기 전에 부르는 closer를
// 겸한다(셸이 SetPackageCloser로 건다). 창 없는 객체라 EditorTests가 시험한다. 게임 스레드
// 전용이다.
//
// 사용 예:
//   EditorLevelSessionConfig config;
//   config.assets = &assetSession;              // 열린 에셋 세션
//   config.types = &typeSession.Types();        // World·LevelAssets 타입이 등록된 Registry
//   EditorLevelSession levels(allocator, config);
//   assetSession.SetPackageCloser(&levels);
//   AssetDiagnostic failure;
//   if (auto opened = levels.Open(levelId, &failure); !opened) { /* failure.code */ }
//   CommandHeader header;
//   header.document = levels.Document()->Id();
//   header.expectedRevision = levels.Document()->Revision();
//   (void)levels.StructureCommands().SpawnActor(header, lampType);
//   (void)levels.Save(&failure);
//
// 수명: 설정의 에셋 세션·Registry는 이 세션보다 오래 산다. Document()·GetWorld()·Level()이 주는
// 것은 다음 Open·Close(세대가 오름)까지 유효하다. 소멸자는 열린 레벨을 버리고 닫는다(dirty면
// Warning — 물음은 셸이 미리 한다).
namespace rocks::editor {

class AutosaveService;
class EditorAssetSession;
class EditorWorldServices;
class PrefabEditService;

// 편집 World의 문맥 id("EDLEVEL" 마커)와 진단 이름이다.
inline constexpr ContextId EditorLevelWorldContext{0x45444C4556454C00ull, 1};
inline constexpr StringView EditorLevelWorldName = "EditorLevel";

// 편집 World 끝 hook이다(Docs/Design/RocksStrata 40.10절 5 — Engine OnWorldDestroyed·UE
// FWorldDelegates::OnPreWorldFinishDestroy 자리). 세션이 편집 World를 놓는 모든 길(닫기·다른 레벨
// 열기 앞의 닫기·세션 소멸·열기 실패 정리)에서 World Shutdown이 성공한 뒤, 소멸 전에 World마다
// 한 번 부른다. 바깥 subsystem(예: Sparks 편집 ScriptSession)이 그 World에 묶은 것을 여기서 푼다.
// world는 정리를 마쳤지만(WorldState::Destroyed) 저장소는 살아 있다 — 포인터 비교와 묶음 해제에만
// 쓴다. hook 안에서 이 세션의 Open·Close·ClosePackage를 부르면 Fatal이다(세션 상태가 바뀌는
// 중이다 — Engine이 정리 hook 안의 DestroyWorld를 미루는 것과 같은 자리). context는 세션보다 오래
// 산다.
//
// 사용 예:
//   config.worldEnded = {[](void* context, World& world) noexcept {
//                            static_cast<EditScripts*>(context)->EndWorld(world);
//                        },
//                        &editScripts};
struct EditorWorldEndHook {
    void (*ended)(void* context, World& world) noexcept = nullptr;
    void* context = nullptr;
};

struct EditorLevelSessionConfig {
    // 필수 — 열린 에셋 세션(레벨 패키지 집합·쓰기 구간·색인)이다.
    EditorAssetSession* assets = nullptr;
    // 필수 — 편집 World의 타입 Registry다(에셋 세션과 같은 Registry — World·LevelAssets 등록).
    TypeRegistry* types = nullptr;
    // 편집 World 문맥이다(살아 있는 다른 World와 겹치지 않는다).
    ContextId worldContext = EditorLevelWorldContext;
    // 편집 World의 시간 단계다(기본값 — 편집 World 시계는 흐르지 않는다, viewport 전용 Tick은 뒤 —
    // Docs/Design/RocksStrata 37.7절 2).
    TimeStepPolicy timeStep{};
    // 선택 — 편집 World 객체 Registry의 이름 pool이다(에셋 세션과 같은 pool — 셸은 타입 세션
    // pool, Docs/Design/RocksStrata 40.5절 3). 없으면 pool 없는 Registry라 이름으로 찾는
    // subsystem(Navigation area 등)이 Warning 뒤 번호로만 쓴다. 이 세션보다 오래 산다.
    NamePool* names = nullptr;
    // 선택 — 편집 World의 태그 사전이다(Docs/Design/RocksStrata 40.12절 SN1b — 셸 사전 하나,
    // Tryout Engine과 같은 번호). Open마다 WorldDesc::tags로 넘긴다. 없으면 사전 없는 편집
    // World(World::Tags() nullptr — 태그 판정·스크립트 태그 리터럴을 쓸 수 없다). 이 세션보다 오래
    // 산다.
    const tags::TagDictionary* tags = nullptr;
    // 선택 — 모듈 World subsystem catalog다(호스트 서비스, Docs/Design/RocksStrata 40장
    // STD219). 있으면 Open마다 형을 모아 편집 World에 넘긴다(각 형의 shouldCreate가 편집 World를
    // 고른다). 없으면 subsystem 없이 연다(시험 셸·도구 — 세션마다 처음 한 번 Info). 이 세션보다
    // 오래 산다.
    const WorldSubsystemCatalog* subsystemCatalog = nullptr;
    // 선택 — 편집 World의 설정 문맥이다(STD221 — 셸 설정, WorldDesc::settings). 없으면 설정
    // 기본값이다. 이 세션보다 오래 살고 같은 게임 스레드가 소유한다.
    config::ConfigContext* settings = nullptr;
    // 선택 — 편집 World의 바깥 subsystem 조회 창이다(Docs/Design/RocksStrata 40.10절 — 셸 테이블
    // ShellOuterSubsystems가 Render 장면 연결·Sparks 편집 session을 담는다). Open마다
    // WorldDesc::outerSubsystems로 넘긴다. 비면 바깥 조회가 언제나 nullptr다. 창의 context와 그
    // 뒤 subsystem은 이 세션보다 오래 산다.
    OuterSubsystemLookup outerSubsystems{};
    // 선택 — 편집 World 끝 hook이다(EditorWorldEndHook). 비면 부르지 않는다.
    EditorWorldEndHook worldEnded{};
    // 선택 — 편집 World 서비스 목록이다(Docs/Design/RocksStrata 40.16절 4 — 셸
    // EditorShell::WorldServices). Open이 문서 등록 뒤 StartWorld(실패하면 Open 실패 — 정리)를,
    // 닫기·ClosePackage·세션 소멸·다른 레벨 열기 앞의 닫기가 정리 맨 앞에서 EndWorld를 부른다(그
    // 뒤에 worldEnded). started 동안 세션은 열리는 중이다(LevelId·dirty·세대는 열기 전 값). 서비스
    // 콜백 안의 Open·Close·ClosePackage는 Fatal이다. 비면 서비스 없이 연다. 이 세션보다 오래 산다.
    EditorWorldServices* worldServices = nullptr;
    // 선택 — 편집 World의 작업 스레드다(WorldDesc::gcScheduler — GC 표식, navmesh 짓기, 지형 grass
    // 배치). 없으면 그 일을 모두 부른 스레드에서 한다(창 없는 명령). 이 세션보다 오래 산다.
    WorkerScheduler* scheduler = nullptr;
    // 선택 — 편집 World의 WorldSettings 클래스다(WorldDesc::worldSettingsType — 수리·편집
    // CreateLevel의 클래스, Docs/Design/WorldSettings 2.6절). types에 등록된 것이어야 한다. 비면
    // WorldSettings다.
    TypeId worldSettingsType{};
};

class ROCKS_EDITORBACKEND_API EditorLevelSession final : public AssetPackageCloser,
                                                         public EditorWorldSource {
public:
    EditorLevelSession(Allocator& allocator, const EditorLevelSessionConfig& config) noexcept;
    ~EditorLevelSession();

    EditorLevelSession(const EditorLevelSession&) = delete;
    EditorLevelSession& operator=(const EditorLevelSession&) = delete;

    // id 레벨 패키지를 연다: 열린 레벨이 같은 id면 아무것도 하지 않고 성공이다. 다른 레벨이 열려
    // 있으면 먼저 닫는다(dirty면 Busy — 물음은 셸 몫, Close(true) 뒤 다시 부른다). catalog 형
    // 모으기 → 편집 World 만들기(설정의 settings — 생략한 형은 Info 한 줄) → OpenLevel(편입 —
    // 읽기 전용이면 IsReadOnly) → WorldDocument + TrackLevels + Start →
    // 문서 테이블 등록 → World 서비스 시작(설정의 worldServices) → 세대 오름 → 관찰자 순이다.
    // 실패하면 만든 것을 거꾸로 정리하고 이 호출이 연 패키지를 닫는다(열린 레벨 없음 — 세대·관찰자
    // 그대로). 오류(진단은 failure): 설정에 에셋 세션·Registry가 없거나 에셋 세션이 열리지 않음
    // NotReady, 앞 레벨 닫기의 오류(Busy 등), World Initialize· OpenLevel(없는 id NotFound, 레벨
    // 아님 TypeMismatch 등)·문서 시작·등록·World 서비스 시작의 오류, 할당 실패.
    Result<void> Open(AssetId id, AssetDiagnostic* failure = nullptr) noexcept;

    // 열린 레벨을 닫는다(열리지 않았으면 성공): dirty인데 discard가 거짓이면 Busy. 문서 끌기 취소 →
    // 문서 테이블 해제 → 문서 → World → 집합에서 레벨 패키지 닫기(저장하지 않은 편집은 버린다 —
    // 닫기 실패는 Warning이고 패키지는 열린 채 남는다) → 세대 오름 → 관찰자 순이다.
    Result<void> Close(bool discard = false) noexcept;

    // 놓은 prefab 인스턴스를 마지막으로 기록할 때(저장이나 Tryout의 복제) 만난 것이다. 비어 있으면
    // 문제가 없었다. 다음 기록이나 닫기까지 산다. 인스턴스가 밖의 객체를 가리켜 저장이 실패했으면
    // 그 참조를 가진 객체마다 하나다.
    //
    // 사용 예:
    //   if (!levels.Save()) {
    //       for (const PlacedPrefabIssue& issue : levels.PlacedPrefabIssues()) { ... }
    //   }
    Span<const PlacedPrefabIssue> PlacedPrefabIssues() const noexcept;

    // 열린 레벨을 저장한다(에셋 세션 쓰기 구간 → WorldDocument::SaveLevel). 오류(진단은 failure):
    // 열린 레벨 없음 NotReady, 쓰기 구간의 오류(다른 프로세스 잠금 Busy), SaveLevel의 오류.
    Result<LevelSaveResult> Save(AssetDiagnostic* failure = nullptr) noexcept;

    // 스크립트를 다시 올려 객체를 새로 만든 뒤 놓인 prefab의 원형을 지금 클래스에
    // 맞춘다(Docs/Design/ Prefab/39-VanishedSubobjects.ko.md 16.46.6절). 클래스가 지운 부분을
    // 원형에서 뺀다. 열린 레벨이 없거나 바뀐 것이 없으면 아무것도 하지 않는다. 저장 여부(dirty)는
    // 바꾸지 않는다.
    //
    // 프로그램을 적용하고 세대를 바꾼 뒤에 부른다(PrefabWorld::RefreshVanishedInstances와 같다).
    //
    // 사용 예(셸):
    //   (void)session.ApplyPendingReload();
    //   ...
    //   host->Collect();
    //   level->FinishScriptReload();
    void FinishScriptReload() noexcept;

    bool IsOpen() const noexcept override {
        return document_ != nullptr;
    }

    // 열린 레벨 패키지 id다(없으면 null).
    AssetId LevelId() const noexcept {
        return levelId_;
    }

    // 열린 레벨의 논리 경로를 out에 쓴다(색인 항목 — 이동·이름 바꾸기를 따라간다, 저장하지 않은 새
    // 패키지는 집합의 경로). 열린 레벨이 없거나 찾을 수 없으면 거짓(out은 빈다).
    bool LevelPath(String& out) const noexcept;

    // 레벨 패키지가 dirty인지다(열린 레벨이 없으면 거짓).
    bool IsDirty() const noexcept;

    // 레벨 패키지가 읽기 전용인지다(새 스키마·건너뛴 객체 등 — LevelOpenResult::readOnly, 저장이
    // 거부된다).
    bool IsReadOnly() const noexcept;

    // 이 세션의 마지막 저장이 navigation 데이터를 레벨보다 낡은 것으로 적었는지다(Docs/Design/
    // Navigation 15.6절). 레벨을 열거나 닫거나 NoteNavigationRebuilt를 부르면 거짓이다.
    bool IsNavigationSavedOutdated() const noexcept {
        return navigationSavedOutdated_;
    }

    // 이 세션이 레벨과 맞는 navmesh를 저장한 횟수다. 새로 지은 navmesh가 그사이 저장되었는지 볼 때
    // 앞에 읽은 값과 견준다. 줄지 않고, 레벨을 바꿔도 이어진다.
    uint64 NavigationCurrentSaves() const noexcept {
        return navigationCurrentSaves_;
    }

    // 저장본과 다른 navmesh를 새로 지었다고 적는다. 레벨이 dirty가 되고, 실행 취소로 저장한 때까지
    // 돌아가도 풀리지 않는다. 열린 레벨이 없거나 읽기 전용이면 아무것도 하지 않고 참이다. 편집
    // 기록이 바쁘면(끌기 중 등) 아무것도 하지 않고 거짓이니 다음 프레임에 다시 부른다.
    //
    // 예:
    //   if (session.IsNavigationSavedOutdated() && !status.IsOutdated()) {
    //       (void)session.NoteNavigationRebuilt();
    //   }
    bool NoteNavigationRebuilt() noexcept;

    // 마지막으로 연 결과다(건너뛴 객체·실패한 Actor 수 — 화면 경고).
    const LevelOpenResult& OpenResult() const noexcept {
        return openResult_;
    }

    // 마지막으로 열 때 등록되지 않아 뺀 타입의 번호다(TypeId 정렬 — 어느 플러그인의 것인지
    // PluginTypeOwners로 찾는다, Docs/Design/BuildTargets 3.15절). 레벨을 닫으면 빈다.
    Span<const TypeId> SkippedTypes() const noexcept {
        return skippedTypes_.View();
    }

    // 열 때 뺀 객체를 버리고 저장할 수 있는지다(LevelOpenResult::canRemoveSkipped). 이미 버리기로
    // 했거나 그 뒤 쓰기 보호됐으면 거짓이다.
    bool CanRemoveSkippedObjects() const noexcept;

    // 열 때 등록되지 않은 타입이라 뺀 객체를 버리기로 한다(Docs/Design/BuildTargets 3.15절 BD65).
    // 레벨의 읽기 전용을 풀고 dirty로 둔다. 파일은 다음 Save까지 그대로다. 되돌리기 기록에 들지
    // 않으므로 부르는 쪽이 먼저 사용자에게 묻는다. 그만두는 길은 저장하지 않고 닫는 것이다.
    // 성공하면 관찰자의 OnLevelReadOnlyChanged를 부른다. 오류: 열린 레벨이 없음 NotReady, 버릴 수
    // 없음 InvalidArgument, 열린 Transaction이 있음 Busy.
    //
    // 사용 예:
    //   if (levels.CanRemoveSkippedObjects() && userAccepted) {
    //       (void)levels.RemoveSkippedObjects();
    //   }
    Result<void> RemoveSkippedObjects() noexcept;

    // 편집 World의 타입 Registry다(설정의 types — 에셋 세션과 같은 Registry, 게임 모듈 타입 포함).
    // 설정에 없었으면 null이다. 이 세션보다 오래 산다.
    TypeRegistry* Types() const noexcept override {
        return config_.types;
    }

    // 편집 World·편입한 Level·World 문서다(열린 레벨이 없으면 null).
    World* GetWorld() const noexcept override {
        return world_.Get();
    }

    ObjectHandle Level() const noexcept override {
        return openResult_.level;
    }

    WorldDocument* Document() const noexcept override {
        return document_.Get();
    }

    // 문서 테이블과 명령이다(열린 레벨이 없으면 명령은 문서를 찾지 못해 거부한다).
    EditDocuments& Documents() noexcept {
        return documents_;
    }

    EditCommands& Commands() noexcept override {
        return commands_;
    }

    WorldCommands& StructureCommands() noexcept override {
        return structure_;
    }

    // 열기·닫기마다 오르는 세대다(화면이 레벨을 다시 잡는 기준).
    uint64 Generation() const noexcept override {
        return generation_;
    }

    // 편집 World의 프레임 갱신이다(Docs/Design/RocksStrata 37.14절 4b STD232·37.18절 STD278 —
    // 시계를 realDeltaSeconds(앞 프레임과의 실제 시간 차, 초)만큼 진행하고 미룬 편집 효과·시스템
    // 상태 다시 보내기, World::UpdateEditorFrame). 셸이 장면을 그리기 직전 프레임마다 부른다. 열린
    // 레벨이 없으면 아무것도 하지 않는다. 실패는 같은 오류가 이어지면 처음 한 번만 Error로 남긴다
    // (다음 프레임이 다시 해 본다).
    void UpdateWorldFrame(double realDeltaSeconds) noexcept;

    // UpdateWorldFrame이 할 일이 남았는지다(셸 유휴 대기 판정 — 열린 레벨이 없으면 거짓).
    bool HasPendingWorldFrame() const noexcept;

    // prefab을 저장한 쪽이 저장에 성공한 뒤 부른다. 다음 UpdateWorldFrame이 열린 레벨의 인스턴스
    // 가운데 원형이 바뀐 것을 새 원형에 맞춘다(Docs/Design/Prefab/40-Pf10cPropagation.ko.md).
    // 인스턴스에서 고친 값은 남고, undo 기록과 선택은 새 객체로 이어지며, 레벨은 저장할 것이 있는
    // 상태가 된다. 열린 Transaction이나 끌기가 있으면 끝날 때까지 기다린다. 저장하지 않은 편집이
    // 있는 prefab을 쓰는 인스턴스는 그 prefab을 저장하거나 되돌린 뒤에 맞춘다. 열린 레벨이 없으면
    // 아무것도 하지 않는다. 읽기 전용 레벨의 인스턴스는 맞추지 않는다.
    //
    // 사용 예:
    //   if (SavePrefab(...)) {
    //       levels.QueuePrefabRebase();
    //   }
    void QueuePrefabRebase() noexcept;

    // 참인 동안 위의 맞추기를 미룬다. Tryout이 도는 동안 셸이 프레임마다 알린다. 열린 레벨이
    // 없으면 아무것도 하지 않는다.
    void SetPrefabRebasePaused(bool paused) noexcept;

    // 마지막 맞추기에서 실패한 인스턴스다. 없으면 빈다. 다음 UpdateWorldFrame까지 쓴다.
    Span<const PlacedPrefabIssue> PrefabRebaseIssues() const noexcept;

    // 자동 저장 서비스를 건다(null이면 뗀다 — Docs/Design/RocksStrata 32장 개정 2). 열린 레벨
    // 문서가 있으면 그 참여자(WorldDocument::Autosave)를 바로 옮겨 걸고, 그 뒤로는 문서를
    // 시작·등록한 뒤 걸고 문서를 부수기 전에 뗀다. 레벨 저장 성공 뒤와 패키지를 닫은 뒤(Close·
    // ClosePackage) ForgetPackage를 부른다(서비스가 시작 전·Shutdown 뒤면 부르지 않는다 — 오류는
    // Warning). 오류: 참여자 걸기의 오류(할당 실패 — 서비스는 걸리지 않은 채다).
    //
    // 사용 예:
    //   AutosaveService autosave(allocator, set, files, layout, settings);
    //   (void)autosave.Start(DateTime::UtcNow());
    //   (void)levels.SetAutosave(&autosave);
    //   ... 셸 실행 ...
    //   (void)levels.SetAutosave(nullptr);   // 서비스를 부수기 전에
    //
    // 수명: 서비스는 SetAutosave(nullptr) 또는 이 세션 소멸까지 산다.
    Result<void> SetAutosave(AutosaveService* autosave) noexcept;

    AutosaveService* Autosave() const noexcept {
        return autosave_;
    }

    // 레벨 관찰자를 더한다(이미 있으면 InvalidArgument, 할당 실패 OutOfMemory). RemoveListener까지
    // 산다. 어느 World든 보여 주는 패널은 EditorWorldSourceListener로 듣는다. 둘 다 알릴 때는 레벨
    // 관찰자가 먼저다.
    using EditorWorldSource::AddListener;
    using EditorWorldSource::RemoveListener;
    Result<void> AddListener(EditorLevelSessionListener& listener) noexcept;
    void RemoveListener(EditorLevelSessionListener& listener) noexcept;

    // AssetPackageCloser(STD61): id가 열린 레벨이면 dirty·discard 거짓은 Busy, 아니면 레벨을
    // 닫는다(Close). 다른 id는 집합 상태로 닫는다(dirty·discard 거짓 Busy, 그 밖은 집합 Close의
    // 오류). 성공하면 id는 집합에 없다.
    Result<void> ClosePackage(AssetId id, bool discard) noexcept override;

private:
    // 편집 World가 레벨의 prefab 배치를 packages의 prefab으로 펼치게 한다(Docs/Design/Prefab
    // 16.45.16절). 레벨을 넣기 전에 부른다.
    Result<void> SupplyPrefabs(EditorPackageSet& packages) noexcept;
    // 펼친 인스턴스를 저장과 잇는다. 문서가 시작한 뒤에 부른다. PrefabSubsystem이 없는 세션이면
    // 아무것도 하지 않는다.
    Result<void> StartPrefabEditing() noexcept;
    // 열린 레벨을 정리한다(World 서비스 끝·문서 끌기 취소·문서 테이블 해제·문서·World, 그다음
    // 집합에서 레벨 패키지 닫기). 반환은 패키지 닫기 결과다(실패해도 나머지는 정리됐다 — 패키지만
    // 열린 채 남는다).
    Result<void> Teardown() noexcept;
    // 편집 World를 Shutdown하고 끝 hook을 부른 뒤 소멸한다(World가 없으면 아무것도 하지 않는다).
    // Shutdown이 실패하면(외부 Borrow·RootRef·생성 허가·hook 안 호출, GC 오류) 원인과 함께
    // Fatal이다 — 세션은 World를 미뤄 다시 놓을 표가 없다(Engine CreateWorld 실패 정리와 같다).
    void ReleaseWorld() noexcept;
    // 끝 hook·World 서비스 콜백 안에서 세션 상태를 바꾸는 호출(call)이면 Fatal이다
    // (EditorWorldEndHook·EditorWorldService 계약).
    void CheckNotInWorldEndHook(StringView call) const noexcept;
    // 닫았거나 저장한 패키지의 자동 저장 항목을 지운다(서비스가 없거나 멈췄으면 아무것도 않는다 —
    // 오류는 Warning).
    void ForgetAutosaved(AssetId id) noexcept;
    void Notify() noexcept;

    Allocator& allocator_;
    EditorLevelSessionConfig config_;
    EditDocuments documents_;
    // 문서 테이블보다 먼저 부순다(멤버 역순).
    EditCommands commands_;
    WorldCommands structure_;
    // 편집 World에 넘길 subsystem 형이다(catalog에서 Open마다 다시 모은다 — World는 Initialize
    // 동안만 읽는다. 멤버로 두는 것은 Open마다 할당을 재사용하려는 것이다).
    Array<WorldSubsystemType> subsystemTypes_;
    UniquePtr<World> world_;
    // 기록부의 단계가 가리키므로 문서보다 나중에, World보다 먼저 부순다.
    UniquePtr<PrefabEditService> prefabEdits_;
    UniquePtr<WorldDocument> document_;
    AssetId levelId_{};
    LevelOpenResult openResult_{};
    Array<TypeId> skippedTypes_;
    Array<EditorLevelSessionListener*> listeners_;
    AutosaveService* autosave_ = nullptr;
    uint64 generation_ = 0;
    // 마지막 저장이 navigation 데이터를 낡은 것으로 적었다(열 때와 닫을 때 지운다).
    bool navigationSavedOutdated_ = false;
    uint64 navigationCurrentSaves_ = 0;
    // catalog 없음 Info를 이미 남겼는지다(세션마다 한 번).
    bool catalogMissingReported_ = false;
    // 끝 hook을 부르는 중인지다(CheckNotInWorldEndHook).
    bool inWorldEndHook_ = false;
    // OnLevelClosing을 부르는 중인지다(CheckNotInWorldEndHook).
    bool closing_ = false;
    // 마지막 프레임 끝 갱신의 오류다(같은 오류가 이어지면 Error를 다시 남기지 않는다).
    ErrorCode lastWorldFrameError_ = ErrorCode::None;
};

} // namespace rocks::editor
