#include <NetDiagnostics/NetMetricsWriter.h>

#include "NetDiagnosticsLog.h"
#include "NetMetricsBatch.h"
#include "NetMetricsLog.h"
#include "NetMetricsText.h"

#include <Base/InitializerList.h>
#include <Core/Assert.h>
#include <Core/AtomicFileWrite.h>
#include <Core/FileError.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <Core/Text/String.h>
#include <NetDiagnostics/NetMetrics.h>
#include <NetBase/NetMemory.h>
#include <NetBase/NetStatBlock.h>
#include <NetBase/NetTime.h>
#include <NetSocket/NetSocket.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>

namespace rocks::net {
namespace {

constexpr double SummarySeconds = 60.0;
// 요약 하나는 다 차기 직전에 가장 긴 묶음이 더해질 때 가장 길다. 뒤의 수는 간격을 넘겨 만든 묶음의
// 여유다.
constexpr double SummaryMostSeconds = (SummarySeconds + NetMetricsMaxIntervalMs * 1e-3) * 1.25;

// 간격을 넘겨 만든 묶음의 여유다. NetMetrics가 tick의 자리를 잡는 비와 같다.
constexpr double SampleRoom = 1.25;

} // namespace

// 스레드가 쓰는 것은 모두 여기에 있다. 놓아둔 스레드는 이것과 함께 남는다.
struct NetMetricsWriter::State final : private NetMetricsStatsdSink {
    ~State() noexcept = default;

    static void Run(void* context) noexcept {
        static_cast<State*>(context)->WriteUntilStopped();
    }

    void WriteUntilStopped() noexcept {
        for (Work work = WaitForWork(); work.batch != nullptr || work.writesLevels;
             work = WaitForWork()) {
            if (work.batch != nullptr) {
                Write(*work.batch);
                platform::LockGuard guard(mutex);
                [[maybe_unused]] const bool isKept =
                    static_cast<bool>(free.TryPushBack(work.batch));
            }

            // 묶음을 쓰다 걸려 놓아두었다 풀렸으면 이 명단은 낡았다. 새 서버의 것을 덮지 않는다.
            if (work.writesLevels && !isAbandoned.Load<platform::MemoryOrder::Acquire>() &&
                (WriteLevels() || work.isLast)) {
                levels.Reset();
            }
        }
    }

    struct Work {
        NetMetricsBatch* batch = nullptr;
        // batch 뒤에 levels를 쓴다.
        bool writesLevels = false;
        // 끝내는 중이고 뒤에 남은 것이 없다.
        bool isLast = false;
    };

    // 못 쓴 명단을 다시 쓸 때까지 남은 시간이다. 쥔 명단이 없으면 끝이 없다.
    uint32 MsUntilLevelsRetry() const noexcept {
        if (!levels || levelsRetryMs == platform::InfiniteTimeout) {
            return platform::InfiniteTimeout;
        }

        const uint64 passedMs = (platform::MonotonicNanoseconds() - levelsTriedNs) / NetMsToNs(1);
        return passedMs < levelsRetryMs ? levelsRetryMs - static_cast<uint32>(passedMs) : 0;
    }

    // 쓸 묶음이나 명단이 생기거나, 못 쓴 명단을 다시 쓸 때까지 기다린다. 끝내라고 했고 남은 것이
    // 없거나, 놓아두었으면 할 일이 없다.
    //
    // 못 쓴 명단은 묶음마다가 아니라 levelsRetryMs마다 다시 쓴다. 한 번 실패하는 데 몇 초가 걸리는
    // 경로여도 그 사이에 밀린 묶음이 모두 나간다. 끝낼 때는 묶음을 모두 쓴 뒤에 한 번만 한다.
    Work WaitForWork() noexcept {
        UniquePtr<NetMetricsDocument> replaced; // 잠금 밖에서 없앤다
        platform::LockGuard guard(mutex);
        while (posted.IsEmpty() && !postedLevels && !isStopping && MsUntilLevelsRetry() != 0) {
            (void)changed.Wait(mutex, MsUntilLevelsRetry());
        }

        Work work;
        if (isAbandoned.Load<platform::MemoryOrder::Acquire>()) {
            return work;
        }

        const bool isNew = static_cast<bool>(postedLevels);
        if (isNew) {
            replaced = Move(levels);
            levels = Move(postedLevels);
        }

        if (!posted.IsEmpty()) {
            work.batch = posted[0];
            (void)posted.TryRemoveAt(0);
        }

        work.isLast = isStopping && posted.IsEmpty();
        work.writesLevels =
            levels && (isStopping ? work.isLast : isNew || MsUntilLevelsRetry() == 0);
        return work;
    }

