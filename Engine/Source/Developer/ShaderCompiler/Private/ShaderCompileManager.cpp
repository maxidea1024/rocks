#include <ShaderCompiler/ShaderCompileManager.h>

#include <AssetNugget/NuggetRecord.h>
#include <AssetNugget/NuggetRequest.h>
#include <Base/PlacementNew.h>
#include <Core/Diagnostics/Log.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Containers/HashSet.h>
#include <Core/FileError.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <Platform/Thread.h>
#include <Progress/ProgressCounter.h>
#include <ShaderCompiler/ShaderPreprocessDefines.h>
#include <ShaderCompiler/ShaderSourceCache.h>
#include <ShaderCompiler/ShaderSourceLocations.h>
#include <ShaderCore/ShaderType.h>
#include <ShaderCompiler/ShaderWorkerChannel.h>
#include <ShaderCompiler/ShaderWorkerCompletions.h>
#include <ShaderCompiler/ShaderWorkerQueue.h>
#include <Task/ParallelFor.h>
#include <stdio.h>
#include <string.h>

// 셰이더 컴파일 관리자(Docs/Design/ShaderSystem 10절, 11.1절 SC4·SC11·SC12)다. 규칙은 공개 헤더
// 주석을 따른다.
namespace rocks::shader {

namespace compile_manager_detail {

constexpr LogCategory LogShaderCompileManager{"ShaderCompiler"};
// 경로 버퍼 크기다.
constexpr usize MaxManagerPathBytes = 4096;
// 백분율 분모다.
constexpr uint32 PercentDenominator = 100;
// 죽은 워커의 job 진단 버퍼다(진입점·형식 이름과 종료 코드).
constexpr usize WorkerFailureDetailBytes = 512;
// u32 10진 자릿수 상한이다.
constexpr usize MaxPidDigits = 10;

using platform::AtomicFetchAdd;
using platform::AtomicFetchSub;
using platform::AtomicLoad;
using platform::MemoryOrder;

// token으로 취소된 job과 실행 실패로 돌지 못한 job의 진단이다.
constexpr StringView CancelledJobMessage = "shader compile was cancelled";
constexpr StringView StoppedJobMessage = "the shader compile stopped before this job ran";
// 글을 버린 job을 다시 전처리했는데 키를 만든 글과 다를 때의 진단이다(16.10절 SSD123).
constexpr StringView ChangedSourceMessage = "the shader source changed while compiling";

bool AppendText(String& text, StringView part) noexcept {
    return static_cast<bool>(text.TryAppend(part));
}

// 다른 PID 작업 디렉터리 가운데 지울 이름을 모은다.
struct StaleScan {
    Allocator* allocator = nullptr;
    uint32 self = 0;
    Array<String>* names = nullptr;
    bool failed = false;
};

bool CollectStale(const platform::DirectoryEntry& entry, void* context) noexcept {
    auto& scan = *static_cast<StaleScan*>(context);
    if (entry.info.type != platform::FileType::Directory || entry.nameBytes == 0 ||
        entry.nameBytes > MaxPidDigits) {
        return true;
    }

    uint64 pid = 0;
    for (usize index = 0; index < entry.nameBytes; ++index) {
        const char digit = entry.name[index];
        if (digit < '0' || digit > '9') {
            return true;
        }

        pid = pid * 10 + static_cast<uint64>(digit - '0');
    }

    // 자기 PID는 따로 비우고, 살아 있어 보이는 PID(재사용 포함)는 남긴다(보수적).
    if (pid == scan.self || pid > NumericLimits<uint32>::Max() ||
        platform::IsProcessRunning(static_cast<uint32>(pid))) {
        return true;
    }

    auto name = scan.names->TryEmplaceBack(*scan.allocator);
    scan.failed =
        scan.failed || !name || !name.Value()->TryAssign(StringView(entry.name, entry.nameBytes));
    return true;
}

ShaderCompileStatus StatusOf(ShaderWorkerJobStatus status) noexcept {
    switch (status) {
    case ShaderWorkerJobStatus::Success:
        return ShaderCompileStatus::Success;
    case ShaderWorkerJobStatus::CompileError:
        return ShaderCompileStatus::CompileError;
    case ShaderWorkerJobStatus::ToolError:
        return ShaderCompileStatus::ToolError;
    case ShaderWorkerJobStatus::UnsupportedCapability:
        return ShaderCompileStatus::UnsupportedCapability;
    }

    return ShaderCompileStatus::ToolError;
}

bool HasSystemTool(const ShaderFormatDefinition& format) noexcept {
    for (usize index = 0; index < format.toolCount; ++index) {
        if (format.tools[index] != nullptr &&
            format.tools[index]->origin == ShaderToolOrigin::System) {
            return true;
        }
    }

    return false;
}

void ProvisionalJob(void* context, uint32) noexcept;
void ProvisionalDropped(void* context, uint32 count) noexcept;

} // namespace compile_manager_detail

struct ShaderCompileManager::State {
    explicit State(Allocator& allocator) noexcept
        : allocator(allocator), queue(allocator), channels(allocator), systemNames(allocator),
          systemVersions(allocator), systemTools(allocator) {
    }

    Allocator& allocator;
    // 모든 채널이 함께 쓰는 묶음 큐다(16.7절 SSD108). 채널보다 오래 산다.
    ShaderWorkerQueue queue;
    Array<ShaderWorkerChannel*> channels;
    // 도구 조회 결과(system 도구 지문 — 세션에 한 번)다.
    bool queried = false;
    Array<String> systemNames;
    Array<String> systemVersions;
    Array<ShaderSystemToolFingerprint> systemTools;
    // 계수(원자)다.
    uint64 total = 0;
    uint64 completed = 0;
    uint64 failed = 0;
    uint64 cancelled = 0;
    uint64 cacheHits = 0;
    uint64 provisional = 0;
    uint64 batches = 0;
    uint64 duplicates = 0;
    uint64 duplicateNanoseconds = 0;
    uint64 conflicts = 0;
    uint64 corruptHits = 0;
    uint64 prepareNanoseconds = 0;
    uint64 lookupNanoseconds = 0;
    uint64 compileNanoseconds = 0;
    uint64 publishNanoseconds = 0;
};

namespace compile_manager_detail {

struct Batch;

// 끝난 ticket에서 그 묶음을 찾는다.
struct BatchTicket final : ShaderWorkerTicket {
    Batch* batch = nullptr;
};

// 묶음 하나다(요청 byte·결과·ticket·job 색인).
struct Batch {
    explicit Batch(Allocator& allocator) noexcept
        : request(allocator), result(allocator), jobs(allocator) {
        ticket.batch = this;
    }

    Array<uint8> request;
    ShaderWorkerBatchResult result;
    BatchTicket ticket;
    Array<usize> jobs;
};

// job 하나의 전처리 입력이다(정의와 생성 include). 키를 만들 때, 버린 글을 다시 만들 때, 진단의
// 위치를 되돌릴 때 같은 값을 쓴다.
struct JobSource {
    // 정점 입력 연결 하나, 머티리얼 생성 원문 하나(MaterialSystem 7.8절 MSR3)와 레이아웃 표의 생성
    // 원문(16.2절 SSD52 — 표마다 하나, 중첩 구조체 정의는 바깥 원문 안에 있다)이다.
    static constexpr usize FixedIncludes = 2;
    static constexpr usize MaxIncludes = MaxShaderParameterLayouts + FixedIncludes;

    explicit JobSource(Allocator& allocator) noexcept : defines(allocator) {
    }

    // job의 입력을 모은다. 정의를 조립하지 못하면 그 오류다. job이 살아 있는 동안 쓴다.
    ShaderSourceStatus Make(const ShaderCompileJob& job) noexcept {
        count = 0;
        ShaderJobTraits traits;
        traits.debugBuffer = job.developmentOnly;
        traits.requiredFeatures = job.requiredFeatures;
        const ShaderSourceStatus built = BuildShaderPreprocessDefines(
            job.format->definition, job.stage, job.options.hlsl2021, job.defines, traits, defines);
        if (!built) {
            return built;
        }

        if (!job.vertexInputSource.IsEmpty()) {
            includes[count++] = ShaderGeneratedInclude{StringView(VertexInputGeneratedIncludePath),
                                                       job.vertexInputSource, StringView()};
        }

        if (!job.materialSource.IsEmpty()) {
            includes[count++] = ShaderGeneratedInclude{StringView(MaterialGeneratedIncludePath),
                                                       StringView(), job.materialSource};
        }

        for (const ShaderParameterLayout& layout : job.parameterLayouts) {
            if (!layout.source.IsEmpty() && count < MaxIncludes) {
                includes[count++] =
                    ShaderGeneratedInclude{layout.sourcePath, StringView(), layout.source};
            }
        }

        return built;
    }

