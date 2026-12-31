#include <AssetRuntime/SignedEnvelope.h>

#include "EnvelopeKeyId.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Endian.h>
#include <string.h>

// 서명 봉투의 쓰기와 검증이다(Docs/Design/ContentSigning.ko.md 3·4·7절, SparksRelease.ko.md SR-D7).
namespace rocks {

namespace {

// 헤더 칸 offset이다(3절 표).
constexpr usize VersionOffset = 4;
constexpr usize AlgorithmOffset = 5;
constexpr usize ReservedOffset = 6;
constexpr usize KeyIdOffset = 8;
constexpr usize ContentVersionOffset = 24;
constexpr usize ScopeOffset = 32;
constexpr usize PayloadLengthOffset = 64;
constexpr usize ReservedBytes = 2;
static_assert(KeyIdOffset + detail::EnvelopeKeyIdBytes == ContentVersionOffset);
static_assert(ScopeOffset + Sha256Digest::Bytes == PayloadLengthOffset);
static_assert(PayloadLengthOffset + sizeof(uint64) == ContentEnvelopeHeaderBytes);

bool IsScopeCharacter(char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
           c == '.' || c == '-';
}

bool IsScopeName(StringView name) noexcept {
    if (name.IsEmpty()) {
        return false;
    }

    for (char c : name) {
        if (!IsScopeCharacter(c)) {
            return false;
        }
    }

    return true;
}

bool ValidTrust(const ContentTrust& trust) noexcept {
    if (trust.keys.IsEmpty()) {
        return false;
    }

    for (usize index = 0; index < trust.keys.Size(); ++index) {
        if (trust.keys[index].id.IsNil()) {
            return false;
        }

        for (usize earlier = 0; earlier < index; ++earlier) {
            if (trust.keys[earlier].id == trust.keys[index].id) {
                return false;
            }
        }
    }

    return true;
}

Result<Span<const uint8>> EnvelopeFail(AssetDiagnostic* failure, AssetDiagnosticCode code,
                                       ErrorCode error, ContentEnvelopeField field) noexcept {
    return FailAsset<Span<const uint8>>(failure, code, error, {}, static_cast<uint32>(field));
}

} // namespace

Result<Sha256Digest> MakeEnvelopeScope(Span<const StringView> names) noexcept {
    if (names.IsEmpty()) {
        return Result<Sha256Digest>::Failure(ErrorCode::InvalidArgument);
    }

    Sha256 hash;
    constexpr uint8 Separator = 0;
    for (usize index = 0; index < names.Size(); ++index) {
        const StringView name = names[index];
        if (!IsScopeName(name)) {
            return Result<Sha256Digest>::Failure(ErrorCode::InvalidArgument);
        }

        if (index != 0) {
            hash.Update(Span<const uint8>(&Separator, 1));
        }

        hash.Update(
            Span<const uint8>(reinterpret_cast<const uint8*>(name.Data()), name.ByteCount()));
    }

    return Result<Sha256Digest>::Success(hash.Finish());
}

Result<void> WriteSignedEnvelope(Allocator& allocator, const SignedEnvelopeFormat& format,
                                 Span<const uint8> payload, const crypto::Ed25519SigningKey& key,
                                 crypto::KeyId keyId, uint64 contentVersion,
                                 const Sha256Digest& scope, Array<uint8>& out) noexcept {
    if (keyId.IsNil()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (payload.Size() > format.maximumPayloadBytes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    uint8 header[ContentEnvelopeHeaderBytes] = {};
    memcpy(header, format.magic, sizeof(format.magic));
    header[VersionOffset] = ContentEnvelopeFormatVersion;
    header[AlgorithmOffset] = static_cast<uint8>(crypto::SignatureAlgorithm::Ed25519ph);
    detail::StoreEnvelopeKeyId(header + KeyIdOffset, keyId);
    StoreLittleEndian<uint64>(header + ContentVersionOffset, contentVersion);
    memcpy(header + ScopeOffset, scope.bytes, Sha256Digest::Bytes);
    StoreLittleEndian<uint64>(header + PayloadLengthOffset, payload.Size());

    auto signer = crypto::Ed25519phSigner::TryCreate(allocator);
    if (!signer) {
        return Result<void>::Failure(signer.Error());
    }

    const Span<const uint8> pieces[] = {
        format.label, Span<const uint8>(header, ContentEnvelopeHeaderBytes), payload};
    if (auto updated = signer.Value().TryUpdate(Span<const Span<const uint8>>(pieces)); !updated) {
        return updated;
    }

    auto signature = signer.Value().TryFinish(key);
    if (!signature) {
        return Result<void>::Failure(signature.Error());
    }

    Array<uint8> envelope(out.GetAllocator());
    if (auto reserved = envelope.TryReserve(ContentEnvelopeManifestOffset + payload.Size());
        !reserved) {
        return reserved;
    }

    (void)envelope.TryAppend(Span<const uint8>(header, ContentEnvelopeHeaderBytes));
    (void)envelope.TryAppend(signature.Value().View());
    (void)envelope.TryAppend(payload);
    out = Move(envelope);
    return Result<void>::Success();
}

Result<Span<const uint8>> VerifySignedEnvelope(Allocator& allocator,
                                               const SignedEnvelopeFormat& format,
                                               Span<const uint8> envelope,
                                               const ContentTrust& trust, ContentEnvelopeInfo* info,
                                               AssetDiagnostic* failure) noexcept {
    using Field = ContentEnvelopeField;
    if (!ValidTrust(trust)) {
        return FailAsset<Span<const uint8>>(failure, AssetDiagnosticCode::None,
                                            ErrorCode::InvalidArgument);
    }

    if (envelope.Size() < ContentEnvelopeManifestOffset ||
        envelope.Size() - ContentEnvelopeManifestOffset > format.maximumPayloadBytes) {
        return EnvelopeFail(failure, AssetDiagnosticCode::CorruptPackage, ErrorCode::CorruptData,
                            Field::File);
    }

    const uint8* header = envelope.Data();
    if (memcmp(header, format.magic, sizeof(format.magic)) != 0) {
        return EnvelopeFail(failure, AssetDiagnosticCode::CorruptPackage, ErrorCode::CorruptData,
                            Field::Magic);
    }

    if (header[VersionOffset] != ContentEnvelopeFormatVersion) {
        return EnvelopeFail(failure, AssetDiagnosticCode::UnsupportedVersion,
                            ErrorCode::Unsupported, Field::FormatVersion);
    }

    if (header[AlgorithmOffset] != static_cast<uint8>(crypto::SignatureAlgorithm::Ed25519ph)) {
        return EnvelopeFail(failure, AssetDiagnosticCode::UnsupportedVersion,
                            ErrorCode::Unsupported, Field::Algorithm);
    }

    for (usize index = 0; index < ReservedBytes; ++index) {
        if (header[ReservedOffset + index] != 0) {
            return EnvelopeFail(failure, AssetDiagnosticCode::CorruptPackage,
                                ErrorCode::CorruptData, Field::Reserved);
        }
    }

    const crypto::KeyId keyId = detail::LoadEnvelopeKeyId(header + KeyIdOffset);
    const TrustedContentKey* trusted = nullptr;
    for (const TrustedContentKey& candidate : trust.keys) {
        if (candidate.id == keyId) {
            trusted = &candidate;
            break;
        }
    }

    if (trusted == nullptr) {
        return EnvelopeFail(failure, AssetDiagnosticCode::ContentNotTrusted,
                            ErrorCode::AuthenticationFailed, Field::Key);
    }

    const uint64 contentVersion = LoadLittleEndian<uint64>(header + ContentVersionOffset);
    if (contentVersion < trust.minimumContentVersion) {
        return EnvelopeFail(failure, AssetDiagnosticCode::ContentNotTrusted,
                            ErrorCode::AuthenticationFailed, Field::ContentVersion);
    }

    Sha256Digest scope;
    memcpy(scope.bytes, header + ScopeOffset, Sha256Digest::Bytes);
    if (!(scope == trust.scope)) {
        return EnvelopeFail(failure, AssetDiagnosticCode::ContentNotTrusted,
                            ErrorCode::AuthenticationFailed, Field::Scope);
    }

    const uint64 payloadBytes = LoadLittleEndian<uint64>(header + PayloadLengthOffset);
    if (payloadBytes != envelope.Size() - ContentEnvelopeManifestOffset) {
        return EnvelopeFail(failure, AssetDiagnosticCode::CorruptPackage, ErrorCode::CorruptData,
                            Field::ManifestLength);
    }

    const Span<const uint8> payload(envelope.Data() + ContentEnvelopeManifestOffset,
                                    static_cast<usize>(payloadBytes));
    auto verifier = crypto::Ed25519phVerifier::TryCreate(allocator);
    if (!verifier) {
        return FailAsset<Span<const uint8>>(failure, AssetDiagnosticCode::None, verifier.Error());
    }

    const Span<const uint8> pieces[] = {
        format.label, Span<const uint8>(header, ContentEnvelopeHeaderBytes), payload};
    // 조각 넣기는 새로 만든 상태라 실패하지 않는다(실패는 끝난·실패한 상태뿐) — 그래도 오류를
    // 잇는다.
    ErrorCode error = ErrorCode::None;
    if (auto updated = verifier.Value().TryUpdate(Span<const Span<const uint8>>(pieces));
        !updated) {
        error = updated.Error();
    } else if (auto verified = verifier.Value().TryFinish(
                   trusted->key, Span<const uint8>(header + ContentEnvelopeHeaderBytes,
                                                   ContentEnvelopeSignatureBytes));
               !verified) {
        error = verified.Error();
    }

    if (error != ErrorCode::None) {
        if (error != ErrorCode::AuthenticationFailed) {
            return FailAsset<Span<const uint8>>(failure, AssetDiagnosticCode::None, error);
        }

        return EnvelopeFail(failure, AssetDiagnosticCode::ContentNotTrusted,
                            ErrorCode::AuthenticationFailed, Field::Signature);
    }

    if (info != nullptr) {
        info->keyId = keyId;
        info->contentVersion = contentVersion;
        info->scope = scope;
    }

    return Result<Span<const uint8>>::Success(payload);
}

} // namespace rocks
