#pragma once

#include <Base/Types.h>
#include <Core/CancelToken.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Platform/Process.h>
#include <Platform/Sync.h>
#include <ShaderCompiler/ShaderWorkerCompletions.h>
#include <ShaderCompiler/ShaderWorkerQueue.h>
#include <ShaderCompiler/ShaderWorkerWatch.h>
#include <ShaderCompilerCommon/ShaderWorkerProtocol.h>

// 워커 채널이다(Docs/Design/ShaderSystem 11.1절 SC4·SC7). 워커 하나를 전용 채널 스레드가
// 소유한다: P1 Process는 한 객체를 한 스레드만 다루고 다른 스레드에서 막힌 Read를 깨우는 취소가
// 없으므로, 그 Process의 시작·쓰기·읽기·종료를 모두 채널 스레드가 한다. 다른 스레드는 Run으로
// 묶음을 맡기고 결과를 기다린다. 채널 여럿이 큐 하나(ShaderWorkerQueue)를 함께 쓰면 먼저 끝난
// 채널이 남은 묶음을 가져간다.
//
// 묶음 하나: 요청 byte를 `input.<seq>.tmp`에 다 쓰고 no-replace 이동으로 `input.<seq>`에 둔 뒤 입력
// pipe에 `<seq>\n`을 쓴다. 출력 pipe에서 `done <seq>`를 받은 뒤에만 `output.<seq>`를 읽고 지운다
// (파일 존재 polling이 없다). `held <seq>`(시험 hook)는 hook에 묻고(풀기·끝내기), `child <pid>`는
// 결과에 모은다. 워커가 끝나면(EOF) 종료 종류·코드와 진단으로 그 묶음을 실패로 보고하고 다음
// 묶음에서 워커를 다시 띄운다.
//
// 죽은 워커(16.8절 SSD114): Compile job만 든 묶음이면 채널이 바로 다시 한다. 워커는 job을 시작할 때
// `start <seq> <index>`, 끝낼 때 `job <seq> <index>`를 쓰므로 시작했는데 끝나지 않은 job이 의심
// job이다. 그 job만 혼자 다시 하고, 또 죽으면 그 job만 실패(failures)다. 나머지는 따로 다시 한다.
// 의심 job이 없으면 묶음 전체를 한 번만 다시 한다. 워커가 뜻하고 끝낼 때는 `fail <code>`를 쓴다. 이
// 줄 없이 끝났으면 종료 코드가 무엇이든 충돌로 본다.
//
// 멈춘 워커(16.8절 SSD115): 채널은 기다리는 동안 워커의 CPU 시간을 보고(ShaderWorkerWatch),
// 멈췄으면 워커를 끝낸다. 하던 job은 다시 하지 않고 실패이며 나머지만 다시 한다. 오래 걸리는 job은
// 10분마다 로그에 이름을 남긴다. CPU 시간을 읽지 못하는 플랫폼에서는 판정하지 않는다.
//
// 취소(11.1절 SC4 묶음 취소, 진행 보고 PG5): ticket의 token이 꺼낼 때 취소면 워커를 띄우지 않고
// Cancelled다. 진행 중이면 출력 pipe를 ShaderWorkerCancelPollMilliseconds 시간 제한으로 읽고
// 사이사이 token을 보며, 취소면 워커(와 자손)를 강제 종료·회수하고 남은 입력·출력 파일을 지운 뒤
// Cancelled로 보고한다(다음 묶음은 새 워커). 취소될 수 없는 token이면 시간 제한 없이 읽는다.
//
// 워커는 `--work-dir <dir> --parent-pid <이 프로세스> --worker <n>`으로 낮은 우선순위로 띄운다.
// 표준 오류는 Null이다(읽지 않는 pipe가 차서 멈추는 교착을 막는다 — 워커 로그는 worker.log).
//
// 사용 예:
//   ShaderWorkerChannel channel(allocator);
//   ShaderWorkerLaunch launch;
//   launch.executable = workerPath;            // 호출하는 실행 파일 옆의 ShaderCompileWorker
//   launch.workDirectory = "<root>/Intermediate/ShaderWorkers/<pid>/0";
//   if (auto started = channel.Start(launch); !started) { ... }
//   ShaderWorkerBatchResult result(allocator);
//   channel.Run(requestBytes, result);         // result.outcome·response·exit·diagnostics
//   channel.Shutdown();                         // 입력 pipe를 닫고 워커 종료를 기다린다
namespace rocks::shader {

// 취소될 수 있는 묶음을 기다릴 때 출력 pipe 읽기 시간 제한이다(이 간격마다 token을 본다 — 진행 보고
// ChildControlPollMilliseconds와 같은 값).
inline constexpr uint32 ShaderWorkerCancelPollMilliseconds = 100;

// 멈춤을 보려고 워커의 CPU 시간을 읽는 간격이다.
inline constexpr uint32 ShaderWorkerWatchPollMilliseconds = 1'000;

// 멈춘 워커로 보는 시간의 기본값(2시간)이다. 가장 긴 셰이더는 몇 분이다.
inline constexpr uint32 DefaultShaderHungJobMilliseconds = 7'200'000;

struct ShaderWorkerLaunch {
    // 워커 실행 파일(UTF-8 절대 경로)이다.
    StringView executable;
    // 작업 디렉터리(없으면 만든다)다.
    StringView workDirectory;
    uint32 worker = 0;
    // 워커가 입력 파일을 지우지 않는다(디버그 — UE -KeepInput).
    bool keepInput = false;
    // 시험 hook job을 받는 워커다(SC7).
    bool testHooks = false;
    // job 하나가 CPU 시간을 이만큼 쓰거나, 이 시간 동안 CPU 시간이 늘지 않으면 멈춘 것으로 본다.
    // 0이면 판정하지 않는다.
    uint32 hungJobMilliseconds = DefaultShaderHungJobMilliseconds;
};

enum class ShaderWorkerBatchOutcome : uint8 {
    // 워커가 응답을 냈다(job별 상태는 response).
    Completed,
    // 워커가 응답 없이 끝났다(버전 불일치 코드·충돌·강제 종료 — exit·diagnostics).
    WorkerExited,
    // 채널 쪽 실패(작업 디렉터리·파일·pipe·손상된 출력 — diagnostics).
    ChannelFailed,
    // 채널이 닫혔다.
    ShutDown,
    // ticket token으로 취소됐다(워커를 띄우지 않았거나 강제 종료했다 — diagnostics).
    Cancelled
};

ROCKS_SHADERCOMPILER_API const char*
ShaderWorkerBatchOutcomeName(ShaderWorkerBatchOutcome outcome) noexcept;

// 혼자 다시 해도 워커가 죽은 job 하나다.
struct ShaderWorkerJobFailure {
    explicit ShaderWorkerJobFailure(Allocator& allocator) noexcept : diagnostics(allocator) {
    }

