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

// 서명 봉투의 공용 구현이다(Docs/Design/SparksRelease.ko.md SR-D7). 콘텐츠 매니페스트 봉투(RSIG —
// ContentSignature.h)와 외부 스크립트 모듈 봉투(RSMD — ScriptModules)가 같은 배치와 검증 순서를
// 쓰고, 종류마다 magic·서명 label·크기 상한이 다르다. 게임 코드는 종류별 함수를 부른다. 이 파일은
// 새 봉투 종류를 만드는 엔진 모듈이 쓴다.
//
// 봉투 = 헤더(72 byte) ‖ Ed25519ph 서명(64 byte) ‖ 내용. 서명 메시지는 label ‖ 헤더 ‖ 내용이다.
// 배치는 Docs/Design/ContentSigning.ko.md 3절의 표와 같다.
//
// 사용 예(종류 하나를 정하고 그 종류의 함수에서 부른다):
//   constexpr uint8 Label[] = "rocks.sparks-module.v1"; // 끝 NUL까지 label이다
//   constexpr SignedEnvelopeFormat Format{{'R', 'S', 'M', 'D'}, Label, MaxModuleBytes};
//   return VerifySignedEnvelope(allocator, Format, envelope, trust, info, failure);
namespace rocks {

// 봉투 종류 하나다. label은 종류마다 달라야 한다(한 종류의 서명이 다른 종류에서 통하지 않는
// 근거다). 정적 수명이어야 한다.
struct SignedEnvelopeFormat {
    uint8 magic[4] = {};
    Span<const uint8> label;        // 끝 NUL까지 담은 도메인 분리 문자열
    uint64 maximumPayloadBytes = 0; // 내용의 상한
};

// payload를 봉투로 감싸 서명한다. 같은 입력이면 같은 byte다. out을 바꾼다(실패하면 그대로).
// 오류: null keyId InvalidArgument, 내용이 상한 초과 CapacityExceeded, 빈 키 StaleHandle(Crypto),
// 할당 실패.
ROCKS_ASSETRUNTIME_API Result<void>
WriteSignedEnvelope(Allocator& allocator, const SignedEnvelopeFormat& format,
                    Span<const uint8> payload, const crypto::Ed25519SigningKey& key,
                    crypto::KeyId keyId, uint64 contentVersion, const Sha256Digest& scope,
                    Array<uint8>& out) noexcept;

// 봉투를 검증하고 같은 버퍼 안의 내용 byte를 돌려준다. 판정 순서·진단·오류는
// VerifyContentEnvelope(ContentSignature.h)와 같다. trust.scope는 이 종류의 scope 규칙으로 만든
// 값이다.
ROCKS_ASSETRUNTIME_API Result<Span<const uint8>>
VerifySignedEnvelope(Allocator& allocator, const SignedEnvelopeFormat& format,
                     Span<const uint8> envelope, const ContentTrust& trust,
                     ContentEnvelopeInfo* info = nullptr,
                     AssetDiagnostic* failure = nullptr) noexcept;

// scope = SHA-256(names[0] ‖ 0 ‖ names[1] ‖ 0 ‖ …)이다(마지막 뒤에는 0이 없다). 이름은 비지 않은
// ASCII 식별자([A-Za-z0-9_.-])라 이름 안에 구분 byte가 없고, 개수가 다른 목록은 같은 입력이 되지
// 않는다. 오류: 빈 목록·형식 InvalidArgument.
ROCKS_ASSETRUNTIME_API Result<Sha256Digest>
MakeEnvelopeScope(Span<const StringView> names) noexcept;

} // namespace rocks
