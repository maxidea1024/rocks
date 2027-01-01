#pragma once

#include <AssetCooker/CookConfig.h>
#include <AssetCooker/CookRun.h>
#include <AssetRuntime/CookedManifest.h>
#include <Core/Build/EngineVersion.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringView.h>
#include <EditorAssetSource/EditorAssetSourceListener.h>
#include <Object/ObjectRegistry.h>
#include <Platform/File.h>
#include <Platform/Thread.h>
#include <TargetProfiles/TargetProfile.h>

// 에디터 패키지 소스이다(Docs/Design/AssetSystem 22장 SP-AS5, 22.4절 5). 셸이 하나 만들어
// AssetManager마다 준비자 client(CreateClient)를 내준다. 소스는 요청한 에디터 패키지를 그때 소스
// 쿠킹 루트 `<Saved>/EditorCooked/<호스트 id>`에 쿠킹하고, 세션 사이 재사용을 위해 기록 파일
// `EditorCookedManifest.rman`을 둔다.
//
// 사용 예(셸):
//   EditorAssetSourceConfig config;
//   config.types = &types;
//   config.names = &names;                 // 셸의 이름 pool(AssetManager pool과 같을 필요 없음)
//   config.files = &files;
//   config.layout = &layout;
//   config.index = &index;
//   config.lock = &databaseLock;
//   config.hooks = &hooks;
//   config.processors = &processors;
//   config.nuggets = &nuggets;
//   config.hostProfile = &host;
//   config.settings = &cookSettings;
//   config.engineContent = &engineContent;
//   config.deviceBackend = "D3D12";
//   config.deviceShaderFormats = formats;
//   config.registryContext = sourceContext;
//   config.engineConfigDirectory = engineConfig;
//   config.projectConfigDirectory = projectConfig;
//   EditorAssetSource source;
//   if (auto ready = source.Initialize(config); !ready) { ... }   // Busy: 다른 에디터가 루트를 씀
//   auto token = source.AddListener(listener);                    // 구독자는 client보다 먼저
//   auto client = source.CreateClient();                          // AssetManager마다 하나
//   ...
//   source.DestroyClient(*client.Value());                        // AssetManager가 끝난 뒤
//   source.RemoveListener(token.Value());
//
// 스레드: 공개 함수는 Initialize한 스레드에서만 부른다. Result를 돌려주는 함수는 다른 스레드면
// WrongThread, 그 밖(DestroyClient·접근자)은 platform::Fatal이다(Game 스레드). listener 호출
// 중에는 상태 변경 Result 함수(Tick·CreateClient·AddListener)가 WrongContext, DestroyClient·
// RemoveListener가 platform::Fatal이다(22.4.1 재진입 — 읽기 함수는 된다).
// 준비 방식(22.4.2): Thread면 소스가 준비 스레드 하나(`EditorPrepare`)를 두고 쿠킹을 그 스레드에
// 넘긴다(Tick은 쿠킹을 기다리지 않는다). Inline이면 Tick이 그 자리에서 쿠킹한다. 넘기기 결과는
// 같다.
// 수명: 설정이 가리키는 것은 모두 소스보다 오래 산다. client나 listener가 남았는데 소스를 파괴하면
// platform::Fatal이다.
namespace rocks {

class AssetDatabaseLock;
class AssetIndex;
class EditorSourceTypeUpdater;
class EditorAssetSourceClient;
class AssetTypeHookTable;
class CookProcessorTable;
class NamePool;
class NuggetCache;
class ProjectLayout;
class TypeRegistry;
class WorkerScheduler;

// 소스 쿠킹을 어디서 하는지다(22.4.2 1).
enum class EditorPrepareMode : uint8 {
    // 준비 스레드 하나가 쿠킹한다(셸). Tick은 일을 넘기고 돌아오며, 완료는 다음 Tick·Pump가
    // 거둔다. Pump(CookAndDeliver)는 완료를 기다린다.
    Thread,
    // Tick이 그 자리에서 쿠킹한다(결정적 순서가 필요한 시험·스레드를 만들 수 없는 도구).
    Inline
};

// 준비 스레드 시작 경계다(DedicatedLaneLauncher와 같은 꼴 — 시험이 시작 실패를 주입한다).
// thread.Start(entry, argument, options)와 같은 일을 하고 그 상태를 돌려준다.
using EditorPrepareLauncher = platform::ThreadStatus (*)(
    void* context, platform::Thread& thread, platform::Thread::Entry entry, void* argument,
    const platform::ThreadOptions& options) noexcept;

// 소스 설정이다(모두 빌림 — lock을 뺀 칸은 소스보다 오래 산다). Thread 방식이면 allocator·
// files·로그 sink·clock은 두 스레드의 동시 호출을 받아야 하고(SystemAllocator·
// PhysicalFileSystem은 받는다), hooks·processors(와 처리기 인스턴스)·scheduler·scratch는 소스만
// 쓰는 것이어야 한다(셸 집합·셸 쿠킹과 같이 쓰지 않는다 — 22.4.2 2). 소스 안에서는 processors의
// Find와 처리기의 ClassifyCookDependency를 준비 스레드(대상 계산)와 소스 소유 스레드(Begin의 준비
// 폐포)가 동시에 부른다(AssetSystem 10.2절 "IG1c1 개정" — 처리기는 가변 상태를 쓰지 않는다).
struct EditorAssetSourceConfig {
    TypeRegistry* types = nullptr;
    // 소스 패키지 집합의 Name 칸 pool이다(필수 — 셸의 이름 pool. 소스 집합의 Name은 쿠킹 때
    // 문자열로 쓰이므로 AssetManager 쪽 pool과 같을 필요가 없다).
    NamePool* names = nullptr;
    platform::FileSystem* files = nullptr;
    const ProjectLayout* layout = nullptr;
    // 셸 색인이다(갱신은 셸이 한다. 소스는 읽고, 파생 에셋의 가상 항목만
    // 바꾼다 — AssetSystem 24.7절).
    AssetIndex* index = nullptr;
    // Initialize 동안 쥔 에셋 DB 잠금이다(IsHeldFor(layout)이 아니면 InvalidArgument). Initialize
    // 동안만 빌리고 저장하지 않는다(호스트는 Initialize 뒤 바로 놓는다 — RocksStrata 39장 개정 4).
    const AssetDatabaseLock* lock = nullptr;
    // 일을 넘기기 직전에 types의 타입을 맞추는 쪽이다(null이면 타입이 바뀌지 않는다). 소스보다 오래
    // 산다(ScriptRuntime 54.6절 11b-D2).
    EditorSourceTypeUpdater* typeUpdater = nullptr;
    // 소스 패키지 집합의 타입 hook 테이블이다(소스는 저장하지 않지만 집합 규칙상 필수).
    const AssetTypeHookTable* hooks = nullptr;
    const CookProcessorTable* processors = nullptr;
    NuggetCache* nuggets = nullptr;
    // 처리기 안 병렬 실행이다(null 허용). 있으면 scratch(동시 Allocate·Deallocate가 안전한
    // allocator)가 필수다.
    WorkerScheduler* scheduler = nullptr;
    Allocator* scratch = nullptr;
    // 호스트 프로필(ReadHostTargetProfile)·쿠킹 설정·엔진 콘텐츠 설정이다. 소스는 앞의 둘을
    // MakeEditorSourceProfile로 바꾼 복사본으로 쿠킹한다.
    const TargetProfile* hostProfile = nullptr;
    const CookSettings* settings = nullptr;
    const EngineContentSettings* engineContent = nullptr;
    // 셸 렌더 장치의 backend 이름과 그 장치 형식 id다(EPS11).
    StringView deviceBackend{};
    Span<const StringView> deviceShaderFormats{};
    // 소스 패키지 집합의 Registry 문맥이다(빈 값이면 InvalidArgument). 셸 집합 문맥과 달라야 한다
    // — 소스는 셸 집합을 받지 않아 검사할 수 없다(셸 계약).
    ContextId registryContext{};
    // 설정 해시 문맥(엔진 `Engine/Config`·프로젝트 `<Project>/Config`)이다.
    StringView engineConfigDirectory{};
    StringView projectConfigDirectory{};
    // 매니페스트 헤더 cookedBy다(빈 값이면 지금 엔진 버전 — 시험은 고정 값).
    EngineVersion cookedBy{};
    usize maxOpenPackages = CookMaxOpenPackages;
    // 기록 파일 크기 상한이다(넘으면 깨진 기록 — 시험이 낮춘다).
    uint64 recordLimitBytes = CookedManifestMaxFileBytes;
    // Describe 시간의 시계다(ns, 단조). null이면 platform::MonotonicNanoseconds다(시험은 고정
    // 시계).
    uint64 (*clock)(void* context) noexcept = nullptr;
    void* clockContext = nullptr;
    // 소스가 소유하는 메모리의 allocator다(null이면 모듈 기본 allocator — 시험의 실패 주입용).
    Allocator* allocator = nullptr;
    // 준비 방식이다(기본 Thread — 셸. Inline은 결정적 순서가 필요한 시험·스레드를 만들 수 없는
    // 도구, 22.4.2 1).
    EditorPrepareMode prepareMode = EditorPrepareMode::Thread;
    // Thread 방식의 스레드 시작 경계다(null이면 platform::Thread::Start).
    EditorPrepareLauncher launch = nullptr;
    void* launchContext = nullptr;
};

// 소스 상태다(Describe — 도구·시험).
struct EditorAssetSourceStats {
    // 살아 있는 client·handle 수다.
    usize clients = 0;
    usize handles = 0;
    // 쥐고 있는 저장하지 않은 파생 에셋 레시피 수와 그 사용 수다(AssetSystem 24.7절).
    usize derivedRecipes = 0;
    usize derivedUses = 0;
    // 상태별 준비 기록 수다.
    usize pendingRecords = 0;
    usize cookedRecords = 0;
    usize failedRecords = 0;
    // 누계: 쿠킹 한 번을 돈 수(실패 포함)·쿠킹한 패키지 수·재사용한 패키지 수다.
    uint64 preparations = 0;
    uint64 cookedPackages = 0;
    uint64 reusedPackages = 0;
    // 마지막 준비: 그 기록의 뿌리(처음 Begin의 에셋 — 쿠킹 뿌리가 여럿이어도 대표 하나)·대상 수·
    // 쿠킹 수·재사용 수·걸린 ns(설정 시계)다.
    AssetId lastRoot{};
    usize lastTargets = 0;
    uint64 lastCooked = 0;
    uint64 lastReused = 0;
    uint64 lastNanoseconds = 0;
    // 누계: client 넘기기의 sink AddEntries 성공 수와 Draining 미룸 수(기록·Pump마다)다(AS5d3).
    uint64 deliveries = 0;
    uint64 deferredDeliveries = 0;
    // 지금 붙은 listener 수다(AS5e1).
    usize listeners = 0;
    // OnPrepared 호출에 걸린 ns다(설정 시계 — 마지막 준비와 누계). lastNanoseconds는 이 시간을
    // 뺀 쿠킹 시간이다.
    uint64 lastListenerNanoseconds = 0;
    uint64 listenerNanoseconds = 0;
    // 지금 준비 일이 있는지다(넘겼고 아직 거두지 않음 — 22.4.2 9). 그 기록은 Pending으로 센다.
    // Inline 방식에서는 OnPrepared 안에서만 참이다(넘기기·일·거두기가 한 호출 안이다).
    bool preparing = false;
    // 누계: 일 도중 마지막 handle이 놓여 결과를 버린 준비 수다(preparations에도 센다).
    uint64 cancelledPreparations = 0;
    // 누계: 색인 스냅숏 복사 수(Initialize 포함 — Thread만)와 마지막 복사에 걸린 ns(설정 시계)다.
    uint64 snapshotCopies = 0;
    uint64 lastSnapshotNanoseconds = 0;
    // 누계: Game 스레드가 끝나지 않은 준비 일을 기다린 횟수와 그 시간(ns, 설정 시계)이다(Thread만 —
    // CookAndDeliver·RemoveListener. 기다리기 시작할 때 이미 끝난 일과 파괴의 join은 세지 않는다).
    // 셸은 이 값으로 Game이 준비 스레드 때문에 멈춘 시간을 본다. 관찰용이다: gate 없는
    // CookAndDeliver가 기다리는지는 준비 스레드가 먼저 끝났는지에 달려 정확한 횟수를 약속하지
    // 않는다.
    uint64 preparationWaits = 0;
    uint64 preparationWaitNanoseconds = 0;
};

// 기록 파일 이름이다(소스 루트 바로 아래).
inline constexpr StringView EditorCookRecordFileName = "EditorCookedManifest.rman";

class ROCKS_EDITORASSETSOURCE_API EditorAssetSource final {
public:
    EditorAssetSource() noexcept;
    // 쿠킹 루트 잠금을 풀고 소스 패키지 집합을 파괴한다. Thread 방식이면 진행 중 일에 취소를
    // 요청하고 준비 스레드를 join한다(남은 결과는 거두지 않고 버린다). Initialize한 소스를 다른
    // 스레드에서 파괴하거나 client가 남았거나("EditorAssetSource destroyed while {Count} clients
    // remain") listener가 남았거나("EditorAssetSource destroyed while {Count} listeners remain")
    // DerivedAssetUse가 남았으면("EditorAssetSource destroyed while {Count} derived asset uses
    // remain") platform::Fatal이다.
    ~EditorAssetSource();
    EditorAssetSource(const EditorAssetSource&) = delete;
    EditorAssetSource& operator=(const EditorAssetSource&) = delete;

