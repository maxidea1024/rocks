#include <ShaderCompiler/ShaderWorkerChannel.h>

#include <Base/InitializerList.h>
#include <Base/PlacementNew.h>
#include <Core/Diagnostics/Log.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <Platform/Path.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <stdio.h>
#include <string.h>

// 워커 채널(Docs/Design/ShaderSystem 11.1절 SC4·SC7)이다. 규칙은 공개 헤더 주석을 따른다.
namespace rocks::shader {

namespace worker_channel_detail {

// 경로 버퍼 크기다(작업 디렉터리 + 파일 이름).
constexpr usize MaxChannelPathBytes = 4096;
// 파일 이름·제어 줄 버퍼다.
constexpr usize ChannelNameBytes = 48;
// 출력 pipe 읽기 단위다.
constexpr usize ReadChunkBytes = 512;
// 워커 인자 수의 상한이다.
constexpr usize MaxWorkerArguments = 10;
// 10진 숫자 버퍼다.
constexpr usize NumberBytes = 16;
// 시간 초과 진단의 버퍼다.
constexpr usize TimeoutMessageBytes = 192;
constexpr uint64 NanosecondsPerSecond = 1'000'000'000;
constexpr LogCategory LogShaderWorkerChannel{"ShaderCompiler"};

constexpr StringView DonePrefix("done ");
constexpr StringView HeldPrefix("held ");
constexpr StringView ChildPrefix("child ");
constexpr StringView JobPrefix("job ");
constexpr StringView StartPrefix("start ");
constexpr StringView FailPrefix("fail ");
// 의심 job이 없다는 번호다.
constexpr uint32 NoJob = NumericLimits<uint32>::Max();

// 워커 하나가 묶음을 하는 동안 받은 줄로 아는 것이다(16.8절 SSD114).
struct RunTrace {
    // 시작했지만 끝났다고 알리지 않은 job이다(그 실행의 요청 안 번호).
    uint32 running = NoJob;
    bool anyStarted = false;
    // 뜻한 종료라고 알린 코드다(`fail <code>`).
    bool announced = false;
    uint32 code = 0;
    // 멈춰서 채널이 끝냈다(16.8절 SSD115).
    bool timedOut = false;
};

// 워커가 끝난 뒤 묶음을 어떻게 할지다.
enum class WorkerDeath : uint8 {
    // 하던 job이 있다: 그 job을 떼어 혼자 다시 한다(시간 초과면 다시 하지 않는다).
    Suspect,
    // 하던 job이 없거나 파일이 잠긴 경우다: 전체를 한 번 다시 한다.
    Whole,
    // 어느 job이든 같은 결과다(버전 불일치·잘못된 인자).
    Final
};

bool ParseNumber(StringView text, uint32& value) noexcept {
    if (text.IsEmpty() || text.ByteCount() >= NumberBytes) {
        return false;
    }

    uint64 parsed = 0;
    for (const char digit : text) {
        if (digit < '0' || digit > '9') {
            return false;
        }

        parsed = parsed * 10 + static_cast<uint64>(digit - '0');
    }

    if (parsed > NumericLimits<uint32>::Max()) {
        return false;
    }

    value = static_cast<uint32>(parsed);
    return true;
}

// `<seq> <index>`를 읽는다.
bool ParsePair(StringView text, uint32& sequence, uint32& index) noexcept {
    StringView first;
    StringView second;
    return text.Split(" ", first, second, StringComparison::CaseSensitive) &&
           ParseNumber(first, sequence) && ParseNumber(second, index);
}

// 채널이 다시 할 수 있는 요청이다: 시험 hook이 없는 Compile 묶음(도구 조회는 job이 없다).
bool IsRepeatable(const ShaderWorkerRequest& request) noexcept {
    if (request.kind != ShaderWorkerRequestKind::Compile || request.jobs.IsEmpty()) {
        return false;
    }

    for (const ShaderWorkerJob& job : request.jobs) {
        if (job.kind != ShaderWorkerJobKind::Compile) {
            return false;
        }
    }

    return true;
}

} // namespace worker_channel_detail

struct ShaderWorkerChannel::State {
    explicit State(Allocator& allocator) noexcept
        : allocator(allocator), executable(allocator), directory(allocator), ownQueue(allocator),
          line(allocator) {
    }

    Allocator& allocator;
    String executable;
    String directory;
    uint32 worker = 0;
    bool keepInput = false;
    bool testHooks = false;
    ShaderWorkerChannelHooks hooks;
    platform::Thread thread;
    // 공유 큐를 받지 않은 채널이 쓰는 자기 큐다.
    ShaderWorkerQueue ownQueue;
    ShaderWorkerQueue* queue = nullptr;
    uint32 seat = 0;
    // 아래는 채널 스레드만 쓴다.
    platform::Process process;
    uint32 sequence = 0;
    Array<char> line;
    worker_channel_detail::RunTrace trace;
    // 지금 하는 요청과 멈춤 판정이다. watching이 false면 표본을 읽지 못했다.
    Span<const uint8> current;
    ShaderWorkerWatch watch{0};
    bool watching = false;
    // 띄운 워커 수다(다른 스레드가 읽는다 — 원자).
    uint32 started = 0;

