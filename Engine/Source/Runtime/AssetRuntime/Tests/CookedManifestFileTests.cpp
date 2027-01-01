#include "../Private/CookedManifestFileInternal.h"
#include "ManifestTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <Core/FileError.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <string.h>

// 쿠킹 매니페스트 열기 시험이다(Docs/Design/ContentSigning.ko.md 7절 4, AssetSystem 11.8절 4):
// 고장 난 FileSystem을 끼워 존재 확인·열기·크기·읽기·닫기 실패, 크기 상한, 빈 파일, 할당 실패와
// 정상 읽기를 결정적으로 보고(OS 상태에 기대지 않는다), 열기 정책의 모든 조합을 본다. 출시 빌드
// 정책도 개발 빌드에서 값으로 본다.
using namespace rocks;
namespace cooked_manifest_file_tests_file {

using namespace rocks::asset_test;

namespace {

enum class Fault : uint8 {
    None,
    Exists,
    Missing,
    Open,
    Size,
    Read,
    Close
};

constexpr uint8 FileBytes[] = {1, 2, 3, 4, 5, 6, 7};
constexpr platform::FileStatus SystemError{platform::FileCode::SystemError, 5};

class FakeHandle final : public platform::FileHandle {
public:
    platform::FileTransfer Read(void* destination, usize bytes) noexcept override {
        if (fault == Fault::Read) {
            return {SystemError, 0};
        }

        const usize left = content.Size() - position;
        const usize count = bytes < left ? bytes : left;
        memcpy(destination, content.Data() + position, count);
        position += count;
        return {{}, count};
    }

    platform::FileTransfer Write(const void*, usize) noexcept override {
        return {SystemError, 0};
    }

    platform::FileStatus Seek(int64, platform::FileSeekOrigin, uint64&) noexcept override {
        return SystemError;
    }

    platform::FileStatus Size(uint64& bytes) noexcept override {
        if (fault == Fault::Size) {
            return SystemError;
        }

        bytes = reportedSize;
        return {};
    }

    platform::FileStatus Close() noexcept override {
        return fault == Fault::Close ? SystemError : platform::FileStatus{};
    }

    void Destroy() noexcept override {
    }

    Fault fault = Fault::None;
    Span<const uint8> content{FileBytes};
    uint64 reportedSize = sizeof(FileBytes);
    usize position = 0;
};

class FakeSystem final : public platform::FileSystem {
public:
    platform::FileStatus Open(const char*, usize, platform::FileOpenMode,
                              platform::FileHandle*& out) noexcept override {
        if (handle.fault == Fault::Open) {
            return SystemError;
        }

        handle.position = 0;
        out = &handle;
        return {};
    }

    platform::FileStatus FileExists(const char*, usize, bool& exists) noexcept override {
        if (handle.fault == Fault::Exists) {
            return SystemError;
        }

        exists = handle.fault != Fault::Missing;
        return {};
    }

    platform::FileStatus Delete(const char*, usize) noexcept override {
        return SystemError;
    }

    FakeHandle handle;
};

constexpr StringView PolicyRoot = "Cooked/Windows";
constexpr uint64 PolicyContentVersion = 5;

// 쿠킹 루트에 봉투와 rman만 있는 FileSystem이다(빈 내용이면 없는 파일). rman을 연 횟수를 센다.
class PolicyFiles final : public platform::FileSystem {
public:
    platform::FileStatus Open(const char* path, usize pathBytes, platform::FileOpenMode,
                              platform::FileHandle*& out) noexcept override {
        const StringView name(path, pathBytes);
        manifestOpens += name == StringView("Cooked/Windows/CookedManifest.rman") ? 1 : 0;
        handle.content = Find(name);
        handle.reportedSize = handle.content.Size();
        handle.position = 0;
        out = &handle;
        return {};
    }

    platform::FileStatus FileExists(const char* path, usize pathBytes,
                                    bool& exists) noexcept override {
        exists = !Find(StringView(path, pathBytes)).IsEmpty();
        return {};
    }

    platform::FileStatus Delete(const char*, usize) noexcept override {
        return SystemError;
    }