    // 소스를 연다(22.4절 5 "AS5d 세부" Initialize 순서): 인자 검사 → 소스 프로필·설정 → 소스 루트
    // 잠금(대기 0) → PrimaryAsset 판정기·클래스 기본값 테이블 → (Thread: 색인 스냅숏·준비 스레드
    // 시작) → 소스 패키지 집합·매니페스트 헤더(Thread면 준비 스레드가 만들고 Initialize가 기다린다)
    // → 기록 읽기·거르기 → 루트 정리(기록이 가리키지 않는 패키지 파일을 지운다).
    // - 기록이 깨졌으면 Warning, 헤더가 다르면 Info 로그 뒤 빈 기록으로 시작한다.
    // - 색인에 없는 id·같은 id 파일이 둘인 id·색인과 경로 키가 다른 기록 항목과 그것을
    // Hard·bundle로
    //   가리키는 항목은 뺀다.
    // 실패하면 잡은 것을 모두 놓고 초기화 전 상태다(다시 부를 수 있다).
    // 오류: 설정 null·빈 칸·registryContext 빈 값·scheduler만 있음·DB 잠금이 이 프로젝트 것이 아님,
    // 소스 프로필 오류(MakeEditorSourceProfile), 성공한 뒤 다시 부름은 InvalidArgument. 다른
    // 프로세스가 소스 루트를 쥐면 Busy(Error 로그). 기록 읽기·루트 정리 IO 오류, 해시·타입 오류,
    // 할당 실패는 그 오류다. 준비 스레드 시작 실패는 launcher의 InvalidArgument면 InvalidArgument,
    // 그 밖(OS 거부·Success인데 join할 수 없는 스레드)은 OutOfMemory다(Inline으로 바꾸지 않는다).
    Result<void> Initialize(const EditorAssetSourceConfig& config) noexcept;

