#include "../../../Runtime/TextLayoutBackend/Tests/TextLibrariesTestSupport.h"
#include "FontCookRig.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/PackageReader.h>
#include <Base/InitializerList.h>
#include <Font/FontAssetProvider.h>
#include <FontTools/FontCook.h>
#include <FontTools/FontFaceCook.h>
#include <Platform/Thread.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <TextLayout/CompositeFont.h>
#include <TextLayoutBackend/TextLayoutBackend.h>

// FontFace 쿠킹 처리기의 시험이다(Docs/Design/Font 14.5절): 로딩 방식마다의 자리, 쿠킹한 글꼴로
// 글자 재기, 서버 쿠킹, 거부와 로그, 에디터 객체 그대로, 같은 byte, 다른 스레드.
using namespace rocks;
namespace font_face_cook_tests_file {

namespace {

using asset_test::SameBytes;
using font_cook_test::CollectionPath;
using font_cook_test::CookChoices;
using font_cook_test::CookOutput;
using font_cook_test::FontCookLogs;
using font_cook_test::FontCookRig;
using font_cook_test::RobotoPath;
using font_test::CookedAsset;
using font_test::FontAssetScene;
using font_test::FontManagerRig;
using Policy = FontLoadingPolicy;
using DataKind = text::FontFaceDataKind;

constexpr Policy AllPolicies[] = {Policy::Inline, Policy::LazyLoad, Policy::Stream};
constexpr uint32 SidecarFlag = static_cast<uint32>(BulkEntryFlags::Sidecar);
constexpr float TextSize = 24.0f;
constexpr StringView Sample = "Rocks 12";

Result<PackageContents> ReadCooked(Allocator& allocator, const CookedAsset& asset) noexcept {
    PackageReadOptions options;
    options.expectedKind = PackageKind::Cooked;
    return ReadPackage(allocator, asset.package.View(), options, nullptr);
}

// 늘 실패하는 출력이다.
class FailingSink final : public PackageSink {
public:
    Result<void> Append(Span<const uint8>) noexcept override {
        return Result<void>::Failure(ErrorCode::IoError);
    }

    Result<void> WriteAt(uint64, Span<const uint8>) noexcept override {
        return Result<void>::Failure(ErrorCode::IoError);
    }
};

// 글꼴 라이브러리로 글을 재는 도구다.
struct Measurer {
    bool Create() noexcept {
        if (!textlayouttest::EnsureTextLibraries()) {
            return false;
        }

        auto created = text::CreateTextBackend({.allocator = &allocator});
        if (!created) {
            return false;
        }

        backend = Move(created.Value());
        return true;
    }

    // data의 하위 face index로 Sample을 그릴 때의 너비다. 실패하면 0이다.
    float Width(const SharedPtr<const text::FontFaceData>& data, int32 index) noexcept {
        auto face = backend->OpenFace({.data = data, .subFaceIndex = index});
        Array<text::ShapedGlyph> glyphs(allocator);
        if (!face || !face.Value()->Shape({.text = Sample, .size = TextSize}, glyphs)) {
            return 0.0f;
        }

        float width = 0.0f;
        for (const text::ShapedGlyph& glyph : glyphs) {
            // 없는 글자가 섞이면 잰 것이 아니다.
            if (glyph.glyphIndex == 0) {
                return 0.0f;
            }

            width += glyph.advance;
        }

        return width;
    }