    // 요청 안의 번호다.
    uint32 job = 0;
    platform::ProcessExit exit;
    String diagnostics;
};

struct ShaderWorkerBatchResult {
    explicit ShaderWorkerBatchResult(Allocator& allocator) noexcept
        : response(allocator), diagnostics(allocator), children(allocator), failures(allocator),
          recovered(allocator) {
    }

    ShaderWorkerBatchOutcome outcome = ShaderWorkerBatchOutcome::ChannelFailed;
    ShaderWorkerResponse response;
    // WorkerExited의 종료다.
    platform::ProcessExit exit;
    // 영어 진단이다(WorkerExited는 ShaderWorkerExitDiagnostic).
    String diagnostics;
    // 이 묶음을 처리한 워커의 PID다.
    uint32 workerProcessId = 0;
    // 워커가 알린 자식 PID(`child <pid>`, 시험 hook)다.
    Array<uint32> children;
    // 받은 job 진행 줄(`job <seq> <index>`) 수다(잠정 완료 — 진행 보고 10.3절). 죽어서 버린 실행의
    // 줄은 progress.dropped로 빼고 세지 않는다.
    uint32 reportedJobs = 0;
    // outcome이 Completed여도 여기 든 job은 결과가 없다(응답의 그 자리는 ToolError다).
    Array<ShaderWorkerJobFailure> failures;
    // 묶음에서는 워커가 죽었지만 혼자 다시 해서 끝난 job 번호다(결과를 쓴다).
    Array<uint32> recovered;
};

// 묶음 하나의 job 진행 줄을 받는 곳이다(채널 스레드가 부른다 — 관리자의 잠정 완료 계수).
struct ShaderWorkerProgress {
    void (*job)(void* context, uint32 index) noexcept = nullptr;
    // 앞서 알린 줄 가운데 count개를 버렸다(워커가 죽어 그 job들을 다시 한다). 없어도 된다.
    void (*dropped)(void* context, uint32 count) noexcept = nullptr;
    void* context = nullptr;
};

// 맡긴 묶음 하나다(Post·Wait). 이동·복사하지 않는다. request·out·progress는 Wait가 돌아올 때까지
// 살아 있어야 한다.
struct ShaderWorkerTicket {
    Span<const uint8> request;
    ShaderWorkerBatchResult* out = nullptr;
    ShaderWorkerProgress progress;
    // 이 묶음의 취소다(기본은 취소될 수 없는 token).
    CancelToken cancel;
    platform::ManualResetEvent done;
    // 끝난 순서대로 받을 때 쓰는 목록이다(선택 — null이면 done만 켠다). ticket이 끝날 때까지 살아
    // 있어야 한다.
    ShaderWorkerCompletions* completions = nullptr;
    // 묶음을 잇는 자리다. 기다릴 때는 ShaderWorkerQueue, 끝난 뒤에는 ShaderWorkerCompletions가
    // 쓴다.
    ShaderWorkerTicket* next = nullptr;
};

// 워커가 `held <seq>`를 썼을 때 고르는 동작이다(SC7 — 명시 gate).
enum class ShaderWorkerHeldAction : uint8 {
    // 입력 pipe에 한 줄을 써서 풀어 준다.
    Release,
    // 채널 스레드가 워커를 강제 종료한다.
    Terminate,
    // 아무것도 쓰지 않고 계속 읽는다(워커는 막힌 채다 — 취소 시험의 gate: hook이 ticket token을
    // 취소하고 이것을 고르면 다음 읽기 시간 초과에서 채널이 취소를 본다).
    Keep
};

// 채널 스레드가 부르는 시험 hook이다(제품 코드는 걸지 않는다).
struct ShaderWorkerChannelHooks {
    ShaderWorkerHeldAction (*held)(void* context, uint32 sequence, uint32 workerProcessId,
                                   Span<const uint32> children) noexcept = nullptr;
    // 멈춤 판정의 표본을 대신 준다(16.8절 SSD115). 걸면 채널은 실제 시계와 CPU 시간을 읽지 않고,
    // 줄을 기다리는 동안 쉬지 않고 묻는다. 그래서 시험은 실제 시간을 기다리지 않는다.
    ShaderWorkerWatchSample (*sample)(void* context) noexcept = nullptr;
    void* context = nullptr;
};

class ROCKS_SHADERCOMPILER_API ShaderWorkerChannel final {
public:
    // allocator는 채널보다 오래 살고 여러 스레드의 동시 할당을 받아야 한다.
    explicit ShaderWorkerChannel(Allocator& allocator) noexcept;
    // Shutdown을 부른다.
    ~ShaderWorkerChannel() noexcept;
    ShaderWorkerChannel(const ShaderWorkerChannel&) = delete;
    ShaderWorkerChannel& operator=(const ShaderWorkerChannel&) = delete;