    static void Entry(void* context) noexcept {
        static_cast<State*>(context)->Loop();
    }

    void Loop() noexcept {
        ShaderWorkerTicket* pending = nullptr;
        while ((pending = queue->Next(seat, pending)) != nullptr) {
            if (pending->cancel.IsCancellationRequested()) {
                // 대기 묶음은 워커를 띄우지 않고 끝낸다(UE CancelCompilation이 대기 job을 뺀다).
                ResetResult(*pending->out);
                Fail(*pending->out, ShaderWorkerBatchOutcome::Cancelled,
                     "the shader compile was cancelled before the batch started");
            } else {
                Batch(*pending->out, pending->request, pending->progress, pending->cancel);
            }
        }

        // 입력 pipe를 닫으면 워커는 EOF로 끝난다(11절 6·7항).
        if (process.IsStarted()) {
            (void)process.CloseInput();
            (void)process.Wait();
            process.Close();
        }
    }

    bool PathOf(const char* name,
                char (&out)[worker_channel_detail::MaxChannelPathBytes]) const noexcept {
        const int written =
            snprintf(out, sizeof(out), "%.*s/%s", static_cast<int>(directory.ByteCount()),
                     directory.Data(), name);
        return written > 0 && static_cast<usize>(written) < sizeof(out);
    }

    static void Fail(ShaderWorkerBatchResult& out, ShaderWorkerBatchOutcome outcome,
                     StringView message) noexcept {
        out.outcome = outcome;
        out.diagnostics.Clear();
        (void)out.diagnostics.TryAppend(message);
    }

    bool StartWorker(ShaderWorkerBatchResult& out) noexcept {
        using namespace worker_channel_detail;
        if (!platform::MakeDirectoryTree(platform::PhysicalFileSystem(), directory.Data(),
                                         directory.ByteCount())) {
            Fail(out, ShaderWorkerBatchOutcome::ChannelFailed,
                 "cannot create the shader worker directory");
            return false;
        }

        char parent[NumberBytes];
        char index[NumberBytes];
        const int parentBytes =
            snprintf(parent, sizeof(parent), "%u", platform::CurrentProcessId());
        const int indexBytes = snprintf(index, sizeof(index), "%u", worker);
        platform::ProcessArgument arguments[MaxWorkerArguments];
        usize count = 0;
        arguments[count++] = {"--work-dir", 10};
        arguments[count++] = {directory.Data(), directory.ByteCount()};
        arguments[count++] = {"--parent-pid", 12};
        arguments[count++] = {parent, static_cast<usize>(parentBytes)};
        arguments[count++] = {"--worker", 8};
        arguments[count++] = {index, static_cast<usize>(indexBytes)};
        if (keepInput) {
            arguments[count++] = {"--keep-input", 12};
        }

        if (testHooks) {
            arguments[count++] = {"--test-hooks", 12};
        }

        platform::ProcessStartInfo info;
        info.executable = executable.Data();
        info.executableBytes = executable.ByteCount();
        info.arguments = arguments;
        info.argumentCount = count;
        info.workingDirectory = directory.Data();
        info.workingDirectoryBytes = directory.ByteCount();
        info.input = platform::ProcessStreamMode::Pipe;
        info.output = platform::ProcessStreamMode::Pipe;
        info.error = platform::ProcessStreamMode::Null;
        info.priority = platform::ProcessPriority::Low;
        if (!process.Start(info)) {
            Fail(out, ShaderWorkerBatchOutcome::ChannelFailed, "cannot start ShaderCompileWorker");
            return false;
        }

        line.Clear();
        (void)platform::AtomicFetchAdd(&started, 1u);
        return true;
    }

    // 워커가 뜻하고 끝낸 것인지다. `fail` 줄이 근거다. 이 줄을 모르는 옛 워커는 첫 요청에서 버전
    // 불일치나 인자 오류로 끝나므로, 아무 job도 시작하지 않은 그 두 코드도 받아들인다.
    bool EndedOnPurpose(const platform::ProcessExit& exit) const noexcept {
        if (exit.kind != platform::ProcessExitKind::Exited) {
            return false;
        }

        if (exit.code == static_cast<uint32>(ShaderWorkerExit::Success)) {
            return true;
        }

        if (trace.announced) {
            return trace.code == exit.code;
        }

        return !trace.anyStarted &&
               (exit.code == static_cast<uint32>(ShaderWorkerExit::BadMessageVersion) ||
                exit.code == static_cast<uint32>(ShaderWorkerExit::BadArguments));
    }