    Span<const ShaderGeneratedInclude> Includes() const noexcept {
        return Span<const ShaderGeneratedInclude>(includes, count);
    }

    ShaderDefineSet defines;
    ShaderGeneratedInclude includes[MaxIncludes];
    usize count = 0;
};

ContentHash HashText(const String& text) noexcept {
    return ContentHasher::Hash(
        Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
}

// 글의 메모리를 돌려준다(Clear는 저장소를 남긴다).
void ReleaseText(String& text) noexcept {
    String empty(text.GetAllocator());
    text.Swap(empty);
}

} // namespace compile_manager_detail

const char* ShaderCompileStatusName(ShaderCompileStatus status) noexcept {
    switch (status) {
    case ShaderCompileStatus::Success:
        return "Success";
    case ShaderCompileStatus::InvalidJob:
        return "InvalidJob";
    case ShaderCompileStatus::PreprocessError:
        return "PreprocessError";
    case ShaderCompileStatus::CompileError:
        return "CompileError";
    case ShaderCompileStatus::ToolError:
        return "ToolError";
    case ShaderCompileStatus::UnsupportedCapability:
        return "UnsupportedCapability";
    case ShaderCompileStatus::WorkerFailed:
        return "WorkerFailed";
    case ShaderCompileStatus::CacheFailed:
        return "CacheFailed";
    case ShaderCompileStatus::Cancelled:
        return "Cancelled";
    }

    return "unknown";
}

ShaderFormatStatus LoadShaderFormatSnapshot(const char* directory, StringView id,
                                            ShaderFormatSnapshot& out) noexcept {
    using namespace compile_manager_detail;
    ShaderFormatStatus status;
    char path[MaxManagerPathBytes];
    const int written = snprintf(
        path, sizeof(path), "%s/%.*s%.*s", directory, static_cast<int>(id.ByteCount()), id.Data(),
        static_cast<int>(ShaderFormatFileExtension.ByteCount()), ShaderFormatFileExtension.Data());
    platform::File file;
    uint64 size = 0;
    if (written <= 0 || static_cast<usize>(written) >= sizeof(path) ||
        !file.Open(path, platform::FileOpenMode::ReadExisting) || !file.Size(size) ||
        !out.bytes.TryResize(static_cast<usize>(size))) {
        status.code = ShaderFormatErrorCode::ReadFailed;
        snprintf(status.path, sizeof(status.path), "%.*s", static_cast<int>(id.ByteCount()),
                 id.Data());
        return status;
    }

    const platform::FileTransfer read = file.ReadExact(out.bytes.Data(), out.bytes.Size());
    if (!file.Close() || !read.status) {
        status.code = ShaderFormatErrorCode::ReadFailed;
        snprintf(status.path, sizeof(status.path), "%.*s", static_cast<int>(id.ByteCount()),
                 id.Data());
        return status;
    }

    return ParseShaderFormatDefinition(out.bytes.View(), id, out.definition);
}

ShaderNuggetAction ClassifyShaderNuggetGet(const NuggetCacheGetResult& result,
                                           bool required) noexcept {
    if (result.status == NuggetStatus::Cancelled) {
        return ShaderNuggetAction::Cancel;
    }

    if (result.failed && required) {
        return ShaderNuggetAction::Fail;
    }

    if (result.status == NuggetStatus::Hit) {
        for (const NuggetValue& value : result.values) {
            if (value.id == static_cast<uint32>(ShaderNuggetValue::Code)) {
                return ShaderNuggetAction::UseHit;
            }
        }
    }

    return ShaderNuggetAction::Recompile;
}

uint32 DefaultShaderWorkerCount(uint32 logicalProcessors) noexcept {
    if (logicalProcessors <= ShaderFewCoreThreshold) {
        return logicalProcessors > 1 ? logicalProcessors - 1 : 1;
    }

    uint32 unused = ShaderUnusedWorkerThreads;
    if (logicalProcessors > ShaderCompilerCoreCountThreshold) {
        const uint64 reserved =
            (static_cast<uint64>(logicalProcessors) * ShaderUnusedWorkerPercent +
             compile_manager_detail::PercentDenominator - 1) /
            compile_manager_detail::PercentDenominator;
        unused = static_cast<uint32>(reserved);
    }

    return logicalProcessors > unused ? logicalProcessors - unused : 1;
}

Result<void> OrderShaderJobs(Span<const usize> sourceBytes, Array<usize>& order) noexcept {
    order.Clear();
    for (usize index = 0; index < sourceBytes.Size(); ++index) {
        if (!order.TryPushBack(index)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    order.Sort([sourceBytes](usize left, usize right) noexcept {
        return sourceBytes[left] != sourceBytes[right] ? sourceBytes[left] > sourceBytes[right]
                                                       : left < right;
    });
    return Result<void>::Success();
}

Result<void> PlanShaderBatches(Span<const usize> sourceBytes, uint32 workers, uint32 maxBatchJobs,
                               usize maxBatchSourceBytes, Array<uint32>& sizes) noexcept {
    sizes.Clear();
    if (workers == 0 || maxBatchJobs == 0 || maxBatchSourceBytes == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize total = sourceBytes.Size();
    usize cursor = 0;
    while (cursor < total) {
        // 회차의 목표 크기다(UE NumJobsPerWorker = ceil(대기 / 워커), Min3).
        const usize remaining = total - cursor;
        const usize perWorker = (remaining + workers - 1) / workers;
        const usize target = perWorker < maxBatchJobs ? perWorker : maxBatchJobs;
        for (uint32 batch = 0; batch < workers && cursor < total; ++batch) {
            usize jobs = 0;
            usize bytes = 0;
            while (cursor < total && jobs < target) {
                const usize next = sourceBytes[cursor];
                if (jobs != 0 &&
                    (bytes >= maxBatchSourceBytes || next > maxBatchSourceBytes - bytes)) {
                    break;
                }

                bytes += next;
                ++jobs;
                ++cursor;
            }

            if (!sizes.TryPushBack(static_cast<uint32>(jobs))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    return Result<void>::Success();
}

ShaderCompileProgressSink MakeShaderCompileCounterSink(ProgressCounter& counter) noexcept {
    ShaderCompileProgressSink sink;
    sink.added = [](void* context, uint64 jobs) noexcept {
        static_cast<ProgressCounter*>(context)->AddTotal(jobs);
    };
    sink.finished = [](void* context, uint64 jobs) noexcept {
        static_cast<ProgressCounter*>(context)->Add(jobs);
    };
    sink.context = &counter;
    return sink;
}

ShaderCompileManager::ShaderCompileManager(const ShaderCompileManagerConfig& config) noexcept
    : config_(config) {
}

ShaderCompileManager::~ShaderCompileManager() noexcept {
    Shutdown();
}

Result<void> ShaderCompileManager::Start() noexcept {
    using namespace compile_manager_detail;
    if (state_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (config_.allocator == nullptr || config_.tree == nullptr ||
        config_.reflection.types == nullptr || config_.workerExecutable.IsEmpty() ||
        config_.workRoot.IsEmpty() || config_.maxBatchJobs == 0 ||
        config_.maxBatchSourceBytes == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = *config_.allocator;
    platform::FileSystem& files = platform::PhysicalFileSystem();
    // 작업 디렉터리: 자기 PID를 비우고 죽은 PID를 지운다(SC4).
    const uint32 self = platform::CurrentProcessId();
    char own[MaxManagerPathBytes];
    const int ownBytes =
        snprintf(own, sizeof(own), "%.*s/%u", static_cast<int>(config_.workRoot.ByteCount()),
                 config_.workRoot.Data(), self);
    if (ownBytes <= 0 || static_cast<usize>(ownBytes) >= sizeof(own) ||
        !platform::MakeDirectoryTree(files, config_.workRoot.Data(),
                                     config_.workRoot.ByteCount())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<String> stale(allocator);
    StaleScan scan{&allocator, self, &stale, false};
    if (!files.EnumerateDirectory(config_.workRoot.Data(), config_.workRoot.ByteCount(),
                                  &CollectStale, &scan) ||
        scan.failed) {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    for (const String& name : stale) {
        char path[MaxManagerPathBytes];
        const int bytes = snprintf(
            path, sizeof(path), "%.*s/%.*s", static_cast<int>(config_.workRoot.ByteCount()),
            config_.workRoot.Data(), static_cast<int>(name.ByteCount()), name.Data());
        if (bytes <= 0 || static_cast<usize>(bytes) >= sizeof(path)) {
            continue;
        }

        // 남은 디렉터리는 다음 시작이 다시 지운다(이번 시작은 계속한다 — SC4).
        if (const platform::FileStatus deleted =
                platform::DeleteDirectoryTree(files, path, static_cast<usize>(bytes));
            !deleted) {
            Log::Warning(LogShaderCompileManager,
                         "A stale shader worker directory could not be deleted ({Error}): {Path}",
                         ErrorCodeName(FileErrorCode(deleted)), StringView(path));
        }
    }

    bool exists = false;
    if (files.DirectoryExists(own, static_cast<usize>(ownBytes), exists) && exists &&
        !platform::DeleteDirectoryTree(files, own, static_cast<usize>(ownBytes))) {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    auto memory = allocator.Allocate(sizeof(State), alignof(State));
    if (!memory) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    State* state = ::new (memory.Value()) State(allocator);
    state_ = state;
    const uint32 count = config_.workerCount != 0
                             ? config_.workerCount
                             : DefaultShaderWorkerCount(platform::LogicalProcessorCount());

    for (uint32 index = 0; index < count; ++index) {
        char directory[MaxManagerPathBytes];
        const int bytes = snprintf(directory, sizeof(directory), "%s/%u", own, index);
        auto channelMemory =
            allocator.Allocate(sizeof(ShaderWorkerChannel), alignof(ShaderWorkerChannel));
        if (!channelMemory) {
            Shutdown();
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        auto* channel = ::new (channelMemory.Value()) ShaderWorkerChannel(allocator);
        if (!state->channels.TryPushBack(channel)) {
            channel->~ShaderWorkerChannel();
            (void)allocator.Deallocate(channel);
            Shutdown();
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        ShaderWorkerLaunch launch;
        launch.executable = config_.workerExecutable;
        launch.workDirectory = StringView(directory, static_cast<usize>(bytes));
        launch.worker = index;
        launch.keepInput = config_.keepInput;
        launch.testHooks = config_.testHooks;
        launch.hungJobMilliseconds = config_.hungJobMilliseconds;
        if (auto started = channel->Start(launch, config_.channelHooks, &state->queue); !started) {
            Shutdown();
            return started;
        }
    }

    return Result<void>::Success();
}

void ShaderCompileManager::Shutdown() noexcept {
    if (state_ == nullptr) {
        return;
    }

    Allocator& allocator = state_->allocator;
    for (ShaderWorkerChannel* channel : state_->channels) {
        channel->~ShaderWorkerChannel();
        (void)allocator.Deallocate(channel);
    }

    state_->~State();
    (void)allocator.Deallocate(state_);
    state_ = nullptr;
}

ShaderCompileProgress ShaderCompileManager::Progress() const noexcept {
    using namespace compile_manager_detail;
    ShaderCompileProgress progress;
    if (state_ == nullptr) {
        return progress;
    }

    progress.total = AtomicLoad(&state_->total);
    progress.completed = AtomicLoad(&state_->completed);
    progress.failed = AtomicLoad(&state_->failed);
    progress.cancelled = AtomicLoad(&state_->cancelled);
    progress.cacheHits = AtomicLoad(&state_->cacheHits);
    progress.provisional = AtomicLoad(&state_->provisional);
    progress.batches = AtomicLoad(&state_->batches);
    progress.duplicates = AtomicLoad(&state_->duplicates);
    progress.duplicateNanoseconds = AtomicLoad(&state_->duplicateNanoseconds);
    progress.conflicts = AtomicLoad(&state_->conflicts);
    progress.corruptHits = AtomicLoad(&state_->corruptHits);
    progress.prepareNanoseconds = AtomicLoad(&state_->prepareNanoseconds);
    progress.lookupNanoseconds = AtomicLoad(&state_->lookupNanoseconds);
    progress.compileNanoseconds = AtomicLoad(&state_->compileNanoseconds);
    progress.publishNanoseconds = AtomicLoad(&state_->publishNanoseconds);
    for (const ShaderWorkerChannel* channel : state_->channels) {
        progress.workersStarted += channel->WorkersStarted();
    }

    return progress;
}

namespace compile_manager_detail {

// 한 Compile 호출의 진행이다.
class Session final {
public:
    Session(ShaderCompileManager::State& state, const ShaderCompileManagerConfig& config,
            Span<const ShaderCompileJob> jobs, Array<ShaderCompileJobResult>& out,
            bool asynchronous, const ShaderCompileControl& control) noexcept
        : state_(state), config_(config), jobs_(jobs), out_(out), asynchronous_(asynchronous),
          control_(control),
          sources_(*config.tree, state.allocator, ShaderPreprocessLimits{}.fileBytes),
          pending_(state.allocator), batches_(state.allocator) {
        sinkCount_ = control.sinks.Size() < MaxShaderCompileProgressSinks
                         ? control.sinks.Size()
                         : MaxShaderCompileProgressSinks;
    }

    ~Session() noexcept {
        for (Batch* batch : batches_) {
            Destroy(batch);
        }
    }

    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    Result<void> Run() noexcept {
        Allocator& allocator = state_.allocator;
        out_.Clear();
        for (usize index = 0; index < jobs_.Size(); ++index) {
            if (!out_.TryEmplaceBack(allocator) || !counted_.TryPushBack(Uncounted)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        (void)AtomicFetchAdd(&state_.total, static_cast<uint64>(jobs_.Size()));
        for (usize sink = 0; sink < sinkCount_; ++sink) {
            const ShaderCompileProgressSink& target = control_.sinks[sink];
            if (target.added != nullptr && !jobs_.IsEmpty()) {
                target.added(target.context, static_cast<uint64>(jobs_.Size()));
            }
        }

        uint64 phaseStart = platform::MonotonicNanoseconds();
        if (auto prepared = PrepareAll(); !prepared) {
            return prepared;
        }

        AddPhase(state_.prepareNanoseconds, phaseStart);
        Result<void> outcome = Result<void>::Success();
        if (control_.cancel.IsCancellationRequested()) {
            CancelRemaining();
        } else if (auto looked = LookUp(); !looked) {
            AddPhase(state_.lookupNanoseconds, phaseStart);
            outcome = Move(looked);
        } else if (AddPhase(state_.lookupNanoseconds, phaseStart);
                   control_.cancel.IsCancellationRequested()) {
            CancelRemaining();
        } else if (auto compiled = CompileMisses(); !compiled) {
            AddPhase(state_.compileNanoseconds, phaseStart);
            outcome = Move(compiled);
        } else {
            // 게시한 시간은 Publish가 따로 셌다.
            phaseStart += publishing_;
            AddPhase(state_.compileNanoseconds, phaseStart);
        }

        if (unstored_ != 0) {
            LogUnstored();
        }

        if (!outcome) {
            // 실행 실패(할당)로 멈췄으면 돌지 못한 job을 실패로 끝낸다(sink 합계 = job 수).
            for (usize index = 0; index < out_.Size(); ++index) {
                if (counted_[index] == Uncounted) {
                    Fail(index, ShaderCompileStatus::ToolError, StoppedJobMessage,
                         StringView(ErrorCodeName(outcome.Error())));
                }
            }

            return outcome;
        }

        // 남은 job(없어야 한다)도 계수에 넣는다.
        for (usize index = 0; index < out_.Size(); ++index) {
            Count(index);
        }

        return tokenCancelled_ ? Result<void>::Failure(ErrorCode::Cancelled)
                               : Result<void>::Success();
    }

    // phaseStart부터 지금까지를 counter에 더하고 phaseStart를 지금으로 옮긴다(단계 시간 진단).
    static void AddPhase(uint64& counter, uint64& phaseStart) noexcept {
        const uint64 now = platform::MonotonicNanoseconds();
        (void)AtomicFetchAdd(&counter, now - phaseStart);
        phaseStart = now;
    }

    // 워커 job 줄 하나다(채널 스레드 — 진행 보고 10.3절의 잠정 완료).
    void Provisional() noexcept {
        (void)AtomicFetchAdd(&state_.provisional, 1u);
        (void)provisional_.FetchAdd<MemoryOrder::AcquireRelease>(1u);
        Report();
    }

    // 죽은 워커의 잠정 값을 뺀다(그 job들은 다시 한다 — 16.8절 SSD114).
    void DropProvisional(uint32 count) noexcept {
        (void)AtomicFetchSub(&state_.provisional, static_cast<uint64>(count));
        (void)provisional_.FetchSub<MemoryOrder::AcquireRelease>(static_cast<uint64>(count));
    }

private:
    // job별 계수 상태다.
    static constexpr uint8 Uncounted = 0;
    static constexpr uint8 CountedCompleted = 1;
    static constexpr uint8 CountedFailed = 2;
    static constexpr uint8 CountedCancelled = 3;

    // sink에 끝난 수를 보낸다(아무 스레드). 끝난 수 = 최종 상태를 정한 job + 잠정 완료다. 정산이
    // 잠정 값을 먼저 빼므로 합이 잠시 줄 수 있어, 높은 물 표시(FetchMax)로 늘 때만 차이를 보낸다 —
    // 두 번 세지 않고 job 수를 넘지 않는다.
    void Report() noexcept {
        if (sinkCount_ == 0) {
            return;
        }

        uint64 done =
            final_.Load<MemoryOrder::Acquire>() + provisional_.Load<MemoryOrder::Acquire>();
        const uint64 total = static_cast<uint64>(jobs_.Size());
        done = done < total ? done : total;
        const uint64 previous = reported_.FetchMax<MemoryOrder::AcquireRelease>(done);
        if (done <= previous) {
            return;
        }

        for (usize sink = 0; sink < sinkCount_; ++sink) {
            const ShaderCompileProgressSink& target = control_.sinks[sink];
            if (target.finished != nullptr) {
                target.finished(target.context, done - previous);
            }
        }
    }

    // job 하나의 최종 상태를 계수에 넣는다(진행 보고 12절 — 끝난 즉시). 성공으로 센 job이 뒤에
    // 실패하면(required 캐시 게시 실패) 완료에서 실패로 옮긴다. Cancelled는 cancelled에 센다.
    void Count(usize index) noexcept {
        const ShaderCompileStatus status = out_[index].status;
        const bool success = status == ShaderCompileStatus::Success;
        if (counted_[index] == Uncounted) {
            uint64* counter = &state_.failed;
            counted_[index] = CountedFailed;
            if (success) {
                counter = &state_.completed;
                counted_[index] = CountedCompleted;
            } else if (status == ShaderCompileStatus::Cancelled) {
                counter = &state_.cancelled;
                counted_[index] = CountedCancelled;
            }

            (void)AtomicFetchAdd(counter, 1u);
            (void)final_.FetchAdd<MemoryOrder::AcquireRelease>(1u);
            Report();
        } else if (counted_[index] == CountedCompleted && !success) {
            counted_[index] = CountedFailed;
            (void)AtomicFetchSub(&state_.completed, 1u);
            (void)AtomicFetchAdd(&state_.failed, 1u);
        }
    }

    // 아직 끝나지 않은 job을 모두 취소로 끝낸다(token 취소 — Compile은 Cancelled를 돌려준다).
    void CancelRemaining() noexcept {
        for (usize index = 0; index < out_.Size(); ++index) {
            if (counted_[index] == Uncounted) {
                tokenCancelled_ = true;
                Fail(index, ShaderCompileStatus::Cancelled, CancelledJobMessage);
            }
        }
    }

    // job 칸에 실패 상태와 진단만 쓴다(세지 않는다 — 병렬 준비가 쓴다, 16.6절 SSD94).
    void MarkFailed(usize index, ShaderCompileStatus status, StringView message,
                    StringView detail = StringView()) noexcept {
        ShaderCompileJobResult& result = out_[index];
        result.status = status;
        result.values.Reset();
        result.diagnostics.Clear();
        (void)(AppendText(result.diagnostics, message) &&
               (detail.IsEmpty() ||
                (AppendText(result.diagnostics, ": ") && AppendText(result.diagnostics, detail))));
    }

    // job을 실패로 끝낸다(진단을 바꾸고 바로 센다).
    void Fail(usize index, ShaderCompileStatus status, StringView message,
              StringView detail = StringView()) noexcept {
        MarkFailed(index, status, message, detail);
        Count(index);
    }

    // 모든 job을 준비한다(16.6절 SSD94). scheduler가 있으면 ParallelFor로 나누고, 병렬 구간은 job
    // 칸만 쓴다. 실패 계수와 진행 sink는 루프 뒤 호출 스레드가 job 순서대로 한다. 취소로 준비하지
    // 못한 job은 세지 않은 채 남고 CancelRemaining이 끝낸다.
    Result<void> PrepareAll() noexcept {
        const usize count = jobs_.Size();
        Array<uint8> prepared(state_.allocator);
        if (!prepared.TryResize(count)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        // system 도구 조회는 채널 하나를 쓰므로 병렬 구간 앞에서 한 번 한다.
        toolsReady_ = true;
        for (const ShaderCompileJob& job : jobs_) {
            if (job.format != nullptr && HasSystemTool(job.format->definition)) {
                toolsReady_ = QueryTools();
                break;
            }
        }

        auto body = [&](usize begin, usize end) noexcept {
            for (usize index = begin; index < end; ++index) {
                if (control_.cancel.IsCancellationRequested()) {
                    return;
                }

                Prepare(index);
                prepared[index] = 1;
            }
        };

        if (config_.scheduler != nullptr) {
            if (auto ran = ParallelFor(*config_.scheduler, state_.allocator, count, body); !ran) {
                return ran;
            }
        } else {
            body(0, count);
        }

        for (usize index = 0; index < count; ++index) {
            if (prepared[index] != 0 && out_[index].status != ShaderCompileStatus::Success) {
                Count(index);
            }
        }

        if (control_.cancel.IsCancellationRequested()) {
            CancelRemaining();
        }

        return Result<void>::Success();
    }

    // 정의 조립·전처리·키다. 여러 스레드에서 서로 다른 index로 동시에 불린다(job 칸만 쓴다 —
    // 16.6절 SSD94). 실패는 MarkFailed로 기록만 하고 PrepareAll이 센다.
    void Prepare(usize index) noexcept {
        const ShaderCompileJob& job = jobs_[index];
        ShaderCompileJobResult& result = out_[index];
        if (job.format == nullptr || job.entryPoint.IsEmpty()) {
            MarkFailed(index, ShaderCompileStatus::InvalidJob,
                       "shader job has no format or entry point");
            return;
        }

        if (job.testHook != ShaderWorkerJobKind::Compile && !config_.testHooks) {
            MarkFailed(index, ShaderCompileStatus::InvalidJob,
                       "test hook jobs need a test hook manager");
            return;
        }

        JobSource source(state_.allocator);
        if (const ShaderSourceStatus built = source.Make(job); !built) {
            MarkFailed(index, ShaderCompileStatus::InvalidJob, StringView(built.message));
            return;
        }

        const ShaderSourceStatus preprocessed = Preprocess(job, source, result.preprocessed);
        if (!preprocessed) {
            char location[MaxShaderVirtualPathBytes + 64];
            snprintf(location, sizeof(location), "%s:%u: %s", preprocessed.path, preprocessed.line,
                     ShaderSourceErrorName(preprocessed.code));
            MarkFailed(index, ShaderCompileStatus::PreprocessError, StringView(location),
                       StringView(preprocessed.message));
            return;
        }

        const char* layoutReason = nullptr;
        if (!ValidateShaderParameterLayouts(job.parameterLayouts, &layoutReason)) {
            MarkFailed(index, ShaderCompileStatus::InvalidJob, "shader parameter layout is invalid",
                       StringView(layoutReason));
            return;
        }

        if (HasSystemTool(job.format->definition) && !toolsReady_) {
            MarkFailed(index, ShaderCompileStatus::ToolError, "shader tool query failed");
            return;
        }

        ShaderJobKeyInput input;
        input.projectGeneration =
            config_.cache != nullptr ? config_.cache->ProjectGeneration() : Guid{};
        input.format = &job.format->definition;
        input.systemTools = state_.systemTools.View();
        input.stage = job.stage;
        input.entry = job.entryPoint;
        input.requiredFeatures = job.requiredFeatures;
        result.sourceHash = HashText(result.preprocessed.text);
        result.sourceBytes = result.preprocessed.text.ByteCount();
        input.preprocessedHash = result.sourceHash;
        input.options = &job.options;
        input.statistics = job.statistics;
        input.reflection = config_.reflection;
        const ContentHash layoutSignature = ShaderParameterLayoutSignature(job.parameterLayouts);
        input.layoutSignature = job.parameterLayouts.IsEmpty() ? nullptr : &layoutSignature;
        auto key = BuildShaderJobKey(input);
        if (!key) {
            MarkFailed(index,
                       key.Error() == ErrorCode::UnsupportedCapability
                           ? ShaderCompileStatus::UnsupportedCapability
                           : ShaderCompileStatus::InvalidJob,
                       key.Error() == ErrorCode::UnsupportedCapability
                           ? StringView("this host cannot produce the shader format")
                           : StringView("shader job key inputs are invalid"),
                       job.format->definition.Id());
            return;
        }

        result.key = key.Value();
        result.hasKey = true;
        result.status = ShaderCompileStatus::Success;
        Retain(result);
    }

    // 이 job의 출력 꼴이다(16.10절 SSD124). 디버그 심볼은 원래 파일과 줄을 가리켜야 한다.
    ShaderSourceLayout LayoutOf(const ShaderCompileJob& job) const noexcept {
        return job.options.debugSymbols ? ShaderSourceLayout::SourceLines : config_.sourceLayout;
    }

    ShaderSourceStatus Preprocess(const ShaderCompileJob& job, const JobSource& source,
                                  PreprocessedShader& out) noexcept {
        return PreprocessShader(*config_.tree, job.entryPath, source.defines.Defines(), out,
                                ShaderPreprocessLimits{}, source.Includes(), &sources_,
                                LayoutOf(job));
    }

    // 전처리한 글을 들고 있을지 정한다(16.10절). 상한을 넘기면 글을 버리고, 컴파일해야 할 때
    // RestoreText가 다시 만든다. 어느 job이 글을 버리는지는 실행 순서에 달렸지만 결과는 같다.
    void Retain(ShaderCompileJobResult& result) noexcept {
        const uint64 bytes = static_cast<uint64>(result.sourceBytes);
        const uint64 before = retainedBytes_.FetchAdd<MemoryOrder::Relaxed>(bytes);
        if (before + bytes > static_cast<uint64>(config_.maxRetainedSourceBytes)) {
            (void)retainedBytes_.FetchSub<MemoryOrder::Relaxed>(bytes);
            ReleaseText(result.preprocessed.text);
        }
    }

    // 버린 글을 out에 다시 만든다. 실패하면 job을 실패로 끝내고 false다.
    bool RestoreText(usize index, PreprocessedShader& out) noexcept {
        const ShaderCompileJob& job = jobs_[index];
        JobSource source(state_.allocator);
        if (const ShaderSourceStatus built = source.Make(job); !built) {
            Fail(index, ShaderCompileStatus::InvalidJob, StringView(built.message));
            return false;
        }

        if (const ShaderSourceStatus again = Preprocess(job, source, out); !again) {
            if (again.code == ShaderSourceError::OutOfMemory) {
                Fail(index, ShaderCompileStatus::ToolError, "out of memory");
                return false;
            }

            Fail(index, ShaderCompileStatus::PreprocessError, ChangedSourceMessage,
                 StringView(again.message));
            return false;
        }

        if (HashText(out.text) != out_[index].sourceHash) {
            Fail(index, ShaderCompileStatus::PreprocessError, ChangedSourceMessage, job.entryPath);
            return false;
        }

        return true;
    }

    // 워커의 진단을 out에 복사하고 위치를 원래 파일·줄·열로 되돌린다(16.10절 SSD125). 메모리가
    // 모자라 되돌리지 못하면 워커가 준 글 그대로다. 복사도 못 하면 false다.
    bool CopyDiagnostics(usize index, StringView diagnostics, String& out) noexcept {
        if (!out.TryAssign(diagnostics)) {
            return false;
        }

        if (!HasCompactShaderLocations(diagnostics)) {
            return true;
        }

        const ShaderCompileJob& job = jobs_[index];
        JobSource made(state_.allocator);
        if (!made.Make(job)) {
            return true;
        }

        ShaderLocationSource source;
        source.tree = config_.tree;
        source.entryPath = job.entryPath;
        source.defines = made.defines.Defines();
        source.generated = made.Includes();
        source.textHash = out_[index].sourceHash;
        source.cache = &sources_;
        (void)RestoreShaderLocations(source, out);
        return true;
    }

    // system 도구 지문을 워커 하나에 묻는다(세션에 한 번 — SC11).
    bool QueryTools() noexcept {
        if (state_.queried) {
            return true;
        }

        ShaderWorkerRequest request(state_.allocator);
        request.kind = ShaderWorkerRequestKind::ToolQuery;
        Array<uint8> bytes(state_.allocator);
        ShaderWorkerBatchResult result(state_.allocator);
        if (!MakeShaderWorkerHeader({}, request.header) ||
            !EncodeShaderWorkerRequest(request, bytes) || state_.channels.IsEmpty()) {
            return false;
        }

        // 공유 큐를 거친다(어느 채널이 답해도 같다).
        state_.channels[0]->Run(bytes.View(), result);
        if (result.outcome != ShaderWorkerBatchOutcome::Completed) {
            return false;
        }

        for (const ShaderWorkerSystemTool& tool : result.response.systemTools) {
            if (!tool.found) {
                continue;
            }

            auto name = state_.systemNames.TryEmplaceBack(state_.allocator);
            auto version = state_.systemVersions.TryEmplaceBack(state_.allocator);
            if (!name || !version || !name.Value()->TryAssign(tool.name.View()) ||
                !version.Value()->TryAssign(tool.version.View())) {
                return false;
            }
        }

        // 문자열이 다 자란 뒤 view를 만든다.
        usize found = 0;
        for (const ShaderWorkerSystemTool& tool : result.response.systemTools) {
            if (!tool.found) {
                continue;
            }

            ShaderSystemToolFingerprint fingerprint;
            fingerprint.name = state_.systemNames[found].View();
            fingerprint.version = state_.systemVersions[found].View();
            for (usize index = 0; index < ShaderSystemToolExecutables; ++index) {
                fingerprint.executables[index] = tool.executables[index];
            }

            if (!state_.systemTools.TryPushBack(fingerprint)) {
                return false;
            }

            ++found;
        }

        state_.queried = true;
        return true;
    }

    void UseHit(usize index, const NuggetCacheGetResult& got) noexcept {
        Array<NuggetValue> values(state_.allocator);
        for (const NuggetValue& value : got.values) {
            auto copy = values.TryEmplaceBack(state_.allocator);
            if (!copy || !copy.Value()->bytes.TryAppend(value.bytes.View())) {
                Fail(index, ShaderCompileStatus::CacheFailed, "out of memory");
                return;
            }

            copy.Value()->id = value.id;
        }

        ShaderCompileJobResult& result = out_[index];
        if (!MoveShaderValuesFromNugget(values, result.values)) {
            (void)AtomicFetchAdd(&state_.corruptHits, 1u);
            Recompile(index);
            return;
        }

        result.cacheHit = true;
        (void)AtomicFetchAdd(&state_.cacheHits, 1u);
        Count(index);
    }

    void Classify(usize index, const NuggetCacheGetResult& got) noexcept {
        const bool required = config_.cache->IsRequired();
        switch (ClassifyShaderNuggetGet(got, required)) {
        case ShaderNuggetAction::UseHit:
            UseHit(index, got);
            return;
        case ShaderNuggetAction::Cancel:
            Fail(index, ShaderCompileStatus::Cancelled, "the nugget cache was shut down");
            return;
        case ShaderNuggetAction::Fail:
            Fail(index, ShaderCompileStatus::CacheFailed, "the required nugget cache failed");
            return;
        case ShaderNuggetAction::Recompile:
            break;
        }

        if (got.status == NuggetStatus::Hit || got.status == NuggetStatus::Corrupt) {
            (void)AtomicFetchAdd(&state_.corruptHits, 1u);
        }

        if (got.failed) {
            (void)AppendText(out_[index].diagnostics,
                             "nugget cache unavailable; compiled without it\n");
        }

        Recompile(index);
    }

    // 다시 컴파일할 job으로 둔다. 할당 실패면 그 job을 실패로 끝낸다(값 없는 성공으로 남기지 않는다
    // — 16.4절 SSD84).
    void Recompile(usize index) noexcept {
        if (!pending_.TryPushBack(index)) {
            Fail(index, ShaderCompileStatus::ToolError, "out of memory");
        }
    }

    // 너겟 일괄 조회다(값 선택 없이 Record 전체 — 10절).
    Result<void> LookUp() noexcept {
        Array<usize> keyed(state_.allocator);
        for (usize index = 0; index < out_.Size(); ++index) {
            if (out_[index].status == ShaderCompileStatus::Success && out_[index].hasKey &&
                !keyed.TryPushBack(index)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        if (config_.cache == nullptr) {
            return pending_.TryAppend(keyed.View());
        }

        if (!asynchronous_ || config_.scheduler == nullptr) {
            for (const usize index : keyed) {
                LookUpNow(index);
            }

            return Result<void>::Success();
        }

        const Span<const usize> all = keyed.View();
        for (usize start = 0; start < all.Size();) {
            const usize left = all.Size() - start;
            const usize count = left < ShaderNuggetRequestItems ? left : ShaderNuggetRequestItems;
            if (auto looked = LookUpPart(all.Slice(start, count)); !looked) {
                return looked;
            }

            start += count;
        }

        return Result<void>::Success();
    }

    // job 하나를 호출 스레드에서 조회한다.
    void LookUpNow(usize index) noexcept {
        NuggetCacheGet get;
        get.bucket = NuggetBucketShader;
        get.key = out_[index].key;
        Classify(index, config_.cache->Get(get));
    }

    // 일괄 요청 하나로 조회한다. scheduler가 받지 못한 항목(Dropped)은 조회하지 않은 것이지 캐시에
    // 없는 것이 아니므로, 이 스레드가 직접 조회한다(10절 개정 90).
    Result<void> LookUpPart(Span<const usize> part) noexcept {
        Array<NuggetGetItem> items(state_.allocator);
        for (const usize index : part) {
            NuggetGetItem item;
            item.bucket = NuggetBucketShader;
            item.key = out_[index].key;
            if (!items.TryPushBack(item)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        NuggetGetRequest request(state_.allocator);
        if (auto started = request.Start(*config_.cache, items.View(), *config_.scheduler);
            !started) {
            return started;
        }

        (void)request.Handle().Wait();
        auto results = request.Results();
        if (!results) {
            return Result<void>::Failure(results.Error());
        }

        for (usize item = 0; item < part.Size(); ++item) {
            const NuggetCacheGetResult& got = results.Value()[item];
            if (got.status == NuggetStatus::Dropped) {
                LookUpNow(part[item]);
            } else {
                Classify(part[item], got);
            }
        }

        return Result<void>::Success();
    }

    // 미적중을 묶음으로 나눠(PlanShaderBatches — 16.4절 SSD82) 공유 큐에 맡기고 기다린다.
    Result<void> CompileMisses() noexcept {
        Allocator& allocator = state_.allocator;
        Array<usize> sourceBytes(allocator);
        Array<usize> order(allocator);
        Array<usize> orderedBytes(allocator);
        Array<uint32> sizes(allocator);
        for (const usize index : pending_) {
            if (!sourceBytes.TryPushBack(out_[index].sourceBytes)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        if (auto ordered = OrderShaderJobs(sourceBytes.View(), order); !ordered) {
            return ordered;
        }

        for (const usize position : order) {
            if (!orderedBytes.TryPushBack(sourceBytes[position])) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        if (auto planned =
                PlanShaderBatches(orderedBytes.View(), static_cast<uint32>(state_.channels.Size()),
                                  config_.maxBatchJobs, config_.maxBatchSourceBytes, sizes);
            !planned) {
            return planned;
        }

        usize cursor = 0;
        for (const uint32 size : sizes) {
            auto memory = allocator.Allocate(sizeof(Batch), alignof(Batch));
            if (!memory) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            Batch* batch = ::new (memory.Value()) Batch(allocator);
            if (!batches_.TryPushBack(batch)) {
                Destroy(batch);
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            for (uint32 item = 0; item < size; ++item) {
                if (!batch->jobs.TryPushBack(pending_[order[cursor++]])) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }
        }

        Result<void> ran = RunBatches();
        return ran ? CountDuplicates() : Move(ran);
    }

    // 묶음을 앞에서부터 맡기고 끝나는 대로 정산한다. 요청은 전처리한 글의 사본이므로 맡긴 요청의
    // 합을 maxRetainedSourceBytes로 막는다(적어도 하나는 맡긴다). 요청을 만들지 못하면 더 맡기지
    // 않고, 이미 맡긴 묶음을 모두 받은 뒤 그 오류를 돌려준다.
    Result<void> RunBatches() noexcept {
        Result<void> outcome = Result<void>::Success();
        Array<ShaderWorkerTicket*> tickets(state_.allocator);
        usize next = 0;
        usize posted = 0;
        usize postedBytes = 0;
        while (true) {
            tickets.Clear();
            while (outcome && next < batches_.Size() &&
                   (posted == 0 || postedBytes < config_.maxRetainedSourceBytes)) {
                Batch& batch = *batches_[next++];
                if (control_.cancel.IsCancellationRequested()) {
                    CancelBatch(batch);
                    continue;
                }

                if (auto built = BuildRequest(batch); !built) {
                    outcome = Move(built);
                    break;
                }

                // 모든 job이 다시 전처리하다 실패했다.
                if (batch.jobs.IsEmpty()) {
                    continue;
                }

                batch.ticket.request = batch.request.View();
                batch.ticket.out = &batch.result;
                batch.ticket.progress.job = &ProvisionalJob;
                batch.ticket.progress.dropped = &ProvisionalDropped;
                batch.ticket.progress.context = this;
                batch.ticket.cancel = control_.cancel;
                batch.ticket.completions = &completions_;
                if (auto added = tickets.TryPushBack(&batch.ticket); !added) {
                    outcome = Move(added);
                    break;
                }

                ++posted;
                postedBytes += batch.request.Size();
            }

            // 한꺼번에 맡긴다. 빈 채널이 앞에서부터 가져간다.
            if (!tickets.IsEmpty()) {
                (void)AtomicFetchAdd(&state_.batches, static_cast<uint64>(tickets.Size()));
                state_.queue.Post(tickets.View());
            }

            if (posted == 0) {
                return outcome;
            }

            CollectFinished(posted, postedBytes);
        }
    }

    // 키가 같아 한 번만 컴파일해도 되었던 job의 수와 워커 시간을 센다(16.8절 SSD116의 측정). 시험
    // hook job은 종류가 키에 들지 않아 뺀다.
    Result<void> CountDuplicates() noexcept {
        HashSet<ContentHash, SeededHash<ContentHash>> keys(state_.allocator);
        for (const usize index : pending_) {
            if (jobs_[index].testHook != ShaderWorkerJobKind::Compile) {
                continue;
            }

            auto added = keys.Add(out_[index].key);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            if (added.Value() == InsertOutcome::AlreadyPresent) {
                (void)AtomicFetchAdd(&state_.duplicates, 1u);
                (void)AtomicFetchAdd(&state_.duplicateNanoseconds, out_[index].compileNanoseconds);
            }
        }

        return Result<void>::Success();
    }

    // 지금까지 끝난 묶음을 기다려 정산하고 그 결과를 바로 게시한다(16.7절 SSD110). 게시하는 동안
    // 끝난 묶음은 다음 차례에 한꺼번에 받는다. 취소 뒤에도 이미 성공한 결과는 게시한다(내용 주소
    // 너겟이라 맞는 값이다).
    void CollectFinished(usize& posted, usize& postedBytes) noexcept {
        ShaderWorkerTicket* ticket = completions_.Take();
        while (ticket != nullptr) {
            ShaderWorkerTicket* const next = ticket->next;
            // 채널 스레드가 묶음과 목록에서 손을 뗄 때까지 기다린다.
            ShaderWorkerChannel::Wait(*ticket);
            Batch& batch = *static_cast<BatchTicket*>(ticket)->batch;
            // 잠정 값을 실제 결과로 바꾼다(진행 보고 10.3절).
            const uint64 reported = static_cast<uint64>(batch.result.reportedJobs);
            (void)AtomicFetchSub(&state_.provisional, reported);
            (void)provisional_.FetchSub<MemoryOrder::AcquireRelease>(reported);
            Collect(batch);
            --posted;
            postedBytes -= batch.request.Size();
            // 요청과 워커의 답은 더 쓰지 않는다(값은 job 결과로 옮겼다). 채널 스레드가 ticket의
            // 완료 event에서 아직 나오는 중일 수 있어 묶음 자체는 Session이 끝날 때 없앤다.
            batch.request = Array<uint8>(state_.allocator);
            batch.result = ShaderWorkerBatchResult(state_.allocator);
            ticket = next;
        }

        Publish();
    }

    // 맡기지 않은 묶음의 job을 취소로 끝낸다.
    void CancelBatch(const Batch& batch) noexcept {
        for (const usize index : batch.jobs) {
            tokenCancelled_ = true;
            Fail(index, ShaderCompileStatus::Cancelled, CancelledJobMessage);
        }
    }

    void Destroy(Batch* batch) noexcept {
        batch->~Batch();
        (void)state_.allocator.Deallocate(batch);
    }

    // 묶음의 워커 요청을 만든다. 버린 글을 다시 만들지 못한 job은 실패로 끝내고 묶음에서 뺀다.
    Result<void> BuildRequest(Batch& batch) noexcept {
        Allocator& allocator = state_.allocator;
        ShaderWorkerRequest request(allocator);
        request.kind = ShaderWorkerRequestKind::Compile;
        Array<const ShaderFormatDefinition*> formats(allocator);
        Array<usize> kept(allocator);
        for (const usize index : batch.jobs) {
            const ShaderCompileJob& job = jobs_[index];
            PreprocessedShader again(allocator);
            const String* text = &out_[index].preprocessed.text;
            if (text->IsEmpty() && out_[index].sourceBytes != 0) {
                if (!RestoreText(index, again)) {
                    continue;
                }

                text = &again.text;
            }

            if (!kept.TryPushBack(index)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            bool known = false;
            for (const ShaderFormatDefinition* format : formats) {
                known = known || format == &job.format->definition;
            }

            if (!known) {
                auto format = request.formats.TryEmplaceBack(allocator);
                if (!formats.TryPushBack(&job.format->definition) || !format ||
                    !format.Value()->id.TryAssign(job.format->definition.Id()) ||
                    !format.Value()->bytes.TryAppend(job.format->bytes.View())) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }

            auto item = request.jobs.TryEmplaceBack(allocator);
            if (!item) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            ShaderWorkerJob& worker = *item.Value();
            worker.kind = job.testHook;
            worker.key = out_[index].key;
            worker.stage = job.stage;
            worker.requiredFeatures = job.requiredFeatures;
            worker.options.hlsl2021 = job.options.hlsl2021;
            worker.options.optimization = static_cast<uint8>(job.options.optimization);
            worker.options.debugSymbols = job.options.debugSymbols;
            worker.options.matrixLayout = static_cast<uint8>(job.options.matrixLayout);
            worker.options.warningsAsErrors = job.options.warningsAsErrors;
            worker.statistics = job.statistics;
            if (!worker.formatId.TryAssign(job.format->definition.Id()) ||
                !worker.entry.TryAssign(job.entryPoint) || !worker.source.TryAssign(text->View())) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            // 레이아웃 표 정규 byte다(Prepare가 검사했다 — SSD31).
            if (!job.parameterLayouts.IsEmpty()) {
                if (auto encoded =
                        EncodeShaderParameterLayouts(job.parameterLayouts, worker.layout);
                    !encoded) {
                    return encoded;
                }
            }
        }

        batch.jobs = Move(kept);
        if (batch.jobs.IsEmpty()) {
            return Result<void>::Success();
        }

        if (auto header = MakeShaderWorkerHeader(formats.View(), request.header); !header) {
            return header;
        }

        return EncodeShaderWorkerRequest(request, batch.request);
    }

    void Collect(Batch& batch) noexcept {
        const ShaderWorkerBatchResult& result = batch.result;
        if (result.outcome == ShaderWorkerBatchOutcome::Cancelled) {
            for (const usize index : batch.jobs) {
                tokenCancelled_ = true;
                Fail(index, ShaderCompileStatus::Cancelled, CancelledJobMessage);
            }

            return;
        }

        if (result.outcome != ShaderWorkerBatchOutcome::Completed ||
            result.response.jobs.Size() != batch.jobs.Size()) {
            char detail[96];
            snprintf(detail, sizeof(detail), "%s, exit kind %u code %u",
                     ShaderWorkerBatchOutcomeName(result.outcome),
                     static_cast<unsigned>(result.exit.kind), result.exit.code);
            for (const usize index : batch.jobs) {
                Fail(index, ShaderCompileStatus::WorkerFailed, result.diagnostics.View(),
                     StringView(detail));
            }

            return;
        }

        LogRecovered(batch);
        for (usize item = 0; item < batch.jobs.Size(); ++item) {
            const usize index = batch.jobs[item];
            if (const ShaderWorkerJobFailure* failure = FailureOf(result, item)) {
                char detail[WorkerFailureDetailBytes];
                const ShaderCompileJob& failed = jobs_[index];
                const StringView format = failed.format->definition.Id();
                // 길면 snprintf가 끝을 잘라 준다(이름이 먼저 온다).
                snprintf(detail, sizeof(detail),
                         "while compiling %.*s for %.*s, exit kind %u code %u",
                         static_cast<int>(failed.entryPoint.ByteCount()), failed.entryPoint.Data(),
                         static_cast<int>(format.ByteCount()), format.Data(),
                         static_cast<unsigned>(failure->exit.kind), failure->exit.code);
                Fail(index, ShaderCompileStatus::WorkerFailed, failure->diagnostics.View(),
                     StringView(detail));
                continue;
            }

            const ShaderWorkerJobResult& job = result.response.jobs[item];
            out_[index].compileNanoseconds = job.compileNanoseconds;
            String diagnostics(state_.allocator);
            if (!CopyDiagnostics(index, job.diagnostics.View(), diagnostics)) {
                Fail(index, ShaderCompileStatus::ToolError, "out of memory");
                continue;
            }

            if (job.status != ShaderWorkerJobStatus::Success) {
                Fail(index, StatusOf(job.status), diagnostics.View());
                continue;
            }

            ShaderCompileJobResult& out = out_[index];
            out.values.Reset();
            bool hasCode = false;
            for (const ShaderWorkerValue& value : job.values) {
                Array<uint8> bytes(state_.allocator);
                if (value.id >= ShaderNuggetValueCount || !bytes.TryAppend(value.bytes.View())) {
                    hasCode = false;
                    break;
                }

                hasCode = hasCode || value.id == static_cast<uint32>(ShaderNuggetValue::Code);
                out.values.Set(static_cast<ShaderNuggetValue>(value.id), Move(bytes));
            }

            if (!hasCode) {
                Fail(index, ShaderCompileStatus::ToolError, "the worker result has no code value");
                continue;
            }

            // 성공 job의 경고(16.4절 SSD79)를 너겟 메모 뒤에 둔다.
            if (!AppendText(out.diagnostics, diagnostics.View())) {
                Fail(index, ShaderCompileStatus::ToolError, "out of memory");
                continue;
            }

            if (!publish_.TryPushBack(index)) {
                Fail(index, ShaderCompileStatus::ToolError, "out of memory");
                continue;
            }

            Count(index);
        }
    }

    // 혼자 다시 해도 워커가 죽은 job이면 그 실패다.
    static const ShaderWorkerJobFailure* FailureOf(const ShaderWorkerBatchResult& result,
                                                   usize item) noexcept {
        for (const ShaderWorkerJobFailure& failure : result.failures) {
            if (failure.job == item) {
                return &failure;
            }
        }

        return nullptr;
    }

    // 묶음에서는 워커가 죽고 혼자서는 성공한 job을 알린다(16.8절 SSD114). 앞 job이 망가뜨린 메모리
    // 때문에 죽었을 수 있으므로 묶음에 든 이름을 순서대로 적는다.
    void LogRecovered(const Batch& batch) const noexcept {
        for (const uint32 item : batch.result.recovered) {
            String names(state_.allocator);
            for (const usize index : batch.jobs) {
                if ((!names.IsEmpty() && !names.TryAppend(", ")) ||
                    !names.TryAppend(jobs_[index].entryPoint)) {
                    break;
                }
            }

            const ShaderCompileJob& job = jobs_[batch.jobs[item]];
            Log::Warning(LogShaderCompileManager,
                         "ShaderCompileWorker ended while compiling {Shader} for {Format}; the "
                         "retry succeeded. Shaders in the batch: {Names}",
                         job.entryPoint, job.format->definition.Id(), names.View());
        }
    }

    // 게시하지 못한 결과를 센다(16.4절 SSD84 — 다음 실행이 다시 컴파일한다): job마다 진단, required
    // 캐시면 job 실패다. Warning은 Compile 끝에 한 번이다.
    void PublishFailed(Span<const usize> part, ErrorCode error) noexcept {
        for (const usize index : part) {
            Unstored(index, error);
            if (config_.cache->IsRequired()) {
                Fail(index, ShaderCompileStatus::CacheFailed,
                     "the required nugget cache failed to store", ErrorCodeName(error));
            } else {
                (void)AppendText(out_[index].diagnostics,
                                 "nugget cache store failed; the result is not cached\n");
            }
        }
    }

    // 저장하지 못한 결과 하나를 센다. 오류는 job 번호가 가장 작은 실패의 것을 남긴다(끝난 순서에
    // 따라 로그가 달라지지 않게 — 16.7절 SSD110).
    void Unstored(usize index, ErrorCode error) noexcept {
        if (unstored_ == 0 || index < unstoredJob_) {
            unstoredJob_ = index;
            unstoredError_ = error;
        }

        ++unstored_;
    }

    void LogUnstored() const noexcept {
        Log::Warning(LogShaderCompileManager,
                     "{Count} compiled shader(s) could not be stored in the nugget cache ({Error})",
                     static_cast<uint64>(unstored_), ErrorCodeName(unstoredError_));
    }

    // 마지막 게시 뒤에 모인 결과를 게시한다. 일괄 요청 하나의 항목 수를 ShaderNuggetRequestItems로
    // 막는다.
    void Publish() noexcept {
        if (config_.cache == nullptr || publish_.IsEmpty()) {
            return;
        }

        const uint64 start = platform::MonotonicNanoseconds();
        PublishAll();
        if (config_.hooks.stored != nullptr) {
            config_.hooks.stored(config_.hooks.context, publish_.Size());
        }

        publish_.Clear();
        const uint64 elapsed = platform::MonotonicNanoseconds() - start;
        publishing_ += elapsed;
        (void)AtomicFetchAdd(&state_.publishNanoseconds, elapsed);
    }

    void PublishAll() noexcept {
        const Span<const usize> all = publish_.View();
        for (usize start = 0; start < all.Size();) {
            const usize left = all.Size() - start;
            const usize count = left < ShaderNuggetRequestItems ? left : ShaderNuggetRequestItems;
            PublishPart(all.Slice(start, count));
            start += count;
        }
    }

    // index job의 결과 사본을 Put 값으로 만든다(값은 결과에 남긴다 — Put이 값을 옮겨 간다).
    Result<void> CopyValuesForPut(usize index, Array<NuggetValue>& out) noexcept {
        ShaderJobValues copy(state_.allocator);
        const ShaderJobValues& values = out_[index].values;
        for (uint32 id = 0; id < ShaderNuggetValueCount; ++id) {
            const auto value = static_cast<ShaderNuggetValue>(id);
            if (!values.Has(value)) {
                continue;
            }

            Array<uint8> bytes(state_.allocator);
            if (auto appended = bytes.TryAppend(values.Part(value).View()); !appended) {
                return appended;
            }

            copy.Set(value, Move(bytes));
        }

        return MoveShaderValuesToNugget(copy, out);
    }

    // job 하나를 호출 스레드에서 게시한다.
    void PublishNow(usize index) noexcept {
        Array<NuggetValue> values(state_.allocator);
        if (auto copied = CopyValuesForPut(index, values); !copied) {
            PublishFailed(Span<const usize>(&index, 1), copied.Error());
            return;
        }

        NuggetCachePut put;
        put.bucket = NuggetBucketShader;
        put.key = out_[index].key;
        put.values = values.View();
        Published(index, config_.cache->Put(put));
    }

    // 일괄 요청 하나로 게시한다. scheduler가 받지 못한 항목(Dropped)은 이 스레드가 직접 게시한다
    // (10절 개정 90).
    void PublishPart(Span<const usize> part) noexcept {
        if (!asynchronous_ || config_.scheduler == nullptr) {
            for (const usize index : part) {
                PublishNow(index);
            }

            return;
        }

        Allocator& allocator = state_.allocator;
        Array<NuggetPutItem> items(allocator);
        for (const usize index : part) {
            auto item = items.TryEmplaceBack(allocator);
            if (!item) {
                PublishFailed(part, ErrorCode::OutOfMemory);
                return;
            }

            item.Value()->bucket = NuggetBucketShader;
            item.Value()->key = out_[index].key;
            if (auto copied = CopyValuesForPut(index, item.Value()->values); !copied) {
                PublishFailed(part, copied.Error());
                return;
            }
        }

        NuggetPutRequest request(allocator);
        if (auto started = request.Start(*config_.cache, items.View(), *config_.scheduler);
            !started) {
            PublishFailed(part, started.Error());
            return;
        }

        (void)request.Handle().Wait();
        auto results = request.Results();
        if (!results) {
            PublishFailed(part, results.Error());
            return;
        }

        for (usize item = 0; item < part.Size(); ++item) {
            const NuggetCachePutResult& put = results.Value()[item];
            if (put.status == NuggetStatus::Dropped && !put.failed) {
                PublishNow(part[item]);
            } else {
                Published(part[item], put);
            }
        }
    }

    void Published(usize index, const NuggetCachePutResult& result) noexcept {
        if (result.status == NuggetStatus::Conflict) {
            // 결정성 위반이다: 통계와 진단을 남기고 이번 결과를 쓴다(10절).
            (void)AtomicFetchAdd(&state_.conflicts, 1u);
            (void)AppendText(out_[index].diagnostics,
                             "nugget conflict: the same key produced different shader bytes\n");
        }

        // 저장하지 못한 결과는 다음 실행이 다시 컴파일한다 — 수를 모아 Compile 끝에 한 번 알린다.
        if (result.failed ||
            (result.status == NuggetStatus::Dropped && result.error != ErrorCode::None)) {
            Unstored(index, result.error);
        }

        if (result.failed && config_.cache->IsRequired()) {
            Fail(index, ShaderCompileStatus::CacheFailed,
                 "the required nugget cache failed to store");
        }
    }

    ShaderCompileManager::State& state_;
    const ShaderCompileManagerConfig& config_;
    Span<const ShaderCompileJob> jobs_;
    Array<ShaderCompileJobResult>& out_;
    bool asynchronous_;
    const ShaderCompileControl& control_;
    usize sinkCount_ = 0;
    // 이 Compile의 원문 캐시다(16.6절 SSD98, 16.10절 SSD123). 끝날 때까지 살아 있으므로, 버린 글을
    // 다시 만들거나 진단의 위치를 되돌릴 때 그사이 고친 파일을 읽지 않는다.
    ShaderSourceCache sources_;
    // 지금 들고 있는 전처리한 글의 byte 합이다.
    platform::Atomic<uint64> retainedBytes_{0};
    Array<usize> pending_;
    Array<Batch*> batches_;
    // 끝난 묶음의 목록이다(채널 스레드가 넣고 Compile을 부른 스레드가 받는다).
    ShaderWorkerCompletions completions_;
    // 정산했고 아직 게시하지 않은 job과 지금까지 게시에 쓴 시간이다.
    Array<usize> publish_{state_.allocator};
    uint64 publishing_ = 0;
    // 저장하지 못한 결과 수와, 그 가운데 번호가 가장 작은 job과 그 오류다(LogUnstored).
    usize unstored_ = 0;
    usize unstoredJob_ = 0;
    ErrorCode unstoredError_ = ErrorCode::None;
    Array<uint8> counted_{state_.allocator};
    // 병렬 준비 앞에서 한 system 도구 조회 결과다(그 형식의 job이 없으면 true).
    bool toolsReady_ = true;
    // sink 계수다: 최종 상태를 정한 job 수(조정 스레드가 올림)·잠정 완료(채널 스레드)·보낸 수.
    platform::Atomic<uint64> final_{0};
    platform::Atomic<uint64> provisional_{0};
    platform::Atomic<uint64> reported_{0};
    // token 취소로 끝난 job이 있다(Compile이 Cancelled를 돌려준다).
    bool tokenCancelled_ = false;
};

void ProvisionalJob(void* context, uint32) noexcept {
    static_cast<Session*>(context)->Provisional();
}

void ProvisionalDropped(void* context, uint32 count) noexcept {
    static_cast<Session*>(context)->DropProvisional(count);
}

} // namespace compile_manager_detail

Result<void> ShaderCompileManager::Compile(Span<const ShaderCompileJob> jobs,
                                           Array<ShaderCompileJobResult>& out,
                                           const ShaderCompileControl& control) noexcept {
    if (state_ == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    compile_manager_detail::Session session(*state_, config_, jobs, out, true, control);
    return session.Run();
}

Result<void> ShaderCompileManager::CompileNow(const ShaderCompileJob& job,
                                              ShaderCompileJobResult& out) noexcept {
    if (state_ == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    Array<ShaderCompileJobResult> results(state_->allocator);
    const ShaderCompileControl control;
    compile_manager_detail::Session session(*state_, config_, Span<const ShaderCompileJob>(&job, 1),
                                            results, false, control);
    if (auto ran = session.Run(); !ran) {
        return ran;
    }

    out = Move(results[0]);
    return Result<void>::Success();
}

} // namespace rocks::shader
