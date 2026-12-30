#include <NetSession/NetAuthProvider.h>

#include <Base/Endian.h>
#include <Core/Move.h>
#include <Crypto/PasswordHash.h>

namespace rocks::net {
namespace {

constexpr usize SharedSecretKeyBytes = 32;
constexpr StringView SharedSecretLabel = "rocks-join";

Span<const uint8> AuthBytesOf(StringView text) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
}

} // namespace

void NetAuthNone::BeginVerify(uint64 request, Span<const uint8>, const NetAuthContext&,
                              NetAuthSink& sink) noexcept {
    sink.OnVerified(request, Result<NetAuthResult>::Success(NetAuthResult()));
}

Result<NetSharedSecret> NetSharedSecret::TryDerive(StringView password,
                                                   crypto::KeyId serverKey) noexcept {
    if (password.IsEmpty() || serverKey.IsNil()) {
        return Result<NetSharedSecret>::Failure(ErrorCode::InvalidArgument);
    }

    // 서버마다 salt가 달라 한 번 만든 사전을 여러 서버에 쓰지 못한다.
    uint8 salt[crypto::PasswordSaltBytes];
    StoreLittleEndian<uint64>(salt, serverKey.value.high);
    StoreLittleEndian<uint64>(salt + sizeof(uint64), serverKey.value.low);
    auto derived =
        crypto::TryDerivePasswordSecret(AuthBytesOf(password), Span<const uint8>(salt),
                                        crypto::PasswordCostInteractive, SharedSecretKeyBytes);
    if (!derived) {
        return Result<NetSharedSecret>::Failure(derived.Error());
    }

    auto key = crypto::MacKey::TryImport(crypto::MacAlgorithm::HmacSha256, derived.Value().View());
    if (!key) {
        return Result<NetSharedSecret>::Failure(key.Error());
    }

    NetSharedSecret secret;
    secret.key_ = Move(key.Value());
    return Result<NetSharedSecret>::Success(Move(secret));
}

Result<void> NetSharedSecret::TryProve(Span<const uint8> handshakeHash,
                                       Span<uint8> proof) const noexcept {
    if (IsEmpty() || handshakeHash.IsEmpty() || proof.Size() != NetSharedSecretProofBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Span<const uint8> pieces[] = {AuthBytesOf(SharedSecretLabel), handshakeHash};
    return crypto::TryMac(key_, Span<const Span<const uint8>>(pieces), proof);
}

bool NetSharedSecret::Verify(Span<const uint8> handshakeHash,
                             Span<const uint8> proof) const noexcept {
    const Span<const uint8> pieces[] = {AuthBytesOf(SharedSecretLabel), handshakeHash};
    return !IsEmpty() && !handshakeHash.IsEmpty() &&
           static_cast<bool>(
               crypto::TryVerifyMac(key_, Span<const Span<const uint8>>(pieces), proof));
}

NetAuthSharedSecret::NetAuthSharedSecret(NetSharedSecret secret) noexcept : secret_(Move(secret)) {
}

void NetAuthSharedSecret::BeginVerify(uint64 request, Span<const uint8> token,
                                      const NetAuthContext& context, NetAuthSink& sink) noexcept {
    sink.OnVerified(request, secret_.Verify(context.handshakeHash, token)
                                 ? Result<NetAuthResult>::Success(NetAuthResult())
                                 : Result<NetAuthResult>::Failure(ErrorCode::AuthenticationFailed));
}

} // namespace rocks::net