    // levels를 파일로 쓴다. 나중에 다시 해야 하면 거짓이다.
    bool WriteLevels() noexcept {
        levelsText.Clear();
        ErrorCode error = ErrorCode::None;
        bool isHopeless = false;
        if (auto written = levels->Write(levelsText); !written) {
            error = written.Error();
            isHopeless = error != ErrorCode::OutOfMemory;
        } else {
            error = ReplaceLevelsFile();
            // 경로가 파일이 될 수 없다. 링크나 폴더이거나, 이름이 없다.
            isHopeless = error == ErrorCode::InvalidArgument || error == ErrorCode::Unsupported;
        }

        if (error != ErrorCode::None && !isLevelsFailureTold && MayLog()) {
            Log::Warning(LogNet, "The list of levels could not be written to {Path}: {Error}{Next}",
                         levelsPath.View(), ErrorCodeName(error),
                         StringView(isHopeless ? "" : "; it is tried again"));
        }

        isLevelsFailureTold = error != ErrorCode::None;
        levelsTriedNs = platform::MonotonicNanoseconds();
        return error == ErrorCode::None || isHopeless;
    }

    ErrorCode ReplaceLevelsFile() noexcept {
        const StringView text = levelsText.View();
        auto replaced = WriteFileAtomically(
            *files, NetAllocator(), levelsPath.View(),
            Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
        return replaced ? ErrorCode::None : replaced.Error();
    }

    void Write(NetMetricsBatch& batch) noexcept {
        // 줄을 쓰면 값이 정렬되어 tick의 차례를 잃는다.
        samples.Clear();
        const bool hasSamples =
            keepsSamples && static_cast<bool>(WriteNetMetricsSamples(batch, samples));
        FixedStringBuilder line{Span<char>(lineStorage)};
        if (auto written = WriteNetMetricsLine(identity, batch, line); !written) {
            if (MayLog()) {
                Log::Warning(LogNet,
                             "Server metrics {Sequence} could not be written as text: {Error}",
                             batch.sequence, ErrorCodeName(written.Error()));
            }

            return;
        }

        if (MayLog()) {
            Log::Info(LogNetMetrics, "{Metrics}",
                      StringView(line.View().Data(), line.ByteCount() - 1)); // 줄바꿈을 뺀다
        }

        if (socket) {
            WriteNetMetricsStatsd(identity, batch, prefix.View(), *this);
        }

        summary.Add(batch);
        if ((summary.Seconds() >= SummarySeconds || batch.isFinal) && !summary.IsEmpty()) {
            char text[1'024];
            FixedStringBuilder summaryLine{Span<char>(text)};
            summary.Take(identity, summaryLine);
            if (MayLog()) {
                Log::Info(LogNet, "{Summary}", summaryLine.View());
            }
        }

        // 막힐 수 있는 것을 맨 뒤에 둔다.
        if (!filePath.IsEmpty()) {
            // 한 번에 써야 읽는 쪽이 반쯤 된 줄을 보는 일이 드물다.
            const StringView text = line.View();
            fileLine.Clear();
            const bool isJoined = hasSamples &&
                                  fileLine.TryAppend(StringView(
                                      text.Data(), text.ByteCount() - NetMetricsLineEndBytes)) &&
                                  fileLine.TryAppend(samples.View());
            WriteFile(isJoined ? fileLine.View() : text);
        }
    }

    void OnDatagram(StringView text) noexcept override {
        const NetSendDatagram datagram{
            statsd,
            Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount())};
        // 받는 쪽이 없거나 버퍼가 차면 잃는다. UDP가 그렇다.
        (void)socket->TrySend(Span<const NetSendDatagram>(&datagram, 1), unusedStats);
    }

    platform::FileStatus OpenFile(platform::File& file) noexcept {
        auto opened = file.Open(*files, filePath.View().Data(), platform::FileOpenMode::Append);
        if (opened.code == platform::FileCode::NotFound) {
            auto folder = Path::Directory(filePath.View());
            if (folder && !folder.Value().IsEmpty()) {
                (void)platform::MakeDirectoryTree(*files, folder.Value().Data(),
                                                  folder.Value().ByteCount());
                opened = file.Open(*files, filePath.View().Data(), platform::FileOpenMode::Append);
            }
        }

        return opened;
    }

    // 앞에 있던 파일이 줄 중간에서 끝났는지 본다. 그것을 쓰던 서버가 쓰다가 죽은 것이다. 알 수
    // 없으면 그렇다고 본다. 틀려도 빈 줄 하나가 들 뿐이다.
    bool EndsInsideLine() noexcept {
        platform::FileInfo info;
        if (!files->Stat(filePath.View().Data(), filePath.View().ByteCount(), info) ||
            info.size == 0) {
            return false;
        }

        platform::File file;
        uint64 position = 0;
        char last = 0;
        return !file.Open(*files, filePath.View().Data(), platform::FileOpenMode::ReadExisting) ||
               !file.Seek(-1, platform::FileSeekOrigin::End, position) ||
               !file.ReadExact(&last, 1).status || last != '\n';
    }

    void WriteFile(StringView line) noexcept {
        if (!isEndKnown) {
            isLineBroken = EndsInsideLine();
            isEndKnown = true;
        }

        platform::File file;
        platform::FileStatus status = OpenFile(file);
        if (status) {
            // 앞의 것이 반쯤 쓰였으면 그 줄을 끝내고 시작한다. 그 줄만 깨진다.
            if (isLineBroken) {
                status = file.WriteAll("\n", 1).status;
                isLineBroken = !status;
            }

            if (status) {
                const platform::FileTransfer written = file.WriteAll(line.Data(), line.ByteCount());
                status = written.status;
                isLineBroken = !status && written.bytes != 0;
            }

            const platform::FileStatus closed = file.Close();
            status = status ? closed : status;
        }

        if (!status && !isFailureTold && MayLog()) {
            Log::Warning(LogNet, "Server metrics could not be written to {Path}: {Error}",
                         filePath.View(), ErrorCodeName(FileErrorCode(status)));
        }

        isFailureTold = !status;
    }

    // 놓아둔 뒤에는 로그가 이미 없을 수 있다.
    bool MayLog() const noexcept {
        return !isAbandoned.Load<platform::MemoryOrder::Acquire>();
    }

    platform::Thread thread;
    platform::Mutex mutex;
    platform::ConditionVariable changed;
    Array<UniquePtr<NetMetricsBatch>> batches{NetAllocator()};
    Array<NetMetricsBatch*> free ROCKS_GUARDED_BY(mutex){NetAllocator()};
    Array<NetMetricsBatch*> posted ROCKS_GUARDED_BY(mutex){NetAllocator()};
    // 아직 가져가지 않은 명단이다. 새 것이 오면 바뀐다.
    UniquePtr<NetMetricsDocument> postedLevels ROCKS_GUARDED_BY(mutex);
    bool isStopping ROCKS_GUARDED_BY(mutex) = false;
    platform::Atomic<bool> isAbandoned{false};
    // 놓아둔 뒤에는 자기가 자기를 갖는다. 거두는 쪽이 꺼내 없앤다.
    UniquePtr<State> self;
    State* nextAbandoned = nullptr;

    // 아래는 시작한 뒤에 스레드만 쓴다. identity는 바뀌지 않으므로 함께 읽는다.
    NetMetricsIdentity identity;
    String filePath{NetAllocator()};
    StringBuilder<> prefix{NetAllocator()};
    NetAddress statsd;
    platform::FileSystem* files = nullptr;
    UniquePtr<NetSocket> socket;
    // 초기화하지 않아 아무것도 세지 않는다. 지표를 보낸 것은 게임의 통계에 들지 않는다.
    NetStatBlock unusedStats;
    NetMetricsSummary summary;
    char lineStorage[NetMetricsMaxLineBytes];
    bool keepsSamples = false;
    StringBuilder<> samples{NetAllocator()};
    // 줄에 samples를 이은 것이다.
    StringBuilder<> fileLine{NetAllocator()};
    bool isEndKnown = false;
    bool isLineBroken = false;
    bool isFailureTold = false;

    // 쓰는 중이거나 다시 쓸 명단이다.
    UniquePtr<NetMetricsDocument> levels;
    String levelsPath{NetAllocator()};
    StringBuilder<> levelsText{NetAllocator()};
    uint32 levelsRetryMs = 0;
    // 마지막으로 써 본 때다.
    uint64 levelsTriedNs = 0;
    bool isLevelsFailureTold = false;
};

namespace {

constinit platform::Mutex abandonedMutex;

} // namespace

// 놓아둔 것들이다. 형이 private이라 함수 안에 둔다.
static void*& AbandonedHead() noexcept {
    static constinit void* head = nullptr;
    return head;
}

NetMetricsWriter::NetMetricsWriter() noexcept = default;

NetMetricsWriter::~NetMetricsWriter() noexcept {
    (void)Stop();
}

Result<void> NetMetricsWriter::TryStart(const NetMetricsWriterDesc& desc,
                                        NetMetricsIdentity&& identity) noexcept {
    if (state_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    auto made = UniquePtr<State>::TryMake(NetAllocator());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    State& state = *made.Value();
    state.identity = Move(identity);
    state.files = desc.files != nullptr ? desc.files : &platform::PhysicalFileSystem();
    state.statsd = desc.statsd;
    state.levelsRetryMs = desc.levelsRetryMs;
    auto ready = state.filePath.TryAssign(desc.filePath);
    if (ready) {
        ready = state.levelsPath.TryAssign(desc.levelsPath);
    }

    if (ready) {
        ready = AppendStatsdName(state.prefix, desc.statsdPrefix, false);
    }

    if (ready) {
        ready = state.batches.TryReserve(MaxBatches);
    }

    {
        platform::LockGuard guard(state.mutex);
        if (ready) {
            ready = state.free.TryReserve(MaxBatches);
        }

        if (ready) {
            ready = state.posted.TryReserve(MaxBatches);
        }
    }

    if (ready) {
        ready = state.summary.TryReserve(
            static_cast<usize>(SummaryMostSeconds * state.identity.tickRate),
            state.identity.faults.Size());
    }

    state.keepsSamples = desc.keepsSamples;
    if (ready && desc.keepsSamples) {
        // tick마다 값이 둘이다.
        const usize bytes = static_cast<usize>(NetMetricsMaxSampledIntervalMs * 1e-3 * SampleRoom *
                                               state.identity.tickRate) *
                            2 * NetMetricsSampleBytes;
        ready = state.samples.TryReserve(bytes);
        if (ready) {
            ready = state.fileLine.TryReserve(NetMetricsMaxLineBytes + bytes);
        }
    }

    if (!ready) {
        return ready;
    }

    if (desc.statsd.IsValid()) {
        auto opened = NetSocket::TryOpen({});
        auto kept = opened ? UniquePtr<NetSocket>::TryMake(NetAllocator(), Move(opened.Value()))
                           : Result<UniquePtr<NetSocket>>::Failure(opened.Error());
        if (kept) {
            state.socket = Move(kept.Value());
        } else {
            Log::Warning(LogNet, "Server metrics will not be sent to {Address}: {Error}",
                         desc.statsd, ErrorCodeName(kept.Error()));
        }
    }

    platform::ThreadOptions options;
    // 하는 일이 짧고 드물어 우선순위를 낮추지 않는다. 낮추면 꽉 찬 기계에서 끝낼 때의 것을 못 쓴다.
    options.name = "NetMetrics";
    if (state.thread.Start(&State::Run, &state, options) != platform::ThreadStatus::Success) {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    state_ = Move(made.Value());
    return Result<void>::Success();
}

const NetMetricsIdentity& NetMetricsWriter::Identity() const noexcept {
    ROCKS_ASSERT(state_);
    return state_->identity;
}

NetMetricsBatch* NetMetricsWriter::TryBorrow() noexcept {
    if (!state_) {
        return nullptr;
    }

    {
        platform::LockGuard guard(state_->mutex);
        if (auto kept = state_->free.TryPopBack()) {
            kept.Value()->Clear();
            return kept.Value();
        }
    }

    if (state_->batches.Size() == MaxBatches) {
        return nullptr;
    }

    auto made = UniquePtr<NetMetricsBatch>::TryMake(NetAllocator());
    if (!made) {
        return nullptr;
    }

    NetMetricsBatch* const batch = made.Value().Get();
    (void)state_->batches.TryPushBack(Move(made.Value())); // 자리를 미리 잡았다
    return batch;
}

void NetMetricsWriter::Post(NetMetricsBatch& batch) noexcept {
    ROCKS_ASSERT(state_);
    platform::LockGuard guard(state_->mutex);
    (void)state_->posted.TryPushBack(&batch); // 자리를 미리 잡았다
    state_->changed.NotifyOne();
}

bool NetMetricsWriter::WritesLevels() const noexcept {
    return state_ && !state_->levelsPath.IsEmpty();
}

void NetMetricsWriter::PostLevels(UniquePtr<NetMetricsDocument>&& levels) noexcept {
    ROCKS_ASSERT(WritesLevels() && levels);
    // 밀려난 것은 잠금 밖에서 없앤다.
    UniquePtr<NetMetricsDocument> replaced;
    platform::LockGuard guard(state_->mutex);
    replaced = Move(state_->postedLevels);
    state_->postedLevels = Move(levels);
    state_->changed.NotifyOne();
}

bool NetMetricsWriter::Stop(uint32 timeoutMs) noexcept {
    if (!state_) {
        return true;
    }

    {
        platform::LockGuard guard(state_->mutex);
        state_->isStopping = true;
        state_->changed.NotifyOne();
    }

    const bool isDone =
        state_->thread.WaitForCompletion(timeoutMs) == platform::WaitResult::Signaled;
    if (isDone) {
        (void)state_->thread.Join();
        state_.Reset();
        return true;
    }

    Log::Warning(LogNet, "The server metrics writer is stuck in a write; the rest is lost");
    state_->isAbandoned.Store<platform::MemoryOrder::Release>(true);
    State* const left = state_.Get();
    left->self = Move(state_);
    platform::LockGuard guard(abandonedMutex);
    left->nextAbandoned = static_cast<State*>(AbandonedHead());
    AbandonedHead() = left;
    return false;
}

bool NetMetricsWriter::HasAbandoned() noexcept {
    platform::LockGuard guard(abandonedMutex);
    State* kept = nullptr;
    for (State* state = static_cast<State*>(AbandonedHead()); state != nullptr;) {
        State* const next = state->nextAbandoned;
        if (state->thread.WaitForCompletion(0) == platform::WaitResult::Signaled) {
            (void)state->thread.Join();
            const UniquePtr<State> owned = Move(state->self);
        } else {
            state->nextAbandoned = kept;
            kept = state;
        }

        state = next;
    }

    AbandonedHead() = kept;
    return kept != nullptr;
}

} // namespace rocks::net