    Span<const uint8> Find(StringView name) const noexcept {
        if (name == StringView("Cooked/Windows/CookedManifest.rsig")) {
            return envelope;
        }

        return name == StringView("Cooked/Windows/CookedManifest.rman") ? manifest
                                                                        : Span<const uint8>{};
    }

    Span<const uint8> envelope;
    Span<const uint8> manifest;
    uint32 manifestOpens = 0;
    FakeHandle handle;
};

// 시험 키 하나를 신뢰하는 정보와 그 키로 서명하는 도구다.
struct PolicySigner {
    PolicySigner() noexcept {
        uint8 seed[crypto::Ed25519SeedBytes];
        for (usize index = 0; index < crypto::Ed25519SeedBytes; ++index) {
            seed[index] = static_cast<uint8>(index + 3);
        }

        auto made = crypto::Ed25519SigningKey::TryFromSeed(Span<const uint8>(seed));
        auto scope = MakeContentScope("rocks.manifest-file.test", "main");
        if (!made || !scope) {
            return;
        }

        key = Move(made.Value());
        keys[0].id.value.high = 1;
        keys[0].id.value.low = 2;
        keys[0].key = key.PublicKey();
        trust.keys = Span<const TrustedContentKey>(keys, 1);
        trust.scope = scope.Value();
        ready = true;
    }

    bool Sign(Allocator& allocator, Span<const uint8> manifest, Array<uint8>& out) noexcept {
        return ready && WriteContentEnvelope(allocator, manifest, key, keys[0].id,
                                             PolicyContentVersion, trust.scope, out);
    }