    bool IsInitialized() const noexcept;

    // 준비·항목 변화 listener를 더한다(22.4.1 AS5e1). listener는 소스보다 오래 살거나
    // RemoveListener로 먼저 뗀다. 부르는 순서는 더한 순서다. 오류(순서대로): Initialize 전
    // InvalidArgument, 다른 스레드 WrongThread, listener 안 WrongContext, 성공한 CreateClient가
    // 한 번이라도 있었으면 InvalidArgument와 Error 로그("EditorAssetSource listeners must be added
    // before the first client" — 모든 client를 파괴한 뒤도), 같은 listener가 이미 있으면
    // AlreadyExists, 할당 실패.
    Result<EditorAssetSourceListenerToken>
    AddListener(EditorAssetSourceListener& listener) noexcept;

    // listener를 뗀다. 남은 client가 있으면 그 client들의 파괴 removed는 받지 않는다. Thread
    // 방식에서 떼는 listener가 진행 중인 준비 일의 호출 목록에 있으면 그 일의 끝을 기다려 거둔 뒤
    // 뗀다(22.4.2 5 — 떼고 나면 부르지 않는다). 그 거두기가 닫기 오류를 만나면 소스는 고장 상태이고
    // 그 오류는 다음 Tick·Pump가 돌려준다. 계약 위반은
    // platform::Fatal이다: Initialize 전, 다른 스레드, listener 안, 모르는 토큰(빈 값·범위 밖·지난
    // 세대).
    void RemoveListener(EditorAssetSourceListenerToken token) noexcept;

