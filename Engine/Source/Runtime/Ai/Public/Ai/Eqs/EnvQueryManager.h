#pragma once

#include <Ai/Eqs/Contexts/EnvQueryRuntimeContext.h>
#include <Ai/Eqs/EnvQueryInstance.h>
#include <Ai/Eqs/EnvQueryManagerConfig.h>
#include <Ai/Eqs/EnvQueryParamValue.h>
#include <Ai/Eqs/EnvQueryRequest.h>
#include <Ai/Eqs/EnvQueryTemplate.h>
#include <Ai/Eqs/EnvQueryTypes.h>
#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/TypeKey.h>
#include <Object/ObjectHandle.h>
#include <World/World.h>

namespace rocks {

struct ObjectAccessContext;
class EnvQueryRecord;
class EnvQueryRuntimeGenerator;
class EnvQueryScriptGeneratorRuntime;
class EnvQueryScriptInstance;
class ObjectRegistry;

// World 하나의 EQS 질의 관리자다(UE UEnvQueryManager — Docs/Design/AiRuntime 11.9절). 질의를 받아
// Tick마다 시간 한도 안에서 한 단계씩 돌리고 끝나면 완료 delegate를 부른다. 에셋별 template 캐시와
// context 실행 객체(형식마다 하나)를 가진다. Game·Tryout·Preview·Editor World에 생기고, Editor
// World에서도 프레임마다 돈다(16.1절).
//
// Ai 모듈이 World Subsystem 목록에 올린다. 모듈의 목록을 쓰지 않는 호스트는 직접 넣는다:
//   (void)config.worldSubsystems.TryPushBack(EnvQueryManager::Type());
//
// 사용 예:
//   auto* eqs = world.GetSubsystem<EnvQueryManager>();
//   auto query = eqs->AcquireTemplate(assets, access, queryAsset);   // 에셋 범위에서
//   EnvQueryRequest request(allocator, query.Value(), pawn);
//   const int32 id = eqs->RunQuery(request, EnvQueryRunMode::SingleResult, finished);
//
// AI를 끈 맵(WorldSettings::enableAiSystem)에서는 새 질의를 시작하지 않는다: 무효 id나 null을
// 돌려주고 Info를 World마다 한 번 남긴다. 이미 도는 질의와 중단은 그대로다.
//
// 스레드: World의 게임 스레드 전용이다. 완료 delegate는 Tick·AbortQuery·RemoveAllQueriesByQuerier·
// 정리 안에서 동기로 불리고, 그 안에서 RunQuery·AbortQuery를 다시 불러도 된다(11.9절 재진입).
class ROCKS_AI_API EnvQueryManager final : public WorldSubsystem {
public:
    explicit EnvQueryManager(Allocator& allocator) noexcept;
    ~EnvQueryManager() noexcept override;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "EnvQueryManager").
    static WorldSubsystemType Type() noexcept;

    // 설정(AiSettings, 없으면 AiEqsDefaults)을 읽는다.
    Result<void> Initialize(World& world) noexcept override;

    // 끝나지 않은 질의를 Failed로 하고 delegate를 부른 뒤 비운다(UE OnWorldCleanup).
    void Deinitialize(World& world) noexcept override;

    bool IsTickable() const noexcept override {
        return true;
    }

    // 편집기 도구가 RunQuery로 시작한 질의도 끝난다(UE IsTickableInEditor).
    bool TickInEditor() const noexcept override {
        return true;
    }

    // World Tick이 Tick()을 부른다.
    void OnTick(World& world, const TickContext& context) noexcept override;

    // 질의를 시간 한도(maxAllowedTestingTime) 안에서 한 단계씩 돌리고 끝난 질의의 delegate를 부른
    // 뒤 끝난 질의를 목록에서 뺀다(UE Tick — 11.9절). 시험·도구는 직접 불러도 된다.
    void Tick() noexcept;

    // 질의를 시작하고 id를 돌려준다(UE RunQuery). template이 없으면 Warning 뒤 EnvQueryInvalidId다.
    int32 RunQuery(const EnvQueryRequest& request, EnvQueryRunMode mode,
                   EnvQueryFinishedDelegate finished) noexcept;

    // 만든 instance를 실행 목록에 넣는다. instance가 null이면 EnvQueryInvalidId다.
    int32 RunQuery(const SharedPtr<EnvQueryInstance>& instance,
                   EnvQueryFinishedDelegate finished) noexcept;

