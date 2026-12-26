#include "ManifestTestSupport.h"

#include <AssetRuntime/LocalizedAssetRedirects.h>
#include <Base/InitializerList.h>
#include <Localization/CultureTag.h>
#include <TestSupport/NFailAllocator.h>

// 언어별 에셋 판 해석 표 시험이다(Docs/Design/Localization 6.5절 "LZ5d3 구현 규칙", 10장 LZ5d3a):
// 언어 사슬 순 판 고르기(상위·하위 언어 폴더, 문자 체계 사슬), pseudo·원문 언어 빈 표, Resolve,
// 오류에 앞 내용 그대로(모르는 언어·빈 태그·손상 행), 할당 실패 sweep.
using namespace rocks;
namespace localized_asset_redirects_tests_file {

using namespace rocks::asset_test;

namespace {

// 짝 장면이다(원본 low → (언어, 판 low)): 1 {ko 11, ko-KR 12}, 2 {ko 21}, 3 {ja 31},
// 4 {zh 41, zh-Hant 42}, 5 {ko-KR 51}, 6 {en-US 61}. 검증한 매니페스트의 순서((원본, 언어 byte)
// 오름차순)다.
bool AddScene(CookedManifest& manifest) noexcept {
    return AddLocalizedVariant(manifest, 1, "ko", 11) &&
           AddLocalizedVariant(manifest, 1, "ko-KR", 12) &&
           AddLocalizedVariant(manifest, 2, "ko", 21) &&
           AddLocalizedVariant(manifest, 3, "ja", 31) &&
           AddLocalizedVariant(manifest, 4, "zh", 41) &&
           AddLocalizedVariant(manifest, 4, "zh-Hant", 42) &&
           AddLocalizedVariant(manifest, 5, "ko-KR", 51) &&
           AddLocalizedVariant(manifest, 6, "en-US", 61);
}

CultureTag Culture(StringView text) noexcept {
    auto tag = CultureTag::Parse(text);
    return tag ? tag.Value() : CultureTag{};
}

// 표가 (원본 low, 판 low) 목록과 같은지다.
bool SameTable(const LocalizedAssetRedirects& redirects,
               std::initializer_list<LocalizedAssetRedirect> expected) noexcept {
    const Span<const LocalizedAssetRedirect> entries = redirects.Entries();
    if (entries.Size() != expected.size()) {
        return false;
    }

    usize index = 0;
    for (const LocalizedAssetRedirect& row : expected) {
        if (!(entries[index].source == row.source) || !(entries[index].variant == row.variant)) {
            return false;
        }

        ++index;
    }

    return true;
}

LocalizedAssetRedirect Row(uint64 source, uint64 variant) noexcept {
    return LocalizedAssetRedirect{FixedId(source), FixedId(variant)};
}

} // namespace

// 사슬 순 고르기: ko-KR 요청은 ko-KR 판이 있으면 그것, ko만 있으면 ko. ko 요청도 ko-KR 판을 먼저
// 고른다(확장형 ko-Kore-KR이 사슬 첫 단계). ja는 ja 판만, zh-TW는 zh-Hant(zh는 zh-Hans라 아님),
// zh-CN은 zh. 원문 언어 en 요청은 en 판이 없으므로 en-US 판만 고르고(en 사슬 en-Latn-US),
// pseudo는 빈 표. Resolve는 표에 없는 원본을 그대로 준다.
TEST(LocalizedAssetRedirects_ChainOrder) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookedManifest manifest(env.allocator);
    REQUIRE(AddScene(manifest));
    const Span<const CookedManifestLocalizedVariant> pairs = manifest.localizedVariants.View();
    LocalizedAssetRedirects redirects(env.allocator);
    CHECK(redirects.Entries().IsEmpty());
    CHECK(redirects.Resolve(FixedId(1)) == FixedId(1));