    // AssetManager 하나의 준비자 client를 만든다(소스가 소유 — DestroyClient로 놓는다). 오류:
    // Initialize 전 InvalidArgument, 다른 스레드 WrongThread, listener 안 WrongContext, 할당 실패.
    Result<EditorAssetSourceClient*> CreateClient() noexcept;

    // client를 파괴한다(그 client를 쓰는 AssetManager가 먼저 끝나야 한다). listener가 있고 그
    // client가 넘긴 항목이 있으면 그 전부를 removed로 OnEntriesChanged를 부른 뒤 놓는다(할당
    // 없음). 계약 위반은 platform::Fatal이다: 그 client의 handle이 남음("EditorAssetSourceClient
    // destroyed while {Count} prepare handles remain"), 이 소스의 client가 아님, 다른 스레드,
    // listener 안.
    void DestroyClient(EditorAssetSourceClient& client) noexcept;

    // Pending 준비 기록 하나를 쿠킹한다(없으면 무동작 — 셸이 프레임마다 부른다). 고르는 순서는 기록
    // 우선순위(붙은 handle의 최댓값)가 높은 것 → Begin 순번이 이른 것이다. 쿠킹은 그 기록에 붙은
    // handle들의 에셋을 뿌리로 소스 루트에 게시하고(재사용 포함) 기록 파일을 갱신한다.
    // - 기록 하나의 실패(지운 에셋·EditorOnly로 바뀐 에셋은 그 handle만, 쿠킹 오류 진단·IO·할당
    //   실패·색인 낡음은 기록 전체)는 그 handle·기록의 Failed이고 Tick 오류가 아니다(Status로
    //   본다).
    // - 기록 파일 쓰기 실패는 Warning 로그이고 준비는 계속된다.
    // - 기록이 Cooked가 되면 listener OnPrepared를 부른다(닫기 전 — 걸린 시간은 쿠킹 시간과 따로
    //   lastListenerNanoseconds에 센다).
    // - Thread 방식: 끝난 일이 있으면 먼저 거두고, 일이 아직 있으면 새 일을 넘기지 않고 돌아온다.
    //   고른 기록은 준비 스레드에 넘기고 기다리지 않는다(그동안 그 기록은 Pending — 완료는 다음
    //   Tick·Pump가 거둔다). 셸 색인이 바뀌었으면 넘기기 전에 소스 스냅숏을 복사한다(실패하면 그
    //   기록은 OutOfMemory로 Failed). OnPrepared는 준비 스레드에서 온다.
    // 오류: Initialize 전 InvalidArgument, 다른 스레드 WrongThread, listener 안 WrongContext, 쿠킹
    // 뒤 열린 패키지 닫기 실패(그 오류 — 소스는 고장 상태가 되어 이후 Tick·Begin이 같은 오류로
    // 실패하고 남은 Pending 기록은 Failed다. 복구는 소스 재생성이다).
    Result<void> Tick() noexcept;

