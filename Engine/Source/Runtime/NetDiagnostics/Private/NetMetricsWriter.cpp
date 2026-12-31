#include <NetDiagnostics/NetMetricsWriter.h>

#include "NetDiagnosticsLog.h"
#include "NetMetricsBatch.h"
#include "NetMetricsLog.h"
#include "NetMetricsText.h"

#include <Core/Assert.h>
#include <Core/FileError.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <Core/Text/String.h>
#include <NetDiagnostics/NetMetrics.h>
#include <NetBase/NetMemory.h>
#include <NetBase/NetStatBlock.h>
#include <NetSocket/NetSocket.h>
#include <Platform/Atomics.h>
#include <Platform/File.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>

namespace rocks::net {
namespace {

constexpr double SummarySeconds = 60.0;
// 요약 하나는 다 차기 직전에 가장 긴 묶음이 더해질 때 가장 길다. 뒤의 수는 간격을 넘겨 만든 묶음의
// 여유다.
constexpr double SummaryMostSeconds = (SummarySeconds + NetMetricsMaxIntervalMs * 1e-3) * 1.25;

} // namespace

// 스레드가 쓰는 것은 모두 여기에 있다. 놓아둔 스레드는 이것과 함께 남는다.
struct NetMetricsWriter::State final : private NetMetricsStatsdSink {
    ~State() noexcept = default;

    static void Run(void* context) noexcept {
        static_cast<State*>(context)->WriteUntilStopped();
    }

    void WriteUntilStopped() noexcept {
        while (NetMetricsBatch* const batch = WaitForBatch()) {
            Write(*batch);
            platform::LockGuard guard(mutex);
            [[maybe_unused]] const bool isKept = static_cast<bool>(free.TryPushBack(batch));
        }
    }

    // 끝내라고 했고 남은 것이 없거나, 놓아두었으면 null이다.
    NetMetricsBatch* WaitForBatch() noexcept {
        platform::LockGuard guard(mutex);
        while (posted.IsEmpty() && !isStopping) {
            (void)changed.Wait(mutex);
        }

        if (posted.IsEmpty() || isAbandoned.Load<platform::MemoryOrder::Acquire>()) {
            return nullptr;
        }

        NetMetricsBatch* const first = posted[0];
        (void)posted.TryRemoveAt(0);
        return first;
    }

    void Write(NetMetricsBatch& batch) noexcept {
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
            WriteFile(line.View());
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
    bool isEndKnown = false;
    bool isLineBroken = false;
    bool isFailureTold = false;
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
    auto ready = state.filePath.TryAssign(desc.filePath);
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