    worker_channel_detail::WorkerDeath
    ClassifyDeath(const platform::ProcessExit& exit) const noexcept {
        using namespace worker_channel_detail;
        if (trace.timedOut) {
            // 다시 하면 또 그만큼 걸린다. 하던 job을 모르면 묶음 전체를 실패로 둔다.
            return trace.running != NoJob ? WorkerDeath::Suspect : WorkerDeath::Final;
        }

        if (EndedOnPurpose(exit)) {
            switch (static_cast<ShaderWorkerExit>(exit.code)) {
            case ShaderWorkerExit::Success:
            case ShaderWorkerExit::GeneralFailure:
            case ShaderWorkerExit::OutOfMemory:
                break;
            case ShaderWorkerExit::BadInputFile:
            case ShaderWorkerExit::CannotDeleteInput:
            case ShaderWorkerExit::CannotSaveOutput:
                return WorkerDeath::Whole;
            case ShaderWorkerExit::BadMessageVersion:
            case ShaderWorkerExit::BadFormatVersion:
            case ShaderWorkerExit::BadToolTable:
            case ShaderWorkerExit::BadArguments:
            case ShaderWorkerExit::BadToolchain:
                return WorkerDeath::Final;
            }
        }

        return trace.running != NoJob ? WorkerDeath::Suspect : WorkerDeath::Whole;
    }

    // 워커가 끝났다(EOF·강제 종료). 종료를 회수해 보고하고 다음 묶음에서 다시 띄운다.
    void WorkerEnded(ShaderWorkerBatchResult& out, const char* input) noexcept {
        (void)process.Wait();
        platform::ProcessExit exit;
        (void)process.GetExit(exit);
        process.Close();
        out.outcome = ShaderWorkerBatchOutcome::WorkerExited;
        out.exit = exit;
        out.diagnostics.Clear();
        (void)out.diagnostics.TryAppend(
            EndedOnPurpose(exit)
                ? StringView(ShaderWorkerExitDiagnostic(static_cast<int32>(exit.code)))
                : StringView("ShaderCompileWorker crashed or was terminated"));
        // 워커가 지우기 전에 끝났으면 입력이 남는다(다음 seq와 겹치지 않지만 정리한다).
        bool exists = false;
        if (platform::PhysicalFileSystem().FileExists(input, strlen(input), exists) && exists) {
            (void)platform::PhysicalFileSystem().Delete(input, strlen(input));
        }
    }

    enum class LineRead : uint8 {
        Line,
        // EOF·오류(워커가 끝났다)다.
        Ended,
        // token이 취소됐다.
        Cancelled,
        // 워커가 멈췄다(watch가 이유를 안다).
        Hung
    };

    bool Sample(ShaderWorkerWatchSample& sample) const noexcept {
        if (hooks.sample != nullptr) {
            sample = hooks.sample(hooks.context);
            return true;
        }

        sample.now = platform::MonotonicNanoseconds();
        return static_cast<bool>(process.CpuTime(sample.cpu));
    }

    // 워커가 다음 일을 시작했다. 멈춤을 처음부터 다시 잰다.
    void BeginWatch() noexcept {
        ShaderWorkerWatchSample sample;
        watching = Sample(sample);
        watch.Begin(sample);
    }

    // 줄을 기다리는 동안 멈췄는지 본다. 오래 걸리는 job은 로그에 남긴다.
    bool IsHung() noexcept {
        ShaderWorkerWatchSample sample;
        if (!watching || !Sample(sample)) {
            return false;
        }

        switch (watch.Observe(sample)) {
        case ShaderWorkerWatchVerdict::Running:
            break;
        case ShaderWorkerWatchVerdict::Slow:
            LogSlow();
            break;
        case ShaderWorkerWatchVerdict::Spinning:
        case ShaderWorkerWatchVerdict::Sleeping:
            return true;
        }

        return false;
    }

    // 10분에 한 번이라 요청을 다시 풀어 이름을 얻는다.
    void LogSlow() const noexcept {
        using namespace worker_channel_detail;
        ShaderWorkerRequest request(allocator);
        if (!DecodeShaderWorkerRequest(current, request) || trace.running >= request.jobs.Size()) {
            return;
        }

        const ShaderWorkerJob& job = request.jobs[trace.running];
        Log::Info(
            LogShaderWorkerChannel,
            "{Shader} for {Format} is still compiling after {Waited} s ({Cpu} s of worker CPU "
            "time)",
            job.entry.View(), job.formatId.View(), watch.WaitedNanoseconds() / NanosecondsPerSecond,
            watch.CpuNanoseconds() / NanosecondsPerSecond);
    }