    REQUIRE(redirects.Build(pairs, Culture("ko-KR")));
    CHECK(SameTable(redirects, {Row(1, 12), Row(2, 21), Row(5, 51)}));
    CHECK(redirects.Resolve(FixedId(1)) == FixedId(12));
    CHECK(redirects.Resolve(FixedId(2)) == FixedId(21));
    CHECK(redirects.Resolve(FixedId(3)) == FixedId(3));
    CHECK(redirects.Resolve(FixedId(5)) == FixedId(51));
    // 표에 없는 id(앞·사이·뒤)와 판 자신은 그대로다.
    CHECK(redirects.Resolve(FixedId(0)) == FixedId(0));
    CHECK(redirects.Resolve(FixedId(4)) == FixedId(4));
    CHECK(redirects.Resolve(FixedId(99)) == FixedId(99));
    CHECK(redirects.Resolve(FixedId(12)) == FixedId(12));

    REQUIRE(redirects.Build(pairs, Culture("ko")));
    CHECK(SameTable(redirects, {Row(1, 12), Row(2, 21), Row(5, 51)}));

    REQUIRE(redirects.Build(pairs, Culture("ja")));
    CHECK(SameTable(redirects, {Row(3, 31)}));

    REQUIRE(redirects.Build(pairs, Culture("zh-TW")));
    CHECK(SameTable(redirects, {Row(4, 42)}));

    REQUIRE(redirects.Build(pairs, Culture("zh-CN")));
    CHECK(SameTable(redirects, {Row(4, 41)}));

    REQUIRE(redirects.Build(pairs, Culture("en")));
    CHECK(SameTable(redirects, {Row(6, 61)}));

    REQUIRE(redirects.Build(pairs, Culture("en-GB")));
    CHECK(redirects.Entries().IsEmpty());

    REQUIRE(redirects.Build(pairs, Culture("ko-KR")));
    REQUIRE(redirects.Build(pairs, Culture("en-XA")));
    CHECK(redirects.Entries().IsEmpty());

    REQUIRE(redirects.Build(pairs, Culture("ko-KR")));
    redirects.Clear();
    CHECK(redirects.Entries().IsEmpty());
    CHECK(redirects.Resolve(FixedId(1)) == FixedId(1));

    // 빈 짝 테이블은 빈 표다.
    REQUIRE(redirects.Build(pairs, Culture("ko-KR")));
    REQUIRE(redirects.Build(Span<const CookedManifestLocalizedVariant>(), Culture("ko-KR")));
    CHECK(redirects.Entries().IsEmpty());
}

// 타입별 언어(LZ11): 1·2는 음성, 3·5는 그림, 6은 음성의 파생이 아닌 다른 타입이다.
constexpr TypeId VoiceType{0x4C5A3131564F4943, 1};
constexpr TypeId ImageType{0x4C5A3131494D4147, 2};

// 짝 장면에 원본 항목을 더한다(1·2 음성, 3–6 그림).
bool AddTypedScene(CookedManifest& manifest) noexcept {
    if (!AddScene(manifest)) {
        return false;
    }

    const StringView names[] = {"A", "B", "C", "D", "E", "F"};
    for (uint64 low = 1; low <= 6; ++low) {
        CookedManifestEntry* entry = AddEntry(manifest, low, names[low - 1]);
        if (entry == nullptr) {
            return false;
        }

        entry->type = low <= 2 ? VoiceType : ImageType;
    }

    return true;
}