    // 시간 한도 없이 끝까지 돌린 결과다(UE RunInstantQuery — 시험·도구용). template이 없으면 null.
    SharedPtr<EnvQueryResult> RunInstantQuery(const EnvQueryRequest& request,
                                              EnvQueryRunMode mode) noexcept;
    void RunInstantQuery(const SharedPtr<EnvQueryInstance>& instance) noexcept;

    // 요청으로 instance를 만든다(UE PrepareQueryInstance — id·시작 시각·매개변수). template이
    // 없거나 할당에 실패하면 Warning 뒤 null이다.
    SharedPtr<EnvQueryInstance> PrepareQueryInstance(const EnvQueryRequest& request,
                                                     EnvQueryRunMode mode) noexcept;

    // 끝나지 않은 질의를 Aborted로 하고 delegate를 바로 부른다(목록에서는 다음 Tick에 뺀다 — UE
    // AbortQuery). 찾으면 참이다.
    bool AbortQuery(int32 queryId) noexcept;

    // 주인이 querier이거나 풀리지 않는 끝나지 않은 질의를 Aborted로 한다(UE
    // RemoveAllQueriesByQuerier). executeFinishDelegate면 delegate를 부른다.
    void RemoveAllQueriesByQuerier(ObjectHandle querier, bool executeFinishDelegate) noexcept;

    void SilentlyRemoveAllQueriesByQuerier(ObjectHandle querier) noexcept {
        RemoveAllQueriesByQuerier(querier, false);
    }

    // 질의 id의 instance다(외부 질의 먼저, 아니면 실행 목록). 없으면 null이다.
    EnvQueryInstance* FindQuery(int32 queryId) const noexcept;

    // 질의의 이름 있는 매개변수다(UE FindNamedParam — 없으면 0 float).
    EnvQueryParamValue FindNamedParam(int32 queryId, Name name) const noexcept;

    // manager 밖에서 도는 질의를 data provider가 찾게 등록한다(UE RegisterExternalQuery). 오류:
    // 할당 실패.
    Result<void> RegisterExternalQuery(const SharedPtr<EnvQueryInstance>& instance) noexcept;
    void UnregisterExternalQuery(const SharedPtr<EnvQueryInstance>& instance) noexcept;

    // 에셋 handle의 template이다(없으면 만들어 캐시한다 — 11.7절). 열쇠는 (에셋 Registry,
    // handle)이다. 에셋을 고치면 ClearTemplateCache로 비운다(편집기). 에셋 범위에서 부른다. 오류:
    // BuildEnvQueryTemplate 오류, 할당 실패. template·결과는 World 수명 안에서만 쥔다(담은
    // InstancedStruct가 에셋 TypeRegistry 등록을 쥔다). 에셋 Registry를 지우는 쪽은 먼저
    // ClearTemplateCache를 부른다(같은 주소의 새 Registry가 옛 template을 받지 않게 — 계약).
    Result<SharedPtr<const EnvQueryTemplate>> AcquireTemplate(ObjectRegistry& assets,
                                                              const ObjectAccessContext& access,
                                                              ObjectHandle query) noexcept;

    // manager 할당기다(World 수명 — 실행 중 요청·매개변수 사본을 여기에 만든다, 13.3절).
    Allocator& GetAllocator() const noexcept {
        return allocator_;
    }

    // 끝난 질의를 디버거에 남기는지다(CVar ai.eqs.recorded_queries가 0보다 크다 — 15.7.1절).
    bool RecordsQueries() const noexcept;

    // owner의 질의 기록을 새것부터 out에 붙인다(15.7.1절). 주인과 질의마다 마지막 하나다. 오류:
    // 할당 실패(out은 그대로다).
    Result<void> RecordsOf(ObjectHandle owner,
                           Array<SharedPtr<const EnvQueryRecord>>& out) const noexcept;

    // template 캐시와 질의 기록을 비운다(편집기가 에셋을 고칠 때). 스크립트 생성기 객체도 끝낸다 —
    // 다음 질의가 새로 만든다(14.15절).
    void ClearTemplateCache() noexcept;

    // context 형식의 실행 객체다(처음이면 전역 표의 공장으로 만든다 — UE PrepareLocalContext). 표에
    // 없으면 World 타입에서 EnvQueryScriptContext 파생 Sparks 클래스를 찾아 만든다(14.15절).
    // Item 표지는 대상이 아니다(질의가 먼저 거른다). 오류: 표에 없음 NotFound, 공장 오류, 정리 중
    // ShuttingDown.
    Result<const EnvQueryRuntimeContext*> LocalContext(const Guid& context) noexcept;