    uint32 ReadTimeout(const CancelToken& cancel) const noexcept {
        if (watching && hooks.sample != nullptr) {
            return 0;
        }

        if (cancel.CanBeCancelled()) {
            return ShaderWorkerCancelPollMilliseconds;
        }

        return watching ? ShaderWorkerWatchPollMilliseconds : platform::InfiniteTimeout;
    }

    // 출력 pipe에서 줄 하나를 읽는다(끝 \r 제거). 남은 줄이 없을 때마다 token과 워커의 CPU 시간을
    // 본다. 그럴 필요가 없으면 시간 제한 없이 읽는다.
    LineRead ReadLine(StringView& text, const CancelToken& cancel) noexcept {
        using namespace worker_channel_detail;
        const uint32 timeout = ReadTimeout(cancel);
        while (true) {
            for (usize index = 0; index < line.Size(); ++index) {
                if (line[index] != '\n') {
                    continue;
                }

                usize end = index;
                while (end > 0 && line[end - 1] == '\r') {
                    --end;
                }

                lineText.Clear();
                if (!lineText.TryAppend(Span<const char>(line.Data(), end)) ||
                    !line.TryRemoveAt(0, index + 1)) {
                    return LineRead::Ended;
                }

                text = StringView(lineText.Data(), lineText.Size());
                return LineRead::Line;
            }

            if (cancel.IsCancellationRequested()) {
                return LineRead::Cancelled;
            }

            char chunk[ReadChunkBytes];
            const platform::FileTransfer read =
                process.Read(platform::ProcessStream::Output, chunk, sizeof(chunk), timeout);
            if (read.status.code == platform::FileCode::NoProgress) {
                if (IsHung()) {
                    return LineRead::Hung;
                }

                continue;
            }

            if (!read.status || read.bytes == 0 ||
                !line.TryAppend(Span<const char>(chunk, read.bytes))) {
                return LineRead::Ended;
            }
        }
    }

    // 워커(와 자손)를 강제 종료·회수하고 남은 입력·출력 파일을 지운다.
    void StopWorker(ShaderWorkerBatchResult& out, const char* input, const char* output) noexcept {
        (void)process.Terminate();
        WorkerEnded(out, input);
        // 워커는 output.<seq>.tmp에 쓴 뒤 이름을 바꾼다 — 둘 다 지운다.
        char temporary[worker_channel_detail::MaxChannelPathBytes];
        const int written = snprintf(temporary, sizeof(temporary), "%s.tmp", output);
        for (const char* path : {output, static_cast<const char*>(temporary)}) {
            if (path == temporary &&
                (written <= 0 || static_cast<usize>(written) >= sizeof(temporary))) {
                continue;
            }

            bool exists = false;
            if (platform::PhysicalFileSystem().FileExists(path, strlen(path), exists) && exists) {
                (void)platform::PhysicalFileSystem().Delete(path, strlen(path));
            }
        }
    }

    // 멈춘 워커를 끝낸다. 진단은 하던 job(없으면 묶음)의 것이다.
    void StopHungWorker(ShaderWorkerBatchResult& out, const char* input,
                        const char* output) noexcept {
        using namespace worker_channel_detail;
        StopWorker(out, input, output);
        trace.timedOut = true;
        char message[TimeoutMessageBytes];
        snprintf(message, sizeof(message),
                 "the shader compile timed out: ShaderCompileWorker made no progress for %llu s "
                 "(%llu s of CPU time) and was terminated",
                 static_cast<unsigned long long>(watch.WaitedNanoseconds() / NanosecondsPerSecond),
                 static_cast<unsigned long long>(watch.CpuNanoseconds() / NanosecondsPerSecond));
        Fail(out, ShaderWorkerBatchOutcome::WorkerExited, StringView(message));
    }

    static void ResetResult(ShaderWorkerBatchResult& out) noexcept {
        out.outcome = ShaderWorkerBatchOutcome::ChannelFailed;
        out.diagnostics.Clear();
        out.children.Clear();
        out.failures.Clear();
        out.recovered.Clear();
        out.reportedJobs = 0;
        out.exit = platform::ProcessExit{};
    }

    bool WriteControl(const char* text) noexcept {
        const usize bytes = strlen(text);
        const platform::FileTransfer written = process.WriteInput(text, bytes);
        return static_cast<bool>(written.status) && written.bytes == bytes;
    }