// 음성만 다른 언어를 쓴다. 그 언어의 판이 없으면 원본이고 화면 언어의 판으로 가지 않는다.
TEST(LocalizedAssetRedirects_TypeCultures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookedManifest manifest(env.allocator);
    REQUIRE(AddTypedScene(manifest));
    const Span<const CookedManifestLocalizedVariant> pairs = manifest.localizedVariants.View();
    const Span<const CookedManifestEntry> entries = manifest.entries.View();
    LocalizedAssetRedirects redirects(env.allocator);
    const auto build = [&](StringView culture, StringView voice) noexcept {
        const AssetTypeCulture voices[] = {{VoiceType, Culture(voice)}};
        return redirects.Build(pairs, Culture(culture), Span<const AssetTypeCulture>(voices),
                               entries);
    };

    // 화면 ko, 음성 en: 음성 1·2는 원본, 그림 5는 ko 판이다.
    REQUIRE(build("ko", "en"));
    CHECK(SameTable(redirects, {Row(5, 51)}));
    // 화면 ja, 음성 ko: 음성은 ko 판, 그림 3은 ja 판이다.
    REQUIRE(build("ja", "ko"));
    CHECK(SameTable(redirects, {Row(1, 12), Row(2, 21), Row(3, 31)}));
    // 음성에 ja 판이 없으면 ko 판이 아니라 원본이다.
    REQUIRE(build("ko", "ja"));
    CHECK(SameTable(redirects, {Row(5, 51)}));
    // pseudo 화면 언어에서도 음성 언어는 그대로 쓴다. 음성이 pseudo면 음성만 원본이다.
    REQUIRE(build("en-XA", "ko"));
    CHECK(SameTable(redirects, {Row(1, 12), Row(2, 21)}));
    REQUIRE(build("ko", "en-XA"));
    CHECK(SameTable(redirects, {Row(5, 51)}));

    // 오류는 앞 내용 그대로다.
    CHECK(build("ko", "qaa").Error() == ErrorCode::Unsupported);
    CHECK(build("ko", "").Error() == ErrorCode::InvalidArgument);
    CHECK(build("qaa", "ko").Error() == ErrorCode::Unsupported);
    const AssetTypeCulture twice[] = {{VoiceType, Culture("ko")}, {VoiceType, Culture("ja")}};
    CHECK(redirects.Build(pairs, Culture("ko"), Span<const AssetTypeCulture>(twice), entries)
              .Error() == ErrorCode::InvalidArgument);
    const AssetTypeCulture voices[] = {{VoiceType, Culture("ko")}};
    CHECK(redirects.Build(pairs, Culture("ko"), Span<const AssetTypeCulture>(voices), {}).Error() ==
          ErrorCode::CorruptData);
    CHECK(SameTable(redirects, {Row(5, 51)}));
}

// 오류는 앞 내용을 그대로 둔다: 모르는 언어 Unsupported·빈 태그 InvalidArgument(짝이 없어도), 손상
// 행(매니페스트 검증과 같은 판정 — 정규화 안 됨·표에 없는 언어·원문 언어·pseudo, 원본 역순·같은
// 원본의 언어 역순·같은 언어 둘) CorruptData, 한 원본에서 사슬에 맞는 폴더 아홉 CapacityExceeded.
TEST(LocalizedAssetRedirects_ErrorsKeepTable) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookedManifest manifest(env.allocator);
    REQUIRE(AddScene(manifest));
    LocalizedAssetRedirects redirects(env.allocator);
    REQUIRE(redirects.Build(manifest.localizedVariants.View(), Culture("ko-KR")));

    auto unknown = redirects.Build(manifest.localizedVariants.View(), Culture("qaa"));
    REQUIRE(!unknown);
    CHECK(unknown.Error() == ErrorCode::Unsupported);
    CHECK(SameTable(redirects, {Row(1, 12), Row(2, 21), Row(5, 51)}));

    auto unknownEmpty =
        redirects.Build(Span<const CookedManifestLocalizedVariant>(), Culture("qaa"));
    REQUIRE(!unknownEmpty);
    CHECK(unknownEmpty.Error() == ErrorCode::Unsupported);
    CHECK(SameTable(redirects, {Row(1, 12), Row(2, 21), Row(5, 51)}));

    auto blankEmpty = redirects.Build(Span<const CookedManifestLocalizedVariant>(), CultureTag{});
    REQUIRE(!blankEmpty);
    CHECK(blankEmpty.Error() == ErrorCode::InvalidArgument);
    CHECK(SameTable(redirects, {Row(1, 12), Row(2, 21), Row(5, 51)}));

    auto blank = redirects.Build(manifest.localizedVariants.View(), CultureTag{});
    REQUIRE(!blank);
    CHECK(blank.Error() == ErrorCode::InvalidArgument);
    CHECK(SameTable(redirects, {Row(1, 12), Row(2, 21), Row(5, 51)}));

    struct Corrupt {
        uint64 firstSource;
        StringView firstCulture;
        uint64 secondSource;
        StringView secondCulture;
    };

    const Corrupt cases[] = {
        {1, "ko_kr", 2, "ko"}, // 정규화 안 됨
        {1, "qaa", 2, "ko"},   // 표에 없는 언어
        {1, "en", 2, "ko"},    // 원문 언어
        {1, "en-XA", 2, "ko"}, // pseudo
        {2, "ko", 1, "ko"},    // 원본 역순
        {1, "ko-KR", 1, "ko"}, // 같은 원본의 언어 역순
        {1, "ko", 1, "ko"},    // 같은 언어 둘
    };
    for (const Corrupt& bad : cases) {
        CookedManifest corrupt(env.allocator);
        REQUIRE(AddLocalizedVariant(corrupt, bad.firstSource, bad.firstCulture, 70) &&
                AddLocalizedVariant(corrupt, bad.secondSource, bad.secondCulture, 71));
        auto built = redirects.Build(corrupt.localizedVariants.View(), Culture("ko-KR"));
        REQUIRE(!built);
        CHECK(built.Error() == ErrorCode::CorruptData);
        CHECK(SameTable(redirects, {Row(1, 12), Row(2, 21), Row(5, 51)}));
    }

    // 비교형이 ko-Kore 또는 ko-Kore-KR인 판 아홉(ZZ·Zzzz는 없는 것으로 본다)은 모두 ko-KR 사슬에
    // 맞아 MaxTextCultureChain(8)을 넘는다 — 고를 판이 하나여도 표 전체가 실패한다.
    const StringView crowded[] = {"ko",    "ko-KR",   "ko-Kore",    "ko-Kore-KR", "ko-Kore-ZZ",
                                  "ko-ZZ", "ko-Zzzz", "ko-Zzzz-KR", "ko-Zzzz-ZZ"};
    CookedManifest full(env.allocator);
    uint64 variant = 80;
    for (StringView culture : crowded) {
        REQUIRE(AddLocalizedVariant(full, 1, culture, variant++));
    }

    auto capacity = redirects.Build(full.localizedVariants.View(), Culture("ko-KR"));
    REQUIRE(!capacity);
    CHECK(capacity.Error() == ErrorCode::CapacityExceeded);
    CHECK(SameTable(redirects, {Row(1, 12), Row(2, 21), Row(5, 51)}));
}

