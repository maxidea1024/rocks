#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Crypto/KeyId.h>
#include <Crypto/Signature.h>
#include <ScriptRuntime/ScriptAccess.h>

// 실행 파일이 믿는 외부 스크립트 모듈 서명 키 목록이다(Docs/Design/SparksRelease.ko.md 7.3절).
namespace rocks {

// 신뢰하는 모듈 서명 공개키 하나와, 그 키로 서명한 모듈이 받는 권한이다. 콘텐츠 서명 키와 다른
// 키를 쓴다.
struct TrustedScriptModuleKey {
    crypto::KeyId id{};
    crypto::Ed25519PublicKey key{};
    ScriptPermissions permissions = ScriptPermissions::None;
};

// 모듈 이름 하나의 contentVersion 하한이다. 이보다 낮은 판은 받지 않는다(옛 판으로 되돌리기 막기).
struct ScriptModuleMinimum {
    StringView name;
    uint64 contentVersion = 0;
};

// 외부 모듈의 신뢰 정보다. 실행 파일 안에 상수로 두고 ScriptModulesSubsystem::SetModuleTrust로
// 등록한다. productId·channel은 서명할 때 준 값과 같아야 한다. keys는 비지 않고 id가 서로 달라야
// 한다. minimums에 없는 이름의 하한은 0이다.
//
// 사용 예:
//   static const TrustedScriptModuleKey keys[] = {
//       {PartnerKeyId, PartnerKey, ScriptPermissions::Storage}};
//   static const ScriptModuleMinimum minimums[] = {{"Racing", 3}};
//   static const ScriptModuleTrust trust{"MyGame", "live", keys, minimums};
//   ScriptModulesSubsystem::SetModuleTrust(&trust);
struct ScriptModuleTrust {
    StringView productId;
    StringView channel;
    Span<const TrustedScriptModuleKey> keys;
    Span<const ScriptModuleMinimum> minimums;
};

} // namespace rocks
