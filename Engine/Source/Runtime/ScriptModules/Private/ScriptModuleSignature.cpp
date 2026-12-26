#include <AssetRuntime/SignedEnvelope.h>
#include <ScriptModules/ScriptModuleSignature.h>

// 외부 스크립트 모듈 봉투다(Docs/Design/SparksRelease.ko.md 7.2절). 배치와 검증은 AssetRuntime의
// SignedEnvelope가 맡는다.
namespace rocks {

namespace {

// 서명 메시지의 도메인 분리 label이다(끝 NUL 포함 — SparksLanguage 12.7절).
constexpr uint8 ModuleLabel[] = "rocks.sparks-module.v1";
constexpr SignedEnvelopeFormat ModuleEnvelopeFormat{
    {'R', 'S', 'M', 'D'}, Span<const uint8>(ModuleLabel), ScriptModulePackageMaxBytes};

} // namespace

Result<Sha256Digest> MakeScriptModuleScope(StringView productId, StringView channel,
                                           StringView moduleName) noexcept {
    const StringView names[] = {productId, channel, moduleName};
    return MakeEnvelopeScope(names);
}

Result<void> WriteScriptModuleEnvelope(Allocator& allocator, Span<const uint8> package,
                                       const crypto::Ed25519SigningKey& key, crypto::KeyId keyId,
                                       uint64 contentVersion, const Sha256Digest& scope,
                                       Array<uint8>& out) noexcept {
    return WriteSignedEnvelope(allocator, ModuleEnvelopeFormat, package, key, keyId, contentVersion,
                               scope, out);
}

Result<Span<const uint8>> VerifyScriptModuleEnvelope(Allocator& allocator,
                                                     Span<const uint8> envelope,
                                                     const ContentTrust& trust,
                                                     ContentEnvelopeInfo* info,
                                                     AssetDiagnostic* failure) noexcept {
    return VerifySignedEnvelope(allocator, ModuleEnvelopeFormat, envelope, trust, info, failure);
}

} // namespace rocks
