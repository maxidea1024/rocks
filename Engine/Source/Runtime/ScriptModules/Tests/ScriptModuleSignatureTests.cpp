#include <AssetRuntime/ContentSignature.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <ScriptModules/ScriptModuleSignature.h>
#include <TestSupport/Test.h>

// 외부 모듈 봉투(`.rsmd`)의 시험이다(Docs/Design/SparksRelease.ko.md 7.2절·EI9c1): 독립
// 구현(RFC 8032 참조 Python)과 같은 golden, 모든 bit 변조, 콘텐츠 봉투와의 교차 거부, scope. 판정
// 순서와 나머지 거부는 공용 구현이라 ContentSignatureTests가 본다.
using namespace rocks;

namespace script_module_signature_tests_file {

namespace {

// golden 입력이다: seed 1..32, keyId byte 0x40..0x4f, 버전 7, scope("rocks.test", "main",
// "Racing"), 내용 "sparks-module-golden-bytes-v1".
constexpr uint64 GoldenVersion = 7;
constexpr char GoldenPackage[] = "sparks-module-golden-bytes-v1";
constexpr char GoldenHex[] = "52534d4401020000404142434445464748494a4b4c4d4e4f0700000000000000"
                             "284b572b88fe40d76440e1fb9274502b06055d594c4c2270816d4e412bfefb34"
                             "1d00000000000000ef411f5d2689854de7f2662e2aaa686f761e556f00180d8e"
                             "6358940deb210fb11dcb377514ab762dc79d674868d9271a9d9364980ef24489"
                             "9c1d3d7096cb8a01737061726b732d6d6f64756c652d676f6c64656e2d627974"
                             "65732d7631";
constexpr usize GoldenBytes = (sizeof(GoldenHex) - 1) / 2;

uint8 HexByte(const char* text) noexcept {
    uint32 value = 0;
    for (usize at = 0; at < 2; ++at) {
        const char digit = text[at];
        value = value * 16 + static_cast<uint32>(digit <= '9' ? digit - '0' : digit - 'a' + 10);
    }

    return static_cast<uint8>(value);
}

Span<const uint8> PackageView() noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(GoldenPackage),
                             sizeof(GoldenPackage) - 1);
}

struct Signer {
    Signer() noexcept {
        uint8 seed[32];
        for (uint8 at = 0; at < 32; ++at) {
            seed[at] = static_cast<uint8>(at + 1);
        }

        auto made = crypto::Ed25519SigningKey::TryFromSeed(seed);
        if (made) {
            key = rocks::Move(made.Value());
        }

        trusted[0].id.value.high = 0x4041424344454647ull;
        trusted[0].id.value.low = 0x48494a4b4c4d4e4full;
        trusted[0].key = key.PublicKey();
        trust.keys = Span<const TrustedContentKey>(trusted);
        trust.minimumContentVersion = GoldenVersion;
        auto scope = MakeScriptModuleScope("rocks.test", "main", "Racing");
        if (scope) {
            trust.scope = scope.Value();
        }
    }

    crypto::Ed25519SigningKey key;
    TrustedContentKey trusted[1];
    ContentTrust trust;
};

bool RejectedAt(Allocator& allocator, Span<const uint8> envelope, const ContentTrust& trust,
                ContentEnvelopeField field) noexcept {
    AssetDiagnostic diagnostic;
    auto verified = VerifyScriptModuleEnvelope(allocator, envelope, trust, nullptr, &diagnostic);
    return !verified && diagnostic.section == static_cast<uint32>(field);
}

} // namespace

// 쓴 byte가 독립 구현과 같고, 검증은 같은 버퍼 안의 내용과 헤더 값을 돌려준다.
TEST(ScriptModuleSignature_GoldenEnvelope) {
    SystemAllocator allocator;
    Signer signer;
    Array<uint8> envelope(allocator);
    REQUIRE(WriteScriptModuleEnvelope(allocator, PackageView(), signer.key, signer.trusted[0].id,
                                      GoldenVersion, signer.trust.scope, envelope));
    REQUIRE(envelope.Size() == GoldenBytes);
    uint32 different = 0;
    for (usize at = 0; at < GoldenBytes; ++at) {
        different += envelope[at] != HexByte(GoldenHex + at * 2) ? 1 : 0;
    }

    CHECK(different == 0);
    ContentEnvelopeInfo info;
    auto verified = VerifyScriptModuleEnvelope(allocator, envelope.View(), signer.trust, &info);
    REQUIRE(verified);
    CHECK(verified.Value().Data() == envelope.Data() + ContentEnvelopeManifestOffset);
    CHECK(verified.Value().Size() == PackageView().Size());
    CHECK(info.contentVersion == GoldenVersion);
    CHECK(info.keyId == signer.trusted[0].id);
}