    SystemAllocator allocator;
    UniquePtr<text::TextBackend> backend;
};

} // namespace

// Inline은 패키지 안에 압축해, 나머지는 sidecar에 그대로 둔다.
TEST(FontFaceCook_PutsTheFileAsThePolicySays) {
    FontCookRig rig;
    REQUIRE(rig.ready && rig.SetFile(RobotoPath, 1));
    rig.profile.bulkCodec = CookBulkCodec::Zstd;
    for (const Policy policy : AllPolicies) {
        rig.scene.EditFace().loadingPolicy = policy;
        const CookOutput cooked = rig.CookFace();
        REQUIRE(cooked.error == ErrorCode::None);
        auto contents = ReadCooked(rig.scene.env.allocator, cooked.asset);
        REQUIRE(contents && contents.Value().bulkEntries.Size() == 1);
        const PackageBulkEntry& entry = contents.Value().bulkEntries[0];
        CHECK(entry.rawBytes == rig.file.Size());
        if (policy == Policy::Inline) {
            CHECK((entry.flags & SidecarFlag) == 0 && entry.codec == BulkCodec::Zstd);
            CHECK(entry.storedBytes < entry.rawBytes && cooked.asset.sidecar.IsEmpty());
            continue;
        }

        CHECK((entry.flags & SidecarFlag) != 0 && entry.codec == BulkCodec::None);
        REQUIRE(entry.storedBytes == rig.file.Size() &&
                entry.offset + entry.storedBytes <= cooked.asset.sidecar.Size());
        CHECK(SameBytes(
            cooked.asset.sidecar.View().Slice(static_cast<usize>(entry.offset), rig.file.Size()),
            rig.file.View()));
    }

    // sidecar를 쓰지 않는 출력이면 패키지 안에 둔다.
    const CookOutput inside = rig.CookFace({.sidecar = false});
    REQUIRE(inside.error == ErrorCode::None);
    auto contents = ReadCooked(rig.scene.env.allocator, inside.asset);
    REQUIRE(contents && contents.Value().bulkEntries.Size() == 1);
    CHECK((contents.Value().bulkEntries[0].flags & SidecarFlag) == 0);
}

// 쿠킹한 글꼴을 로드해 잰 글의 너비가 원본 파일로 잰 것과 같다.
TEST(FontFaceCook_CookedFontMeasuresText) {
    Measurer measurer;
    REQUIRE(measurer.Create());
    struct Row {
        const char* path;
        int32 count;
        int32 index;
    };
    for (const Row& row : {Row{RobotoPath, 1, 0}, Row{CollectionPath, 2, 1}}) {
        FontCookRig rig;
        REQUIRE(rig.ready && rig.SetFile(row.path, row.count));
        rig.scene.AddDefaultEntry("Regular", row.index);
        REQUIRE(rig.scene.ready);
        auto original = text::FontFaceData::TryCreate(measurer.allocator, rig.file.View());
        REQUIRE(original);
        const float expected = measurer.Width(original.Value(), row.index);
        REQUIRE(expected > 0.0f);
        for (const Policy policy : AllPolicies) {
            rig.scene.EditFace().loadingPolicy = policy;
            CookOutput face = rig.CookFace();
            CookOutput font = rig.CookFont();
            REQUIRE(face.error == ErrorCode::None && font.error == ErrorCode::None);
            const CookedAsset assets[] = {Move(face.asset), Move(font.asset)};
            FontManagerRig manager;
            REQUIRE(manager.Start(assets));
            FontAssetProvider provider(manager.env.allocator, manager.Manager());
            const UniquePtr<ResolvedFontSpec> spec = manager.Resolve(provider);
            REQUIRE(spec && spec->Composite().defaultTypeface.Size() == 1);
            const text::FontFaceDesc& loaded = spec->Composite().defaultTypeface[0].face;
            CHECK(loaded.data->Kind() == (policy == Policy::Inline     ? DataKind::Memory
                                          : policy == Policy::LazyLoad ? DataKind::Deferred
                                                                       : DataKind::Stream));
            CHECK(loaded.subFaceIndex == row.index);
            CHECK(measurer.Width(loaded.data, loaded.subFaceIndex) == expected);
        }
    }
}

// 서버의 패키지에는 글꼴 파일이 없다. 설정은 그대로 로드한다.
TEST(FontFaceCook_ServerHasNoFile) {
    FontCookRig rig;
    REQUIRE(rig.ready && rig.SetFile(RobotoPath, 1));
    rig.scene.AddDefaultEntry("Regular");
    REQUIRE(rig.scene.ready);
    rig.UseServerProfile();
    for (const Policy policy : AllPolicies) {
        rig.scene.EditFace().loadingPolicy = policy;
        CookOutput face = rig.CookFace({.sidecar = false});
        CookOutput font = rig.CookFont({.sidecar = false});
        REQUIRE(face.error == ErrorCode::None && font.error == ErrorCode::None);
        auto contents = ReadCooked(rig.scene.env.allocator, face.asset);
        REQUIRE(contents);
        CHECK(contents.Value().bulkEntries.IsEmpty());
        CHECK(face.asset.package.Size() < rig.file.Size());
        const CookedAsset assets[] = {Move(face.asset), Move(font.asset)};
        FontManagerRig manager;
        REQUIRE(manager.Start(assets, {.streamedIo = false}));
        FontAssetProvider provider(manager.env.allocator, manager.Manager());
        const UniquePtr<ResolvedFontSpec> spec = manager.Resolve(provider);
        REQUIRE(spec && spec->Composite().defaultTypeface.Size() == 1);
        CHECK(spec->Composite().defaultTypeface[0].face.data->Kind() == DataKind::Absent);
    }
}

// 쓸 수 없는 글꼴은 서버에서도 거부하고 까닭을 모두 남긴다. 에디터 객체는 그대로다.
TEST(FontFaceCook_RefusesWhatCannotBeUsed) {
    struct Row {
        void (*edit)(FontCookRig& rig) noexcept;
        ErrorCode error;
        AssetDiagnosticCode code;
        uint32 logs;
    };
    const Row rows[] = {
        // 잘못이 둘이면 둘 다 남긴다.
        {[](FontCookRig& rig) noexcept {
             rig.scene.EditFace().strikeHeightPercent = 101;
             rig.scene.EditFace().ascentOverride = 101;
         },
         ErrorCode::InvalidArgument, AssetDiagnosticCode::InvalidFontAsset, 2},
        {[](FontCookRig& rig) noexcept { rig.scene.EditFace().sourceData = {}; },
         ErrorCode::NotReady, AssetDiagnosticCode::InvalidSource, 1},
        // 수를 모르거나 파일과 다르다.
        {[](FontCookRig& rig) noexcept { rig.scene.EditFace().subFaceCount = 0; },
         ErrorCode::InvalidArgument, AssetDiagnosticCode::InvalidFontAsset, 1},
        {[](FontCookRig& rig) noexcept { rig.scene.EditFace().subFaceCount = 2; },
         ErrorCode::InvalidArgument, AssetDiagnosticCode::InvalidFontAsset, 1},
        {[](FontCookRig& rig) noexcept { rig.scene.EditFace().subFaceCount = -1; },
         ErrorCode::InvalidArgument, AssetDiagnosticCode::InvalidFontAsset, 1},
        // 잘린 파일과 글꼴이 아닌 파일이다.
        {[](FontCookRig& rig) noexcept {
             rig.ready = rig.SetBytes(rig.file.View().Slice(0, rig.file.Size() / 2), 1);
         },
         ErrorCode::CorruptData, AssetDiagnosticCode::InvalidSource, 1},
        {[](FontCookRig& rig) noexcept {
             const uint8 text[] = {'n', 'o', 't', ' ', 'a', ' ', 'f', 'o', 'n', 't', '.', '.'};
             rig.ready = rig.SetBytes(text, 1);
         },
         ErrorCode::CorruptData, AssetDiagnosticCode::InvalidSource, 1},
    };
    for (const bool server : {false, true}) {
        for (const Row& row : rows) {
            FontCookRig rig;
            REQUIRE(rig.ready && rig.SetFile(RobotoPath, 1));
            row.edit(rig);
            REQUIRE(rig.ready);
            if (server) {
                rig.UseServerProfile();
            }

            const BulkDataRef before = rig.scene.EditFace().sourceData;
            FontCookLogs logs;
            const CookOutput cooked = rig.CookFace();
            CHECK(cooked.error == row.error && cooked.failure.error == row.error);
            CHECK(cooked.failure.code == row.code && cooked.failure.asset == rig.entry.id);
            CHECK(logs.Count() == row.logs);
            CHECK(rig.scene.EditFace().sourceData == before);
        }
    }

    // 원본의 저장소에 없는 bulk와 다른 타입의 에셋이다.
    FontCookRig rig;
    REQUIRE(rig.ready && rig.SetFile(RobotoPath, 1));
    rig.bulk.Clear();
    const CookOutput missing = rig.CookFace();
    CHECK(missing.error == ErrorCode::NotFound &&
          missing.failure.code == AssetDiagnosticCode::InvalidSource);
    const CookOutput wrong = rig.Cook(FontFaceCookProcessor(), FontAssetScene::FontPackage,
                                      rig.scene.packages[2].Handle());
    CHECK(wrong.error == ErrorCode::TypeMismatch &&
          wrong.failure.code == AssetDiagnosticCode::TypeMismatch);
}

// 저장된 해시와 다른 byte를 새 해시로 쿠킹하지 않는다.
TEST(FontFaceCook_RefusesBytesOfAnotherHash) {
    FontCookRig rig;
    REQUIRE(rig.ready && rig.SetFile(RobotoPath, 1));
    BulkDataRef changed = rig.scene.EditFace().sourceData;
    changed.hash.bytes[0] ^= 1u;
    rig.scene.EditFace().sourceData = changed;
    for (const Policy policy : AllPolicies) {
        rig.scene.EditFace().loadingPolicy = policy;
        const CookOutput cooked = rig.CookFace();
        CHECK(cooked.error == ErrorCode::CorruptData &&
              cooked.failure.code == AssetDiagnosticCode::InvalidSource);
        CHECK(rig.scene.EditFace().sourceData == changed);
    }
}

// 쿠킹은 성공해도 실패해도 에디터 객체를 바꾸지 않는다.
TEST(FontFaceCook_LeavesTheAssetAsItWas) {
    FontCookRig rig;
    REQUIRE(rig.ready && rig.SetFile(RobotoPath, 1));
    const BulkDataRef before = rig.scene.EditFace().sourceData;
    CHECK(rig.CookFace().error == ErrorCode::None);
    CHECK(rig.scene.EditFace().sourceData == before);
    FailingSink failing;
    CHECK(rig.CookFace({.sink = &failing}).error == ErrorCode::IoError);
    CHECK(rig.scene.EditFace().sourceData == before);

    // 할당이 어디서 실패해도 같다.
    test::NFailAllocator limited(rig.scene.env.allocator);
    ErrorCode error = ErrorCode::OutOfMemory;
    uint32 failures = 0;
    for (uint32 attempt = 1; error == ErrorCode::OutOfMemory && attempt < 1000; ++attempt) {
        limited.FailOnAttempt(attempt);
        const CookOutput cooked = rig.CookFace({.allocator = &limited});
        error = cooked.error;
        failures += error == ErrorCode::OutOfMemory ? 1u : 0u;
        CHECK(error == ErrorCode::None || cooked.failure.code == AssetDiagnosticCode::None);
        CHECK(rig.scene.EditFace().sourceData == before);
    }

    CHECK(error == ErrorCode::None && failures > 0);
}

namespace {

// 새 환경에서 face와 글꼴을 쿠킹한다. 에디터의 준비 스레드처럼 다른 스레드에서도 부른다.
struct FreshCook {
    explicit FreshCook(Allocator& allocator) noexcept : face(allocator), font(allocator) {
    }