    void Batch(ShaderWorkerBatchResult& out, Span<const uint8> request,
               const ShaderWorkerProgress& progress, const CancelToken& cancel) noexcept {
        using namespace worker_channel_detail;
        RunOnce(out, request, progress, {}, cancel);
        if (out.outcome != ShaderWorkerBatchOutcome::WorkerExited ||
            ClassifyDeath(out.exit) == WorkerDeath::Final) {
            return;
        }

        ShaderWorkerRequest whole(allocator);
        if (DecodeShaderWorkerRequest(request, whole) && IsRepeatable(whole)) {
            Repeat(out, request, static_cast<uint32>(whole.jobs.Size()), progress, cancel);
        }
    }

    // 죽어서 버리는 실행의 진행 줄을 되돌린다.
    static void DropProgress(ShaderWorkerBatchResult& out,
                             const ShaderWorkerProgress& progress) noexcept {
        if (out.reportedJobs != 0 && progress.dropped != nullptr) {
            progress.dropped(progress.context, out.reportedJobs);
        }

        out.reportedJobs = 0;
    }

    // request에서 jobs(오름차순)만 골라 돌린다. 요청을 풀어 나머지를 빼고 다시 싼다.
    void RunSome(ShaderWorkerBatchResult& out, Span<const uint8> request, Span<const uint32> jobs,
                 const ShaderWorkerProgress& progress, const CancelToken& cancel) noexcept {
        ShaderWorkerRequest part(allocator);
        Array<uint8> bytes(allocator);
        bool built = static_cast<bool>(DecodeShaderWorkerRequest(request, part));
        usize kept = jobs.Size();
        for (usize index = part.jobs.Size(); built && index-- > 0;) {
            if (kept > 0 && jobs[kept - 1] == index) {
                --kept;
            } else {
                built = static_cast<bool>(part.jobs.TryRemoveAt(index));
            }
        }

        if (!built || !EncodeShaderWorkerRequest(part, bytes)) {
            ResetResult(out);
            Fail(out, ShaderWorkerBatchOutcome::ChannelFailed,
                 "cannot build the retry of a shader compile batch");
            return;
        }

        RunOnce(out, bytes.View(), progress, jobs, cancel);
        if (out.outcome == ShaderWorkerBatchOutcome::Completed &&
            out.response.jobs.Size() != jobs.Size()) {
            Fail(out, ShaderWorkerBatchOutcome::ChannelFailed,
                 "the ShaderCompileWorker output does not match the retried batch");
        }
    }

    // 다시 하는 묶음이 모은 결과다.
    struct Gathered {
        explicit Gathered(Allocator& allocator) noexcept
            : jobs(allocator), failures(allocator), recovered(allocator) {
        }

        Array<ShaderWorkerJobResult> jobs;
        Array<ShaderWorkerJobFailure> failures;
        Array<uint32> recovered;
        uint32 reportedJobs = 0;
    };

    // 의심 job을 혼자 돌린다. 결과나 실패가 정해지면 true다. false면 묶음 전체가 out의 상태로
    // 끝난다(취소·채널 실패·버전 불일치·할당 실패).
    bool RunAlone(ShaderWorkerBatchResult& out, Span<const uint8> request, uint32 job,
                  Gathered& gathered, const ShaderWorkerProgress& progress,
                  const CancelToken& cancel) noexcept {
        using namespace worker_channel_detail;
        // 하던 job 없이 죽으면 한 번 더 한다(그 job 탓인지 알 수 없다).
        bool again = false;
        while (true) {
            RunSome(out, request, Span<const uint32>(&job, 1), progress, cancel);
            if (out.outcome == ShaderWorkerBatchOutcome::Completed) {
                gathered.jobs[job] = Move(out.response.jobs[0]);
                gathered.reportedJobs += out.reportedJobs;
                out.reportedJobs = 0;
                return gathered.recovered.TryPushBack(job) || OutOfMemory(out);
            }

            if (out.outcome != ShaderWorkerBatchOutcome::WorkerExited) {
                return false;
            }

            DropProgress(out, progress);
            const WorkerDeath death = ClassifyDeath(out.exit);
            if (death == WorkerDeath::Final) {
                return false;
            }

            if (death == WorkerDeath::Whole && !again) {
                again = true;
                continue;
            }

            return FailJob(out, job, gathered);
        }
    }

    // job을 앞 실행(out)의 종료와 진단으로 실패시킨다.
    bool FailJob(ShaderWorkerBatchResult& out, uint32 job, Gathered& gathered) noexcept {
        auto failure = gathered.failures.TryEmplaceBack(allocator);
        ShaderWorkerJobResult& result = gathered.jobs[job];
        result.status = ShaderWorkerJobStatus::ToolError;
        if (!failure || !result.diagnostics.TryAssign(out.diagnostics.View())) {
            return OutOfMemory(out);
        }

        failure.Value()->job = job;
        failure.Value()->exit = out.exit;
        failure.Value()->diagnostics = Move(out.diagnostics);
        return true;
    }

