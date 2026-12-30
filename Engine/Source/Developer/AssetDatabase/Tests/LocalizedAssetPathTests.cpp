#include "AssetDatabaseTestSupport.h"

#include <AssetDatabase/LocalizedAssetPath.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 언어별 에셋 판 경로 시험이다(Docs/Design/Localization 6.5절 "LZ5d1 구현 규칙"): 판 모양 가르기,
// 원본 경로, 언어 폴더 검사, 할당 실패.
using namespace rocks;

namespace localized_asset_path_tests_file {

namespace {

struct SplitCase {
    const char* path;
    LocalizedAssetPathKind kind;
    const char* culture;
    const char* relative;
};

struct SourceCase {
    const char* path;
    const char* source;
};

struct CultureCase {
    const char* folder;
    LocalizedCultureFolder result;
};

} // namespace

TEST(LocalizedAssetPath_Split) {
    SystemAllocator allocator;
    const SplitCase cases[] = {
        {"/Game/Audio/Intro", LocalizedAssetPathKind::Source, "", ""},
        {"/Game/Intro", LocalizedAssetPathKind::Source, "", ""},
        {"/Game/LocalizedAudio/Intro", LocalizedAssetPathKind::Source, "", ""},
        {"/Game/Audio/Localized/ko/Intro", LocalizedAssetPathKind::Source, "", ""},
        {"/Game/Localized/ko/Audio/Intro", LocalizedAssetPathKind::Variant, "ko", "Audio/Intro"},
        {"/Game/Localized/ko-KR/Intro", LocalizedAssetPathKind::Variant, "ko-KR", "Intro"},
        {"/game/localized/ko/Audio/Intro", LocalizedAssetPathKind::Variant, "ko", "Audio/Intro"},
        {"/Game/LOCALIZED/ja/Sign", LocalizedAssetPathKind::Variant, "ja", "Sign"},
        {"/Engine/Localized/ja/UI/Title", LocalizedAssetPathKind::Variant, "ja", "UI/Title"},
        {"/Game/Localized/ko_kr/Intro", LocalizedAssetPathKind::Variant, "ko_kr", "Intro"},
        {"/Game/Localized", LocalizedAssetPathKind::NoCultureFolder, "", ""},
        {"/Game/Localized/ko", LocalizedAssetPathKind::NoCultureFolder, "", ""},
        {"/Game/Localized/ko/Localized/ja/Intro", LocalizedAssetPathKind::Nested, "", ""},
        {"/Game/Localized/ko/localized/Intro", LocalizedAssetPathKind::Nested, "", ""},
        {"/Game/Localized/ko/Localized", LocalizedAssetPathKind::Nested, "", ""},
    };

    for (const SplitCase& c : cases) {
        auto path = ParseLogicalPath(allocator, c.path);
        REQUIRE(path);
        const LocalizedAssetPathParts parts = SplitLocalizedAssetPath(path.Value());
        CHECK(parts.kind == c.kind);
        CHECK(parts.culture == StringView(c.culture));
        CHECK(parts.relative == StringView(c.relative));
    }
}

TEST(LocalizedAssetPath_SourcePath) {
    SystemAllocator allocator;
    const SourceCase cases[] = {
        {"/Game/Localized/ko/Audio/Dialogue/Intro_01", "/Game/Audio/Dialogue/Intro_01"},
        {"/game/localized/ko-KR/Textures/Signs/ShopSign", "/Game/Textures/Signs/ShopSign"},
        {"/Engine/Localized/ja/UI/Title", "/Engine/UI/Title"},
        {"/Game/Localized/ko/Intro", "/Game/Intro"},
    };

    for (const SourceCase& c : cases) {
        auto path = ParseLogicalPath(allocator, c.path);
        REQUIRE(path);
        auto source = LocalizedAssetSourcePath(allocator, path.Value());
        REQUIRE(source);
        CHECK(source.Value().Text() == StringView(c.source));
    }

    const char* notVariants[] = {"/Game/Audio/Intro", "/Game/Localized/ko",
                                 "/Game/Localized/ko/Localized/ja/Intro"};
    for (const char* text : notVariants) {
        auto path = ParseLogicalPath(allocator, text);
        REQUIRE(path);
        auto source = LocalizedAssetSourcePath(allocator, path.Value());
        CHECK(!source && source.Error() == ErrorCode::InvalidArgument);
    }
}

TEST(LocalizedAssetPath_SourcePathAllocationFailures) {
    SystemAllocator system;
    auto path = ParseLogicalPath(system, "/Game/Localized/ko/Audio/Dialogue/Intro_01");
    REQUIRE(path);
    test::NFailAllocator failing(system);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto source = LocalizedAssetSourcePath(failing, path.Value());
        const bool failed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!failed) {
            REQUIRE(source);
            CHECK(source.Value().Text() == StringView("/Game/Audio/Dialogue/Intro_01"));
            break;
        }

        CHECK(!source && source.Error() == ErrorCode::OutOfMemory);
        ++failures;
    }

    CHECK(failures > 0);
}

TEST(LocalizedAssetPath_CultureFolders) {
    const CultureCase cases[] = {
        {"ko", LocalizedCultureFolder::Valid},
        {"ko-KR", LocalizedCultureFolder::Valid},
        {"zh-Hant-TW", LocalizedCultureFolder::Valid},
        {"en-GB", LocalizedCultureFolder::Valid},
        {"ko_kr", LocalizedCultureFolder::NotNormalized},
        {"KO", LocalizedCultureFolder::NotNormalized},
        {"ko-kr", LocalizedCultureFolder::NotNormalized},
        {"Korean1", LocalizedCultureFolder::NotCulture},
        {"k", LocalizedCultureFolder::NotCulture},
        {"en", LocalizedCultureFolder::SourceCulture},
        {"en-XA", LocalizedCultureFolder::Pseudo},
        {"pseudo", LocalizedCultureFolder::Pseudo},
        {"qaa", LocalizedCultureFolder::UnknownLanguage},
        // 정규화하지 않은 철자라도 고친 뒤 또 오류인 폴더는 그 오류를 바로 낸다.
        {"EN", LocalizedCultureFolder::SourceCulture},
        {"en_xa", LocalizedCultureFolder::Pseudo},
        {"Pseudo", LocalizedCultureFolder::Pseudo},
        {"QAA", LocalizedCultureFolder::UnknownLanguage},
    };

    for (const CultureCase& c : cases) {
        CHECK(CheckLocalizedAssetCulture(c.folder) == c.result);
    }

    CHECK(StringView(LocalizedCultureFolderName(LocalizedCultureFolder::NotNormalized)) ==
          StringView("NotNormalized"));
    CHECK(StringView(LocalizedCultureFolderName(static_cast<LocalizedCultureFolder>(200))) ==
          StringView("Unknown"));
}

} // namespace localized_asset_path_tests_file