    // 채널 스레드를 시작한다(워커는 첫 묶음에서 띄운다). 문자열은 복사한다. 오류: 이미 시작함
    // AlreadyExists, 빈 경로 InvalidArgument, 스레드 시작 실패 DependencyFailed, 할당 실패.
    // shared를 주면 그 큐의 자리 하나로 돈다(큐는 채널보다 오래 산다). 이때 Run·Post로 맡긴 묶음도
    // 그 큐로 가므로 다른 채널이 돌 수 있다.
    Result<void> Start(const ShaderWorkerLaunch& launch, const ShaderWorkerChannelHooks& hooks = {},
                       ShaderWorkerQueue* shared = nullptr) noexcept;

    // 요청 파일 byte(EncodeShaderWorkerRequest 결과)를 워커에 맡기고 결과를 기다린다. 여러 스레드가
    // 불러도 들어온 순서로 하나씩 처리한다. 시작 전이거나 닫혔으면 out.outcome이 ShutDown이다.
    void Run(Span<const uint8> request, ShaderWorkerBatchResult& out) noexcept;

    // 묶음을 맡기고 바로 돌아온다(여러 채널에 나눠 동시에 돌린다 — 워커 풀). ticket.request·out을
    // 채운 뒤 부르고 Wait로 끝을 기다린다. 시작 전이거나 닫혔으면 out.outcome을 ShutDown으로 두고
    // 바로 끝낸다.
    void Post(ShaderWorkerTicket& ticket) noexcept;

    // Post한 묶음이 끝날 때까지 기다린다.
    static void Wait(ShaderWorkerTicket& ticket) noexcept;

    // 지금까지 띄운 워커 수다(재시작 포함 — 다른 스레드에서 불러도 된다).
    uint32 WorkersStarted() const noexcept;

    // 새 묶음을 막고 남은 묶음을 끝낸 뒤(공유 큐면 남은 묶음은 다른 채널이 끝낸다) 입력 pipe를 닫아
    // 워커 종료를 기다리고 스레드를 회수한다. 여러 번 불러도 된다.
    void Shutdown() noexcept;

    struct State;

private:
    Allocator& allocator_;
    State* state_ = nullptr;
};

} // namespace rocks::shader