    crypto::Ed25519SigningKey key;
    TrustedContentKey keys[1];
    ContentTrust trust;
    bool ready = false;
};

} // namespace

// 파일 오류(11.8절 4): 존재 확인·열기·크기·읽기·닫기 실패는 그 파일 오류, 없음은 NotFound, 크기가
// 상한을 넘으면 읽지 않고 CapacityExceeded, 빈 파일은 빈 결과, 정상은 내용 그대로다. 할당 실패는 그
// 오류다.
TEST(CookedManifestFile_ReadFailures) {
    SystemAllocator allocator;
    const ErrorCode systemError = FileErrorCode(SystemError);
    struct Case {
        Fault fault;
        ErrorCode expected;
    };
    const Case cases[] = {
        {Fault::Exists, systemError}, {Fault::Missing, ErrorCode::NotFound},
        {Fault::Open, systemError},   {Fault::Size, systemError},
        {Fault::Read, systemError},   {Fault::Close, systemError},
    };
    for (const Case& one : cases) {
        FakeSystem files;
        files.handle.fault = one.fault;
        Array<uint8> out(allocator);
        const auto read =
            asset_runtime_detail::ReadManifestFile(files, "Cooked/CookedManifest.rman", 1024, out);
        CHECK(read.Error() == one.expected);
    }

    {
        FakeSystem files;
        files.handle.reportedSize = 1025;
        Array<uint8> out(allocator);
        CHECK(asset_runtime_detail::ReadManifestFile(files, "M", 1024, out).Error() ==
              ErrorCode::CapacityExceeded);
    }

    {
        FakeSystem files;
        files.handle.reportedSize = 0;
        Array<uint8> out(allocator);
        REQUIRE(asset_runtime_detail::ReadManifestFile(files, "M", 1024, out));
        CHECK(out.IsEmpty());
    }

    {
        FakeSystem files;
        Array<uint8> out(allocator);
        REQUIRE(asset_runtime_detail::ReadManifestFile(files, "M", 1024, out));
        CHECK(out.Size() == sizeof(FileBytes) && memcmp(out.Data(), FileBytes, out.Size()) == 0);
    }

    {
        FakeSystem files;
        test::NFailAllocator failing(allocator);
        Array<uint8> out(failing);
        failing.FailOnAttempt(1);
        CHECK(asset_runtime_detail::ReadManifestFile(files, "M", 1024, out).Error() ==
              ErrorCode::OutOfMemory);
        failing.DisableFailure();
    }
}

// 열기 정책의 모든 조합이다: 출시 빌드 규칙 2 × 봉투 3(없음, 맞음, 서명 변조) × 신뢰 정보 2 ×
// rman 2. 봉투가 있으면 rman을 열지 않는다(봉투와 다른 깨진 byte를 둔다). 공개 함수는 지금 빌드의
// 규칙이다.
TEST(CookedManifestFile_PolicyCombinations) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Allocator& allocator = env.allocator;
    CookedManifest model(allocator);
    FillManifestHeader(model);
    REQUIRE(AddText(model, "en", 1, 1));
    Array<uint8> manifestBytes(allocator);
    REQUIRE(WriteCookedManifest(allocator, model, manifestBytes));
    PolicySigner signer;
    Array<uint8> valid(allocator);
    REQUIRE(signer.Sign(allocator, manifestBytes.View(), valid));
    Array<uint8> tampered(allocator);
    REQUIRE(tampered.TryAppend(valid.View()));
    tampered[ContentEnvelopeManifestOffset - 1] ^= 1;
    const uint8 garbage[] = {'R', 'M', 'A', 'N', 9, 9, 9, 9};
    for (uint32 bits = 0; bits < 24; ++bits) {
        const bool requiresSignature = (bits & 1u) != 0;
        const bool trusted = (bits & 2u) != 0;
        const bool hasManifest = (bits & 4u) != 0;
        const uint32 envelope = bits / 8;
        PolicyFiles files;
        if (envelope != 0) {
            files.envelope = envelope == 1 ? valid.View() : tampered.View();
        }

        if (hasManifest) {
            files.manifest = envelope == 0 ? manifestBytes.View() : Span<const uint8>(garbage);
        }

        ErrorCode error = ErrorCode::None;
        StringView wantStage;
        if (envelope == 0 && requiresSignature) {
            error = ErrorCode::NotFound;
            wantStage = "content signature";
        } else if (envelope == 0 && !hasManifest) {
            error = ErrorCode::NotFound;
            wantStage = "manifest read";
        } else if (envelope != 0 && !trusted) {
            error = ErrorCode::InvalidArgument;
            wantStage = "content trust";
        } else if (envelope == 2) {
            error = ErrorCode::AuthenticationFailed;
            wantStage = "content signature (Signature)";
        }

        const ContentTrust* trust = trusted ? &signer.trust : nullptr;
        StringBuilder<64> stage(allocator);
        CookedManifestOpenInfo info;
        auto opened = asset_runtime_detail::OpenCookedManifestAs(
            allocator, files, PolicyRoot, trust, requiresSignature, stage, info);
        CHECK((opened ? ErrorCode::None : opened.Error()) == error);
        CHECK(stage.View() == wantStage);
        CHECK(info.readsUnsigned == (envelope == 0 && !requiresSignature));
        const bool signedContent = envelope == 1 && trusted;
        CHECK(info.contentSigned == signedContent);
        CHECK(info.contentVersion == (signedContent ? PolicyContentVersion : 0));
        CHECK(files.manifestOpens == (info.readsUnsigned && hasManifest ? 1u : 0u));
        if (opened) {
            CHECK(opened.Value().FindText("en") != nullptr);
        }

        if (requiresSignature == IsReleaseBuild) {
            StringBuilder<64> publicStage(allocator);
            CookedManifestOpenInfo publicInfo;
            auto same =
                OpenCookedManifest(allocator, files, PolicyRoot, trust, publicStage, publicInfo);
            CHECK((same ? ErrorCode::None : same.Error()) == error);
            CHECK(publicStage.View() == wantStage);
        }
    }

    // 봉투는 맞고 안의 매니페스트가 깨졌다.
    manifestBytes[manifestBytes.Size() - 1] ^= 1;
    Array<uint8> corrupt(allocator);
    REQUIRE(signer.Sign(allocator, manifestBytes.View(), corrupt));
    PolicyFiles files;
    files.envelope = corrupt.View();
    StringBuilder<64> stage(allocator);
    CookedManifestOpenInfo info;
    auto parsed = OpenCookedManifest(allocator, files, PolicyRoot, &signer.trust, stage, info);
    CHECK(!parsed && parsed.Error() == ErrorCode::CorruptData);
    CHECK(stage.View() == StringView("manifest parse") &&
          info.diagnostic.code == AssetDiagnosticCode::CorruptPackage);
}

} // namespace cooked_manifest_file_tests_file