    static bool OutOfMemory(ShaderWorkerBatchResult& out) noexcept {
        Fail(out, ShaderWorkerBatchOutcome::ChannelFailed,
             "out of memory while retrying a shader compile batch");
        return false;
    }

    // 죽은 워커의 묶음을 다시 한다(16.8절 SSD114). 한 번 죽을 때마다 의심 job 하나가 빠지거나 전체
    // 재시도 하나를 쓰므로 끝난다. 횟수 상한은 두지 않는다: 상한을 두면 어느 job이 실패하는지가
    // 채널이 끝나는 순서에 달린다. 앞 실행의 결과(out·trace)에서 시작한다.
    void Repeat(ShaderWorkerBatchResult& out, Span<const uint8> request, uint32 count,
                const ShaderWorkerProgress& progress, const CancelToken& cancel) noexcept {
        using namespace worker_channel_detail;
        Gathered gathered(allocator);
        Array<uint32> remaining(allocator);
        DropProgress(out, progress);
        for (uint32 job = 0; job < count; ++job) {
            if (!gathered.jobs.TryEmplaceBack(allocator) || !remaining.TryPushBack(job)) {
                (void)OutOfMemory(out);
                return;
            }
        }

        bool finished = false;
        bool wholeRepeated = false;
        while (!finished) {
            const WorkerDeath death = ClassifyDeath(out.exit);
            if (death == WorkerDeath::Final || (death == WorkerDeath::Whole && wholeRepeated)) {
                break;
            }

            wholeRepeated = death == WorkerDeath::Whole;
            if (death == WorkerDeath::Suspect) {
                const usize suspect = trace.running;
                if (suspect >= remaining.Size()) {
                    break;
                }

                const uint32 job = remaining[suspect];
                const bool settled = trace.timedOut
                                         ? FailJob(out, job, gathered)
                                         : RunAlone(out, request, job, gathered, progress, cancel);
                if (!settled || !remaining.TryRemoveAt(suspect)) {
                    break;
                }

                if (remaining.IsEmpty()) {
                    finished = true;
                    break;
                }
            }

            RunSome(out, request, remaining.View(), progress, cancel);
            if (out.outcome == ShaderWorkerBatchOutcome::Completed) {
                for (usize index = 0; index < remaining.Size(); ++index) {
                    gathered.jobs[remaining[index]] = Move(out.response.jobs[index]);
                }

                finished = true;
            } else if (out.outcome != ShaderWorkerBatchOutcome::WorkerExited) {
                break;
            } else {
                DropProgress(out, progress);
            }
        }

        out.reportedJobs += gathered.reportedJobs;
        if (!finished) {
            // 묶음 전체의 실패다(out의 outcome·exit·diagnostics가 이유다).
            return;
        }

        out.outcome = ShaderWorkerBatchOutcome::Completed;
        out.exit = platform::ProcessExit{};
        out.diagnostics.Clear();
        out.response.jobs = Move(gathered.jobs);
        out.failures = Move(gathered.failures);
        out.recovered = Move(gathered.recovered);
    }