// 어느 bit 하나만 바뀌어도 거부한다.
TEST(ScriptModuleSignature_EveryBitFlip) {
    SystemAllocator allocator;
    Signer signer;
    Array<uint8> envelope(allocator);
    REQUIRE(WriteScriptModuleEnvelope(allocator, PackageView(), signer.key, signer.trusted[0].id,
                                      GoldenVersion, signer.trust.scope, envelope));
    uint32 accepted = 0;
    for (usize at = 0; at < envelope.Size(); ++at) {
        for (uint32 bit = 0; bit < 8; ++bit) {
            envelope[at] ^= static_cast<uint8>(1u << bit);
            accepted +=
                VerifyScriptModuleEnvelope(allocator, envelope.View(), signer.trust) ? 1 : 0;
            envelope[at] ^= static_cast<uint8>(1u << bit);
        }
    }

    CHECK(accepted == 0);
    CHECK(VerifyScriptModuleEnvelope(allocator, envelope.View(), signer.trust));
}

// 콘텐츠 봉투와 모듈 봉투는 같은 키와 scope여도 서로 통하지 않는다. magic을 바꿔 써도 label이 달라
// 서명이 거부한다.
TEST(ScriptModuleSignature_ContentEnvelopeIsRefused) {
    SystemAllocator allocator;
    Signer signer;
    Array<uint8> module(allocator);
    Array<uint8> content(allocator);
    REQUIRE(WriteScriptModuleEnvelope(allocator, PackageView(), signer.key, signer.trusted[0].id,
                                      GoldenVersion, signer.trust.scope, module));
    REQUIRE(WriteContentEnvelope(allocator, PackageView(), signer.key, signer.trusted[0].id,
                                 GoldenVersion, signer.trust.scope, content));
    CHECK(RejectedAt(allocator, content.View(), signer.trust, ContentEnvelopeField::Magic));
    platform::MemoryCopy(content.Data(), module.Data(), 4);
    CHECK(RejectedAt(allocator, content.View(), signer.trust, ContentEnvelopeField::Signature));

    AssetDiagnostic diagnostic;
    CHECK(!VerifyContentEnvelope(allocator, module.View(), signer.trust, nullptr, &diagnostic));
    CHECK(diagnostic.section == static_cast<uint32>(ContentEnvelopeField::Magic));
    platform::MemoryCopy(module.Data(), "RSIG", 4);
    CHECK(!VerifyContentEnvelope(allocator, module.View(), signer.trust, nullptr, &diagnostic));
    CHECK(diagnostic.section == static_cast<uint32>(ContentEnvelopeField::Signature));
}

// 다른 모듈·제품·채널의 봉투는 Scope에서, 믿지 않는 키는 Key에서 거부한다.
TEST(ScriptModuleSignature_Scope) {
    SystemAllocator allocator;
    Signer signer;
    Array<uint8> envelope(allocator);
    REQUIRE(WriteScriptModuleEnvelope(allocator, PackageView(), signer.key, signer.trusted[0].id,
                                      GoldenVersion, signer.trust.scope, envelope));
    const StringView others[][3] = {{"rocks.test", "main", "Rally"},
                                    {"rocks.test", "beta", "Racing"},
                                    {"rocks.other", "main", "Racing"}};
    for (const auto& names : others) {
        auto scope = MakeScriptModuleScope(names[0], names[1], names[2]);
        REQUIRE(scope);
        ContentTrust trust = signer.trust;
        trust.scope = scope.Value();
        CHECK(RejectedAt(allocator, envelope.View(), trust, ContentEnvelopeField::Scope));
    }

    auto content = MakeContentScope("rocks.test", "main");
    REQUIRE(content);
    CHECK(!(content.Value() == signer.trust.scope));
    CHECK(!MakeScriptModuleScope("rocks.test", "main", ""));
    CHECK(!MakeScriptModuleScope("rocks.test", "", "Racing"));
    CHECK(!MakeScriptModuleScope("", "main", "Racing"));
    CHECK(!MakeScriptModuleScope("rocks.test", "main", "Ra cing"));

    TrustedContentKey stranger[1] = {signer.trusted[0]};
    stranger[0].id.value.low ^= 1;
    ContentTrust trust = signer.trust;
    trust.keys = Span<const TrustedContentKey>(stranger);
    CHECK(RejectedAt(allocator, envelope.View(), trust, ContentEnvelopeField::Key));
}

// 상한을 넘는 내용은 서명하지 않고, 상한을 넘는 봉투는 내용을 보기 전에 거부한다.
TEST(ScriptModuleSignature_SizeLimit) {
    SystemAllocator allocator;
    Signer signer;
    uint8 byte = 0;
    const Span<const uint8> large(&byte, static_cast<usize>(ScriptModulePackageMaxBytes + 1));
    Array<uint8> envelope(allocator);
    auto written = WriteScriptModuleEnvelope(allocator, large, signer.key, signer.trusted[0].id,
                                             GoldenVersion, signer.trust.scope, envelope);
    CHECK(!written && written.Error() == ErrorCode::CapacityExceeded);
    const Span<const uint8> file(&byte, static_cast<usize>(ScriptModuleEnvelopeMaxBytes + 1));
    CHECK(RejectedAt(allocator, file, signer.trust, ContentEnvelopeField::File));
}

} // namespace script_module_signature_tests_file
