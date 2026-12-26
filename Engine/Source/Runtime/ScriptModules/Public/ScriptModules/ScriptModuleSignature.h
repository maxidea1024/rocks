#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/ContentSignature.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/Sha256.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Crypto/KeyId.h>
#include <Crypto/Signature.h>
#include <ScriptModules/ScriptModulePackage.h>

// 서명된 외부 스크립트 모듈 봉투(`.rsmd`) v1이다(Docs/Design/SparksRelease.ko.md 7.2절). 콘텐츠
// 매니페스트 봉투(ContentSignature.h)와 배치·검증 순서가 같고 magic(`RSMD`), 서명 label, 신뢰 키
// 목록이 다르다. 그래서 콘텐츠 서명은 모듈로 통하지 않고 모듈 서명도 콘텐츠로 통하지 않는다.
//
// 사용 예(실행 파일이 믿는 모듈 키로 검증한다):
//   ContentTrust trust;
//   trust.keys = trustedModuleKeys;     // 콘텐츠 키와 다른 목록이다
//   trust.minimumContentVersion = 3;    // 이 모듈의 하한
//   trust.scope = MakeScriptModuleScope("MyGame", "live", "Racing").Value();
//   auto bytes = VerifyScriptModuleEnvelope(allocator, envelope.View(), trust, &info, &diagnostic);
//   if (!bytes) { /* 적재하지 않는다 */ }
//   auto package = ScriptModulePackage::Read(bytes.Value(), reason);
//   if (package && package.Value()->Name() != "Racing") { /* 적재하지 않는다 */ }
namespace rocks {

// 봉투 파일 크기 상한이다.
inline constexpr uint64 ScriptModuleEnvelopeMaxBytes =
    ScriptModulePackageMaxBytes + ContentEnvelopeManifestOffset;

// scope = SHA-256(productId ‖ 0 ‖ channel ‖ 0 ‖ moduleName)이다. 이름은 비지 않은 ASCII
// 식별자([A-Za-z0-9_.-])다. 오류: 형식 InvalidArgument.
ROCKS_SCRIPTMODULES_API Result<Sha256Digest>
MakeScriptModuleScope(StringView productId, StringView channel, StringView moduleName) noexcept;

// 꾸러미 byte를 봉투로 감싸 서명한다. 오류와 결정성은 WriteContentEnvelope와 같다(상한은
// ScriptModulePackageMaxBytes).
ROCKS_SCRIPTMODULES_API Result<void>
WriteScriptModuleEnvelope(Allocator& allocator, Span<const uint8> package,
                          const crypto::Ed25519SigningKey& key, crypto::KeyId keyId,
                          uint64 contentVersion, const Sha256Digest& scope,
                          Array<uint8>& out) noexcept;

// 봉투를 검증하고 같은 버퍼 안의 꾸러미 byte를 돌려준다. 판정 순서·진단·오류는
// VerifyContentEnvelope와 같다. 꾸러미 안의 이름이 scope를 만든 이름과 같은지는 꾸러미를 읽은 뒤
// 부르는 쪽이 본다.
ROCKS_SCRIPTMODULES_API Result<Span<const uint8>>
VerifyScriptModuleEnvelope(Allocator& allocator, Span<const uint8> envelope,
                           const ContentTrust& trust, ContentEnvelopeInfo* info = nullptr,
                           AssetDiagnostic* failure = nullptr) noexcept;

} // namespace rocks