    // 요청 하나를 워커 하나에 한 번 맡긴다. jobs는 요청 안의 번호를 맡긴 묶음의 번호로 바꾼다(비면
    // 그대로다).
    void RunOnce(ShaderWorkerBatchResult& out, Span<const uint8> request,
                 const ShaderWorkerProgress& progress, Span<const uint32> jobs,
                 const CancelToken& cancel) noexcept {
        using namespace worker_channel_detail;
        ResetResult(out);
        trace = RunTrace{};
        current = request;
        if (cancel.IsCancellationRequested()) {
            Fail(out, ShaderWorkerBatchOutcome::Cancelled,
                 "the shader compile was cancelled before the worker started the batch");
            return;
        }

        if (!process.IsStarted() && !StartWorker(out)) {
            return;
        }

        out.workerProcessId = process.Id();
        const uint32 batch = ++sequence;
        char name[ChannelNameBytes];
        char temporary[MaxChannelPathBytes];
        char input[MaxChannelPathBytes];
        char output[MaxChannelPathBytes];
        snprintf(name, sizeof(name), "input.%u.tmp", batch);
        const bool pathTemporary = PathOf(name, temporary);
        snprintf(name, sizeof(name), "input.%u", batch);
        const bool pathInput = PathOf(name, input);
        snprintf(name, sizeof(name), "output.%u", batch);
        if (!pathTemporary || !pathInput || !PathOf(name, output)) {
            Fail(out, ShaderWorkerBatchOutcome::ChannelFailed, "shader worker path is too long");
            return;
        }

        // 입력을 임시 이름에 다 쓰고 no-replace 이동으로 놓는다.
        {
            platform::File file;
            if (!file.Open(temporary, platform::FileOpenMode::CreateAlways)) {
                Fail(out, ShaderWorkerBatchOutcome::ChannelFailed, "cannot write the worker input");
                return;
            }

            const platform::FileTransfer written = file.WriteAll(request.Data(), request.Size());
            if (!file.Close() || !written.status ||
                !platform::PhysicalFileSystem().Move(temporary, strlen(temporary), input,
                                                     strlen(input), false)) {
                Fail(out, ShaderWorkerBatchOutcome::ChannelFailed, "cannot place the worker input");
                return;
            }
        }

        char control[ChannelNameBytes];
        snprintf(control, sizeof(control), "%u\n", batch);
        if (!WriteControl(control)) {
            WorkerEnded(out, input);
            return;
        }

        BeginWatch();
        while (true) {
            StringView text;
            const LineRead read = ReadLine(text, cancel);
            if (read == LineRead::Cancelled) {
                StopWorker(out, input, output);
                Fail(out, ShaderWorkerBatchOutcome::Cancelled,
                     "the shader compile was cancelled; the worker was terminated");
                return;
            }

            if (read == LineRead::Hung) {
                StopHungWorker(out, input, output);
                return;
            }

            if (read == LineRead::Ended) {
                WorkerEnded(out, input);
                return;
            }

            uint32 value = 0;
            if (text.StartsWith(DonePrefix, StringComparison::CaseSensitive) &&
                ParseNumber(text.SliceBytes(DonePrefix.ByteCount(),
                                            text.ByteCount() - DonePrefix.ByteCount()),
                            value) &&
                value == batch) {
                ReadOutput(out, output);
                return;
            }

            // `job <seq> <index>`: 잠정 완료(진행 보고 10.3절).
            if (text.StartsWith(JobPrefix, StringComparison::CaseSensitive)) {
                uint32 index = 0;
                if (ParsePair(text.SliceBytes(JobPrefix.ByteCount(),
                                              text.ByteCount() - JobPrefix.ByteCount()),
                              value, index) &&
                    value == batch) {
                    trace.running = NoJob;
                    BeginWatch();
                    ++out.reportedJobs;
                    if (progress.job != nullptr) {
                        progress.job(progress.context, index < jobs.Size() ? jobs[index] : index);
                    }

                    continue;
                }
            }

            // `start <seq> <index>`: 워커가 죽으면 의심할 job이다(16.8절 SSD114).
            if (text.StartsWith(StartPrefix, StringComparison::CaseSensitive)) {
                uint32 index = 0;
                if (ParsePair(text.SliceBytes(StartPrefix.ByteCount(),
                                              text.ByteCount() - StartPrefix.ByteCount()),
                              value, index) &&
                    value == batch) {
                    trace.running = index;
                    trace.anyStarted = true;
                    BeginWatch();
                    continue;
                }
            }

            // `fail <code>`: 뜻한 종료다. 뒤이어 EOF가 온다.
            if (text.StartsWith(FailPrefix, StringComparison::CaseSensitive) &&
                ParseNumber(text.SliceBytes(FailPrefix.ByteCount(),
                                            text.ByteCount() - FailPrefix.ByteCount()),
                            value)) {
                trace.announced = true;
                trace.code = value;
                continue;
            }

            if (text.StartsWith(ChildPrefix, StringComparison::CaseSensitive) &&
                ParseNumber(text.SliceBytes(ChildPrefix.ByteCount(),
                                            text.ByteCount() - ChildPrefix.ByteCount()),
                            value)) {
                (void)out.children.TryPushBack(value);
                continue;
            }

            if (text.StartsWith(HeldPrefix, StringComparison::CaseSensitive) &&
                ParseNumber(text.SliceBytes(HeldPrefix.ByteCount(),
                                            text.ByteCount() - HeldPrefix.ByteCount()),
                            value) &&
                value == batch) {
                const ShaderWorkerHeldAction action =
                    hooks.held != nullptr
                        ? hooks.held(hooks.context, batch, process.Id(), out.children.View())
                        : ShaderWorkerHeldAction::Release;
                if (action == ShaderWorkerHeldAction::Terminate) {
                    (void)process.Terminate();
                    WorkerEnded(out, input);
                    return;
                }

                if (action == ShaderWorkerHeldAction::Keep) {
                    continue;
                }

                if (!WriteControl("release\n")) {
                    WorkerEnded(out, input);
                    return;
                }

                continue;
            }

            // 모르는 줄은 워커와 채널의 버전이 다르다는 뜻이다.
            (void)process.Terminate();
            WorkerEnded(out, input);
            Fail(out, ShaderWorkerBatchOutcome::ChannelFailed,
                 "ShaderCompileWorker wrote an unknown control line; rebuild ShaderCompileWorker");
            return;
        }
    }

