#include <AssetRuntime/ContentSignature.h>

#include "EnvelopeKeyId.h"

#include <AssetRuntime/SignedEnvelope.h>
#include <Crypto/Bytes.h>

// 서명된 쿠킹 매니페스트 봉투와 신뢰 키 텍스트다(Docs/Design/ContentSigning.ko.md 3·4·7절 — A1f).
// 봉투 배치와 검증은 SignedEnvelope가 맡는다.
namespace rocks {

namespace {

// 서명 메시지의 도메인 분리 label이다(끝 NUL 포함 — 3절).
constexpr uint8 ContentLabel[] = "rocks.content-signature.v1";
constexpr SignedEnvelopeFormat ContentFormat{
    {'R', 'S', 'I', 'G'}, Span<const uint8>(ContentLabel), CookedManifestMaxFileBytes};

} // namespace

const char* ContentEnvelopeFieldName(ContentEnvelopeField field) noexcept {
    switch (field) {
    case ContentEnvelopeField::File:
        return "File";
    case ContentEnvelopeField::Magic:
        return "Magic";
    case ContentEnvelopeField::FormatVersion:
        return "FormatVersion";
    case ContentEnvelopeField::Algorithm:
        return "Algorithm";
    case ContentEnvelopeField::Reserved:
        return "Reserved";
    case ContentEnvelopeField::Key:
        return "Key";
    case ContentEnvelopeField::ContentVersion:
        return "ContentVersion";
    case ContentEnvelopeField::Scope:
        return "Scope";
    case ContentEnvelopeField::ManifestLength:
        return "ManifestLength";
    case ContentEnvelopeField::Signature:
        return "Signature";
    }

    return "None";
}

Result<Sha256Digest> MakeContentScope(StringView productId, StringView channel) noexcept {
    const StringView names[] = {productId, channel};
    return MakeEnvelopeScope(names);
}

Result<void> WriteContentEnvelope(Allocator& allocator, Span<const uint8> manifest,
                                  const crypto::Ed25519SigningKey& key, crypto::KeyId keyId,
                                  uint64 contentVersion, const Sha256Digest& scope,
                                  Array<uint8>& out) noexcept {
    return WriteSignedEnvelope(allocator, ContentFormat, manifest, key, keyId, contentVersion,
                               scope, out);
}

Result<Span<const uint8>> VerifyContentEnvelope(Allocator& allocator, Span<const uint8> envelope,
                                                const ContentTrust& trust,
                                                ContentEnvelopeInfo* info,
                                                AssetDiagnostic* failure) noexcept {
    return VerifySignedEnvelope(allocator, ContentFormat, envelope, trust, info, failure);
}

void FormatTrustedContentKey(const TrustedContentKey& key,
                             char (&out)[TrustedContentKeyTextChars + 1]) noexcept {
    uint8 id[detail::EnvelopeKeyIdBytes];
    detail::StoreEnvelopeKeyId(id, key.id);
    // 크기가 정확히 맞으므로 hex 쓰기는 실패하지 않는다.
    (void)crypto::TryToHex(Span<const uint8>(id), Span<char>(out, ContentKeyIdHexChars + 1));
    out[ContentKeyIdHexChars] = ' ';
    (void)crypto::TryToHex(
        key.key.View(), Span<char>(out + ContentKeyIdHexChars + 1, ContentPublicKeyHexChars + 1));
}

Result<TrustedContentKey> ParseTrustedContentKey(StringView text) noexcept {
    usize length = text.ByteCount();
    if (length != 0 && text.Data()[length - 1] == '\n') {
        --length;
        if (length != 0 && text.Data()[length - 1] == '\r') {
            --length;
        }
    }

    if (length != TrustedContentKeyTextChars || text.Data()[ContentKeyIdHexChars] != ' ') {
        return Result<TrustedContentKey>::Failure(ErrorCode::InvalidArgument);
    }

    // 공개키 byte는 바로 키 칸에 읽는다(길이가 늘 32라 Ed25519PublicKey::TryFromBytes의 길이 검사가
    // 할 일이 없다 — 점의 올바름은 검증 때 본다).
    TrustedContentKey key;
    uint8 id[detail::EnvelopeKeyIdBytes];
    if (!crypto::TryFromHex(StringView(text.Data(), ContentKeyIdHexChars), Span<uint8>(id)) ||
        !crypto::TryFromHex(
            StringView(text.Data() + ContentKeyIdHexChars + 1, ContentPublicKeyHexChars),
            Span<uint8>(key.key.bytes))) {
        return Result<TrustedContentKey>::Failure(ErrorCode::InvalidArgument);
    }

    key.id = detail::LoadEnvelopeKeyId(id);
    if (key.id.IsNil()) {
        return Result<TrustedContentKey>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<TrustedContentKey>::Success(key);
}

} // namespace rocks