    // asset의 쿠킹이 저장된 파일 대신 absolutePath를 읽게 한다(22.10절 — 저장하지 않은 편집본).
    // absolutePath는 EditorPackageSet::WriteCopy가 쓴 같은 id 사본이다. 이미 있으면 바꾼다. 다음에
    // 넘기는 준비부터 쓰고, 이미 상주한 에셋은 바꾸지 않는다(이어서 AssetManager::RefreshAssets를
    // 부른다). 쓸 때마다 새 파일 이름이어야 한다 — 준비 스레드가 옛 파일을 읽는 중일 수 있다.
    // 파일은 부른 쪽이 지운다(IsReadingEditedCopy가 거짓이 된 다음). 사본을 읽을 수 없으면 Error
    // 로그를 남기고 그 에셋을 쓰는 준비가 실패한다.
    //
    // 사용 예:
    //   if (auto copied = packages.WriteCopy(material, path); !copied) { return copied; }
    //   if (auto set = source.SetEditedCopy(material, path); !set) { return set; }
    //   const AssetId edited[] = {material};
    //   return manager.RefreshAssets(edited);
    //
    // 오류: Initialize 전·null id·빈 경로 InvalidArgument, 다른 스레드 WrongThread, listener 안
    // WrongContext, Inline 방식 Unsupported(색인 스냅숏이 없다), asset이 미리보기 사본
    // AlreadyExists, 할당 실패. 실패하면 앞의 상태다.
    Result<void> SetEditedCopy(AssetId asset, StringView absolutePath) noexcept;

