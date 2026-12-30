#include "NetClientJob.h"

#include <Core/Move.h>

namespace rocks::net {

Result<UniquePtr<NetClientJob>> NetClientJob::TryResolve(const NetTarget& target) noexcept {
    auto job = UniquePtr<NetClientJob>::TryMake(NetAllocator());
    if (job) {
        job.Value()->port_ = target.port;
        return TryStart(Move(job.Value()), target.host, "NetResolve");
    }

    return job;
}

Result<UniquePtr<NetClientJob>> NetClientJob::TryDerive(StringView password,
                                                        crypto::KeyId serverKey) noexcept {
    auto job = UniquePtr<NetClientJob>::TryMake(NetAllocator());
    if (job) {
        job.Value()->derives_ = true;
        job.Value()->serverKey_ = serverKey;
        return TryStart(Move(job.Value()), password, "NetSecret");
    }

    return job;
}

Result<UniquePtr<NetClientJob>> NetClientJob::TryStart(UniquePtr<NetClientJob> job, StringView text,
                                                       const char* threadName) noexcept {
    using Started = Result<UniquePtr<NetClientJob>>;
    if (auto copied = job->text_.TryAssign(text); !copied) {
        return Started::Failure(copied.Error());
    }

    platform::ThreadOptions options;
    options.name = threadName;
    if (job->thread_.Start(&Run, job.Get(), options) != platform::ThreadStatus::Success) {
        return Started::Failure(ErrorCode::DependencyFailed);
    }

    return Started::Success(Move(job));
}

NetClientJob::~NetClientJob() noexcept {
    if (thread_.IsJoinable()) {
        (void)thread_.Join();
    }
}

void NetClientJob::Run(void* context) noexcept {
    NetClientJob& job = *static_cast<NetClientJob*>(context);
    if (job.derives_) {
        job.secret_ = NetSharedSecret::TryDerive(job.text_.View(), job.serverKey_);
    } else {
        job.count_ =
            TryResolveNetHost(job.text_.View(), job.port_, Span<NetAddress>(job.addresses_));
    }

    platform::AtomicStore<platform::MemoryOrder::Release>(&job.done_, 1U);
}

Result<Span<const NetAddress>> NetClientJob::Addresses() const noexcept {
    using Taken = Result<Span<const NetAddress>>;
    return count_ ? Taken::Success(Span<const NetAddress>(addresses_, count_.Value()))
                  : Taken::Failure(count_.Error());
}

Result<NetSharedSecret> NetClientJob::TakeSecret() noexcept {
    return Move(secret_);
}

} // namespace rocks::net