    // 설정을 바꾼다(UE Configure — Info 로그).
    void Configure(const EnvQueryManagerConfig& config) noexcept;

    const EnvQueryManagerConfig& Config() const noexcept {
        return config_;
    }

    // 시간 원천을 바꾼다(AID69 — 시험의 정한 시계). null이면 플랫폼 단조 시계다.
    void SetTimeSource(EnvQueryTimeSource source) noexcept;

    EnvQueryTimeSource TimeSource() const noexcept {
        return timeSource_;
    }

    // 시간 조각을 켜고 끈다(UE SetAllowTimeSlicing — 끄면 Tick이 남은 시간을 줄이지 않는다).
    void SetAllowTimeSlicing(bool allow) noexcept;

    // 실행 목록을 로그로 남긴다(UE PrintActiveQueryInfo).
    void PrintActiveQueryInfo() const noexcept;

    // 실행 목록의 질의 수다(끝났지만 아직 빼지 않은 것 포함 — 시험·진단).
    usize RunningQueryCount() const noexcept {
        return running_.Size();
    }

private:
    friend class EnvQueryScriptGeneratorRuntime;

    struct RunningQuery {
        SharedPtr<EnvQueryInstance> instance;
        EnvQueryFinishedDelegate finished;
    };

    struct CachedTemplate {
        const ObjectRegistry* assets = nullptr;
        ObjectHandle asset;
        SharedPtr<const EnvQueryTemplate> query;
    };

    struct LocalContextEntry {
        Guid type;
        UniquePtr<EnvQueryRuntimeContext> context;
    };

    // 스크립트 생성기 하나의 객체다. template이 사라지면 주소가 다시 쓰일 수 있어 owner로 가린다
    // (AID117).
    struct ScriptGeneratorEntry {
        WeakPtr<const EnvQueryTemplate> owner;
        const EnvQueryRuntimeGenerator* generator = nullptr;
        UniquePtr<EnvQueryScriptInstance> instance;
    };

    // template이 사라진 스크립트 생성기 객체를 없앤다.
    void RemoveExpiredScriptGenerators() noexcept;

    // query의 template이 가진 generator의 스크립트 객체다. 처음이면 만들고, 그때 template이 사라진
    // 객체를 끝낸다. 오류: 정리 중 ShuttingDown, 객체 만들기 오류, 할당 실패.
    Result<EnvQueryScriptInstance*>
    ScriptGenerator(const EnvQueryInstance& query,
                    const EnvQueryScriptGeneratorRuntime& generator) noexcept;

    void CheckQueryCount() noexcept;
    void LogQueryInfo(bool thresholdWarning) const noexcept;
    void FinishQuery(usize index, double& handlingSeconds) noexcept;
    // 끝난 질의의 기록을 가져와 남긴다. 같은 주인과 질의의 것은 새것으로 바꾼다.
    void StoreRecord(EnvQueryInstance& instance) noexcept;
    // 상한을 넘은 기록을 오래된 것부터 버린다.
    void TrimRecords() noexcept;
    // 새 기록이 들어온 뒤 한 번, 주인이 사라진 기록을 버린다. Tick이 부른다.
    void RemoveOrphanRecords() noexcept;

    Allocator& allocator_;
    World* world_ = nullptr;
    EnvQueryManagerConfig config_;
    EnvQueryTimeSource timeSource_ = nullptr;
    bool allowTimeSlicing_ = true;
    int32 nextQueryId_ = 0;
    int32 abortedSinceLastUpdate_ = 0;
    // Deinitialize가 켠다 — 그 뒤 RunQuery는 Error 뒤 무효 id다.
    bool shuttingDown_ = false;
    // AI를 끈 맵이라 질의를 거부한다고 알렸다.
    bool disabledLogged_ = false;
    double lastQueryCountWarningTime_ = -1.0;
    Array<RunningQuery> running_;
    Array<SharedPtr<EnvQueryInstance>> external_;
    Array<CachedTemplate> templates_;
    Array<LocalContextEntry> contexts_;
    Array<ScriptGeneratorEntry> scriptGenerators_;
    // 오래된 것부터다.
    Array<SharedPtr<const EnvQueryRecord>> records_;
    bool recordsChanged_ = false;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::EnvQueryManager, ROCKS_AI_API)