    // 셸 색인에 없는 에셋 preview를 original의 사본으로 쿠킹하게 한다(22.10절 EPS19 — 편집기가 자기
    // 창에만 보일 모습). absolutePath는 EditorPackageSet::WriteAliasCopy(original, preview, ...)가
    // 쓴 파일이다. original에서 만든 다른 타입의 에셋이어도 된다(WriteDerivedCopy — 머티리얼
    // 함수를 보이는 머티리얼). 타입과 의존은 사본의 것이다.
    // 머티리얼의 용도(누가 쓰는가)는 original의 것이다. use는 사본을 어떻게 보이는가다(EPS20):
    // 보이는 스킨 메시가 쓰는 셰이더를 더하고, 노드 하나만 보이게 한다. 이미 있으면 바꾸고(같은
    // 파일이어도 된다), 파일 규칙은 SetEditedCopy와 같다. ClearEditedCopy(preview)로 거두면
    // preview의 남은 준비는 Cancelled로 끝나고 그 뒤의 준비는 NotFound다(EPS22).
    //
    // 사용 예:
    //   (void)packages.WriteAliasCopy(material, preview, path);
    //   (void)source.SetPreviewCopy(preview, material, path);
    //   component.SetMaterial(0, preview);   // 레벨은 material 그대로
    //
    // 오류: preview가 색인에 있거나 편집본으로 쓰임 AlreadyExists, original이 null이거나 preview와
    // 같음 InvalidArgument, original이 색인에 없음 NotFound, 나머지는 SetEditedCopy와 같다.
    Result<void> SetPreviewCopy(AssetId preview, AssetId original, StringView absolutePath,
                                const AssetCopyUse& use = {}) noexcept;

    // asset의 편집본이나 미리보기 사본을 거둔다(없으면 무동작). 오류는 SetEditedCopy와 같다(할당은
    // 하지 않는다).
    Result<void> ClearEditedCopy(AssetId asset) noexcept;

    // absolutePath가 지금 편집본이거나 넘긴 준비가 아직 읽을 수 있는 사본인지다. 거짓이면 그 파일을
    // 지워도 된다. Initialize 전·다른 스레드는 platform::Fatal이다.
    bool IsReadingEditedCopy(StringView absolutePath) const noexcept;

    // 소스 상태를 out에 채운다. 오류: Initialize 전 InvalidArgument, 다른 스레드 WrongThread.
    Result<void> Describe(EditorAssetSourceStats& out) const noexcept;

    // 아래 접근자는 Initialize 뒤에만 부른다(전이면 platform::Fatal — 계약 위반).
    // 소스 쿠킹 프로필·설정이다(MakeEditorSourceProfile 결과).
    const TargetProfile& Profile() const noexcept;
    const CookSettings& Settings() const noexcept;
    // 소스 매니페스트 헤더다(항목 없음 — MakeEditorSourceManifest 값, cookedBy는 설정 값).
    const CookedManifest& Header() const noexcept;
    // 소스 쿠킹 루트(`<Saved>/EditorCooked/<호스트 id>`)다.
    StringView CookedRoot() const noexcept;
    // 지금 기록이다(재사용 후보 — 진단·시험용, 항목만 뜻이 있다. 헤더는 Header). Thread 방식에서
    // 일이 있는 동안 부르면 platform::Fatal이다("EditorAssetSource record read while preparing" —
    // 준비 스레드가 쓴다). 돌려받은 참조는 다음 Tick·Pump(일을 넘길 수 있는 호출) 전까지만 쓴다.
    const CookedManifest& Record() const noexcept;

    // 구현 상태다(모듈 안 helper가 쓴다 — 바깥에서는 정의를 볼 수 없다).
    struct Impl;

private:
    // 서비스는 내준 준비자 목록에 소스 allocator를 쓴다.
    friend class EditorAssetSourceService;
    // 시험 전용(Tests/ — 준비 스레드 완료 대기, 22.4.2 9 AS5f3b)이다.
    friend class EditorAssetSourceTestAccess;

    UniquePtr<Impl> impl_;
};

} // namespace rocks