// 할당 실패(모든 지점 — 폴더 목록·결과 표)는 OutOfMemory이고 앞 내용 그대로다.
TEST(LocalizedAssetRedirects_AllocationFailure) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookedManifest manifest(env.allocator);
    REQUIRE(AddScene(manifest));
    test::NFailAllocator failing(env.allocator);
    LocalizedAssetRedirects redirects(failing);
    REQUIRE(redirects.Build(manifest.localizedVariants.View(), Culture("ja")));

    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto built = redirects.Build(manifest.localizedVariants.View(), Culture("ko-KR"));
        if (failing.Attempts() < attempt) {
            REQUIRE(built);
            CHECK(SameTable(redirects, {Row(1, 12), Row(2, 21), Row(5, 51)}));
            break;
        }

        REQUIRE(!built);
        CHECK(built.Error() == ErrorCode::OutOfMemory);
        CHECK(SameTable(redirects, {Row(3, 31)}));
        ++failures;
    }

    failing.DisableFailure();
    CHECK(failures > 0);
}

// 타입별 언어(LZ11)의 할당 실패도 앞 내용 그대로다.
TEST(LocalizedAssetRedirects_TypeCulturesAllocationFailure) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookedManifest manifest(env.allocator);
    REQUIRE(AddTypedScene(manifest));
    const Span<const CookedManifestLocalizedVariant> pairs = manifest.localizedVariants.View();
    const AssetTypeCulture voices[] = {{VoiceType, Culture("ko")}};
    test::NFailAllocator failing(env.allocator);
    LocalizedAssetRedirects redirects(failing);
    REQUIRE(redirects.Build(pairs, Culture("zh-CN")));

    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto built = redirects.Build(pairs, Culture("ja"), Span<const AssetTypeCulture>(voices),
                                     manifest.entries.View());
        if (failing.Attempts() < attempt) {
            REQUIRE(built);
            CHECK(SameTable(redirects, {Row(1, 12), Row(2, 21), Row(3, 31)}));
            break;
        }

        REQUIRE(!built);
        CHECK(built.Error() == ErrorCode::OutOfMemory);
        CHECK(SameTable(redirects, {Row(4, 41)}));
        ++failures;
    }

    failing.DisableFailure();
    CHECK(failures > 0);
}

} // namespace localized_asset_redirects_tests_file