    static void Run(void* context) noexcept {
        FreshCook& self = *static_cast<FreshCook*>(context);
        FontCookRig rig;
        if (!rig.ready || !rig.SetFile(RobotoPath, 1)) {
            return;
        }

        rig.scene.AddDefaultEntry("Regular");
        const CookOutput cookedFace = rig.CookFace();
        const CookOutput cookedFont = rig.CookFont();
        self.done = rig.scene.ready && cookedFace.error == ErrorCode::None &&
                    cookedFont.error == ErrorCode::None &&
                    self.face.package.TryAppend(cookedFace.asset.package.View()) &&
                    self.face.sidecar.TryAppend(cookedFace.asset.sidecar.View()) &&
                    self.font.package.TryAppend(cookedFont.asset.package.View());
    }

    CookedAsset face;
    CookedAsset font;
    bool done = false;
};

} // namespace

// 두 번 쿠킹하거나 다른 스레드에서 쿠킹해도 byte가 같다.
TEST(FontFaceCook_SameBytesOnAnyThread) {
    SystemAllocator allocator;
    FreshCook first(allocator);
    FreshCook::Run(&first);
    FreshCook second(allocator);
    platform::Thread thread;
    REQUIRE(thread.Start(FreshCook::Run, &second) == platform::ThreadStatus::Success);
    REQUIRE(thread.Join() == platform::ThreadStatus::Success);
    REQUIRE(first.done && second.done);
    CHECK(SameBytes(first.face.package.View(), second.face.package.View()));
    CHECK(SameBytes(first.face.sidecar.View(), second.face.sidecar.View()));
    CHECK(SameBytes(first.font.package.View(), second.font.package.View()));
}

} // namespace font_face_cook_tests_file