    void ReadOutput(ShaderWorkerBatchResult& out, const char* path) noexcept {
        Array<uint8> bytes(allocator);
        platform::File file;
        uint64 size = 0;
        bool read = static_cast<bool>(file.Open(path, platform::FileOpenMode::ReadExisting)) &&
                    static_cast<bool>(file.Size(size)) && size <= MaxShaderWorkerFileBytes &&
                    static_cast<bool>(bytes.TryResize(static_cast<usize>(size)));
        if (read) {
            const platform::FileTransfer transfer = file.ReadExact(bytes.Data(), bytes.Size());
            read = static_cast<bool>(transfer.status);
        }

        (void)file.Close();
        (void)platform::PhysicalFileSystem().Delete(path, strlen(path));
        if (!read || !DecodeShaderWorkerResponse(bytes.View(), out.response)) {
            Fail(out, ShaderWorkerBatchOutcome::ChannelFailed,
                 "cannot read the ShaderCompileWorker output");
            return;
        }

        out.outcome = ShaderWorkerBatchOutcome::Completed;
    }

    Array<char> lineText{allocator};
};

const char* ShaderWorkerBatchOutcomeName(ShaderWorkerBatchOutcome outcome) noexcept {
    switch (outcome) {
    case ShaderWorkerBatchOutcome::Completed:
        return "Completed";
    case ShaderWorkerBatchOutcome::WorkerExited:
        return "WorkerExited";
    case ShaderWorkerBatchOutcome::ChannelFailed:
        return "ChannelFailed";
    case ShaderWorkerBatchOutcome::ShutDown:
        return "ShutDown";
    case ShaderWorkerBatchOutcome::Cancelled:
        return "Cancelled";
    }

    return "unknown";
}

ShaderWorkerChannel::ShaderWorkerChannel(Allocator& allocator) noexcept : allocator_(allocator) {
}

ShaderWorkerChannel::~ShaderWorkerChannel() noexcept {
    Shutdown();
}

Result<void> ShaderWorkerChannel::Start(const ShaderWorkerLaunch& launch,
                                        const ShaderWorkerChannelHooks& hooks,
                                        ShaderWorkerQueue* shared) noexcept {
    if (state_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (launch.executable.IsEmpty() || launch.workDirectory.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto memory = allocator_.Allocate(sizeof(State), alignof(State));
    if (!memory) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    State* state = ::new (memory.Value()) State(allocator_);
    state->worker = launch.worker;
    state->keepInput = launch.keepInput;
    state->testHooks = launch.testHooks;
    state->watch = ShaderWorkerWatch(launch.hungJobMilliseconds);
    state->hooks = hooks;
    if (!state->executable.TryAssign(launch.executable) ||
        !state->directory.TryAssign(launch.workDirectory)) {
        state->~State();
        (void)allocator_.Deallocate(state);
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    state->queue = shared != nullptr ? shared : &state->ownQueue;
    auto seat = state->queue->Join();
    if (!seat) {
        state->~State();
        (void)allocator_.Deallocate(state);
        return Result<void>::Failure(seat.Error());
    }

    state->seat = seat.Value();
    platform::ThreadOptions options;
    options.name = "ShaderWorkerChannel";
    if (state->thread.Start(&State::Entry, state, options) != platform::ThreadStatus::Success) {
        state->queue->Stop(state->seat);
        state->~State();
        (void)allocator_.Deallocate(state);
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    state_ = state;
    return Result<void>::Success();
}

void ShaderWorkerChannel::Post(ShaderWorkerTicket& ticket) noexcept {
    if (state_ == nullptr) {
        ticket.out->outcome = ShaderWorkerBatchOutcome::ShutDown;
        ShaderWorkerCompletions::Finish(ticket);
        return;
    }

    ShaderWorkerTicket* const tickets[] = {&ticket};
    state_->queue->Post(Span<ShaderWorkerTicket* const>(tickets));
}

void ShaderWorkerChannel::Wait(ShaderWorkerTicket& ticket) noexcept {
    (void)ticket.done.Wait();
}

uint32 ShaderWorkerChannel::WorkersStarted() const noexcept {
    return state_ != nullptr ? platform::AtomicLoad(&state_->started) : 0;
}

void ShaderWorkerChannel::Run(Span<const uint8> request, ShaderWorkerBatchResult& out) noexcept {
    ShaderWorkerTicket ticket;
    ticket.request = request;
    ticket.out = &out;
    Post(ticket);
    Wait(ticket);
}

void ShaderWorkerChannel::Shutdown() noexcept {
    if (state_ == nullptr) {
        return;
    }

    state_->queue->Stop(state_->seat);
    (void)state_->thread.Join();
    state_->~State();
    (void)allocator_.Deallocate(state_);
    state_ = nullptr;
}

} // namespace rocks::shader
