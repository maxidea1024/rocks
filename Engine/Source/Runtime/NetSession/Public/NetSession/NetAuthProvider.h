#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Crypto/KeyId.h>
#include <Crypto/Mac.h>
#include <NetBase/NetAddress.h>
#include <NetBase/NetMemory.h>

// 접속하는 사람이 누구인지 확인하는 접점이다(Docs/Design/GameNetworking 5.4절).
namespace rocks::net {

// 접속이 허용하는 특별한 일이다. NetAuthResult::flags의 bit다.
inline constexpr uint32 NetAuthAdmin = 1U << 0;
inline constexpr uint32 NetAuthDeveloper = 1U << 1;

inline constexpr usize NetMaxAccountIdBytes = 128;

struct NetAuthContext {
    NetAddress address;
    // 접속 요청에 적힌 이름이다. 확인되지 않았다.
    StringView playerName;
    // 이 연결에만 있는 값이다. 토큰을 여기에 묶으면 다른 연결에서 다시 쓸 수 없다.
    Span<const uint8> handshakeHash;
};

struct NetAuthResult {
    // 온라인 서비스의 계정이다. 확인하지 않는 방식이면 비어 있다. NetMaxAccountIdBytes 이하다.
    String account{NetAllocator()};
    // 비어 있으면 접속 요청의 이름을 쓴다.
    String displayName{NetAllocator()};
    uint32 flags = 0;
};

class NetAuthSink {
public:
    // request의 결과다. BeginVerify 안에서 바로 불러도 되고 나중에 세션과 같은 스레드에서 불러도
    // 된다. 끝난 요청이면 버린다.
    virtual void OnVerified(uint64 request, Result<NetAuthResult> result) noexcept = 0;

protected:
    ~NetAuthSink() = default;
};

// 온라인 서비스 adapter가 구현한다. 세션보다 오래 산다.
class NetAuthProvider {
public:
    // token과 context의 범위는 이 호출 동안만 유효하다. sink는 결과를 주거나 CancelVerify가 불릴
    // 때까지 유효하다.
    virtual void BeginVerify(uint64 request, Span<const uint8> token, const NetAuthContext& context,
                             NetAuthSink& sink) noexcept = 0;

    // 결과를 더 기다리지 않는다(연결이 끊겼거나 시한이 지났다). 이 뒤로 request의 결과를 주지
    // 않는다.
    virtual void CancelVerify(uint64) noexcept {
    }

    // 접속하려면 서버 비밀번호가 필요한지다. 서버 상태로 알린다.
    virtual bool RequiresPassword() const noexcept {
        return false;
    }

protected:
    ~NetAuthProvider() = default;
};

// 아무도 확인하지 않는다. 이름만 받는다. 개발과 LAN용이다.
class ROCKS_NETSESSION_API NetAuthNone final : public NetAuthProvider {
public:
    void BeginVerify(uint64 request, Span<const uint8> token, const NetAuthContext& context,
                     NetAuthSink& sink) noexcept override;
};

inline constexpr usize NetSharedSecretProofBytes = crypto::HmacSha256TagBytes;

// 서버 비밀번호에서 얻은 키다. 비밀번호는 상대에게 가지 않고, 안다는 증명만 간다.
//
// 만들기는 일부러 느리다(수십–수백 ms, 64 MiB). 서버는 시작할 때 한 번, 클라이언트는 접속하기 전에
// worker에서 한다.
class ROCKS_NETSESSION_API NetSharedSecret {
public:
    // 양쪽이 같은 비밀번호와 같은 서버 키 ID를 넣어야 같은 키가 된다. 오류: 비밀번호나 ID가 비면
    // InvalidArgument, OutOfMemory.
    static Result<NetSharedSecret> TryDerive(StringView password, crypto::KeyId serverKey) noexcept;

    bool IsEmpty() const noexcept {
        return key_.IsEmpty();
    }

    // 이 연결의 증명을 proof(NetSharedSecretProofBytes)에 쓴다. 오류: 빈 키나 길이가 틀리면
    // InvalidArgument.
    Result<void> TryProve(Span<const uint8> handshakeHash, Span<uint8> proof) const noexcept;

    bool Verify(Span<const uint8> handshakeHash, Span<const uint8> proof) const noexcept;

private:
    crypto::MacKey key_;
};

// 서버 비밀번호를 확인한다. 계정은 알 수 없다.
class ROCKS_NETSESSION_API NetAuthSharedSecret final : public NetAuthProvider {
public:
    explicit NetAuthSharedSecret(NetSharedSecret secret) noexcept;

    void BeginVerify(uint64 request, Span<const uint8> token, const NetAuthContext& context,
                     NetAuthSink& sink) noexcept override;

    bool RequiresPassword() const noexcept override {
        return true;
    }

private:
    NetSharedSecret secret_;
};

} // namespace rocks::net
