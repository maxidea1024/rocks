#pragma once

#include "NetSecretText.h"

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Crypto/KeyId.h>
#include <NetBase/NetAddress.h>
#include <NetSession/NetAuthProvider.h>
#include <NetSocket/NetResolver.h>
#include <Platform/Atomics.h>
#include <Platform/Thread.h>

namespace rocks::net {

// 접속을 준비하는 막히는 일 하나를 제 스레드에서 한다: 이름 풀기나 비밀번호 키 만들기. 도중에 멈출
// 수 없으므로 취소하려면 끝날 때까지 들고 있다가 없앤다.
class NetClientJob {
public:
    static constexpr uint32 MaxAddresses = 4;

    // 오류: OutOfMemory, 스레드를 만들지 못하면 DependencyFailed.
    static Result<UniquePtr<NetClientJob>> TryResolve(const NetTarget& target) noexcept;
    static Result<UniquePtr<NetClientJob>> TryDerive(StringView password,
                                                     crypto::KeyId serverKey) noexcept;

    NetClientJob() noexcept = default;
    // 끝날 때까지 기다린다.
    ~NetClientJob() noexcept;

    NetClientJob(const NetClientJob&) = delete;
    NetClientJob& operator=(const NetClientJob&) = delete;

    bool IsDone() const noexcept {
        return platform::AtomicLoad<platform::MemoryOrder::Acquire>(&done_) != 0;
    }

    // 아래 둘은 IsDone이 참이 된 뒤에 부른다. 범위는 이 객체의 것이다.
    Result<Span<const NetAddress>> Addresses() const noexcept;
    Result<NetSharedSecret> TakeSecret() noexcept;

private:
    static Result<UniquePtr<NetClientJob>> TryStart(UniquePtr<NetClientJob> job, StringView text,
                                                    const char* threadName) noexcept;
    static void Run(void* context) noexcept;

    platform::Thread thread_;
    uint32 done_ = 0;
    bool derives_ = false;
    NetSecretText text_; // 호스트 이름이나 비밀번호다
    uint16 port_ = 0;
    crypto::KeyId serverKey_;
    NetAddress addresses_[MaxAddresses];
    Result<uint32> count_ = Result<uint32>::Failure(ErrorCode::NotReady);
    Result<NetSharedSecret> secret_ = Result<NetSharedSecret>::Failure(ErrorCode::NotReady);
};

} // namespace rocks::net
