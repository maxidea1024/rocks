#include "AssetFixtureValues.h"

#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/DerivedAsset.h>
#include <AssetRuntime/DerivedAssetRecipes.h>
#include <AssetRuntime/PackageAssetRemap.h>
#include <Base/InitializerList.h>
#include <TestSupport/NFailAllocator.h>

// 파생 에셋의 레시피 시험이다(Docs/Design/AssetSystem 23.1·23.2절): 고정 id, 이름과 값의 검사, 저장
// 태그의 왕복과 손상, 태그 sink의 사본 id와 예약한 접두사.
using namespace rocks;
namespace derived_asset_tests_file {

using namespace rocks::asset_test;

namespace {

constexpr StringView DerivedTestGenerator = "TerrainMaterial";
constexpr StringView DerivedTestValue = "0:grass,1:rock";
constexpr AssetId DerivedTestSource{Guid{0x0102030405060708ull, 0x090a0b0c0d0e0f10ull}};
constexpr StringView DerivedTestKey = "DerivedAsset.TerrainMaterial";
constexpr StringView DerivedTestTag = "01020304-0506-0708-090a-0b0c0d0e0f10|0:grass,1:rock";

DerivedAssetRecipeView DerivedTestRecipe(StringView value = DerivedTestValue) noexcept {
    return DerivedAssetRecipeView{DerivedTestGenerator, DerivedTestSource, value};
}

} // namespace

// 고정 기준값이다(따로 짠 BLAKE3로 같은 형식을 계산한 값). 바뀌면 이미 쿠킹한 id가 모두 달라진다.
TEST(DerivedAsset_IdMatchesReferenceValues) {
    auto painted = DerivedAssetId(DerivedTestRecipe());
    auto empty = DerivedAssetId(DerivedTestRecipe(""));
    REQUIRE(painted && empty);
    constexpr AssetId PaintedId{Guid{0x967a617816e377d8ull, 0x0e6e784c1cbabc08ull}};
    constexpr AssetId EmptyId{Guid{0xf39eb0b3076369b2ull, 0x963e31172019aea0ull}};
    CHECK(painted.Value() == PaintedId);
    CHECK(empty.Value() == EmptyId);
}

TEST(DerivedAsset_IdDependsOnEveryPart) {
    auto base = DerivedAssetId(DerivedTestRecipe());
    auto generator = DerivedAssetId({"TerrainMaterial2", DerivedTestSource, DerivedTestValue});
    auto source = DerivedAssetId({DerivedTestGenerator, FixedId(1), DerivedTestValue});
    auto value = DerivedAssetId(DerivedTestRecipe("0:grass,2:rock"));
    REQUIRE(base && generator && source && value);
    CHECK(!(base.Value() == generator.Value()));
    CHECK(!(base.Value() == source.Value()));
    CHECK(!(base.Value() == value.Value()));
}

TEST(DerivedAsset_RejectsInvalidRecipes) {
    char longName[MaxDerivedAssetGeneratorBytes + 1];
    for (char& character : longName) {
        character = 'a';
    }

    const char brokenText[] = {'\xc3', '('};
    const DerivedAssetRecipeView invalid[] = {
        {"", DerivedTestSource, ""},
        {"Terrain Material", DerivedTestSource, ""},
        {"Terrain.Material", DerivedTestSource, ""},
        {StringView(longName, sizeof(longName)), DerivedTestSource, ""},
        {DerivedTestGenerator, AssetId{}, ""},
        {DerivedTestGenerator, DerivedTestSource, StringView(brokenText, sizeof(brokenText))},
    };
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetTagSink sink(env.allocator);
    for (const DerivedAssetRecipeView& recipe : invalid) {
        CHECK(CheckDerivedAssetRecipe(recipe).Error() == ErrorCode::InvalidArgument);
        CHECK(DerivedAssetId(recipe).Error() == ErrorCode::InvalidArgument);
        CHECK(sink.AddDerivedAsset(recipe).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(sink.Tags().IsEmpty());
    CHECK(CheckDerivedAssetRecipe(
        {StringView(longName, MaxDerivedAssetGeneratorBytes), DerivedTestSource, ""}));
}

// 태그는 원본 id와 값을 '|'로 나눈다. 값에 '|'가 있어도 첫 번째만 나눈다.
TEST(DerivedAsset_TagRoundTrip) {
    AssetEnv env;
    REQUIRE(env.Ready());
    for (const StringView value : {DerivedTestValue, StringView(), StringView("a|b")}) {
        AssetTagSink sink(env.allocator);
        REQUIRE(sink.AddDerivedAsset(DerivedTestRecipe(value)));
        REQUIRE(sink.AddDerivedAsset(DerivedTestRecipe(value)));
        REQUIRE(sink.Tags().Size() == 1);
        const PackageTag& tag = sink.Tags()[0];
        CHECK(tag.key.View() == DerivedTestKey);
        DerivedAssetRecipe read(env.allocator);
        auto parsed = ReadDerivedAssetTag(tag.key.View(), tag.value.View(), read);
        REQUIRE(parsed);
        CHECK(parsed.Value());
        CHECK(read.generator.View() == DerivedTestGenerator);
        CHECK(read.source == DerivedTestSource);
        CHECK(read.value.View() == value);
    }

    AssetTagSink sink(env.allocator);
    REQUIRE(sink.AddDerivedAsset(DerivedTestRecipe()));
    CHECK(sink.Tags()[0].value.View() == DerivedTestTag);
}

TEST(DerivedAsset_ReadsOnlyItsTags) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedAssetRecipe read(env.allocator);
    for (const StringView key : {StringView("Material.StaticVariant"), StringView("DerivedAsset"),
                                 StringView("derivedasset.TerrainMaterial")}) {
        auto other = ReadDerivedAssetTag(key, DerivedTestTag, read);
        REQUIRE(other);
        CHECK(!other.Value());
    }

    struct Tag {
        StringView key;
        StringView value;
    };
    const Tag corrupt[] = {
        {"DerivedAsset.", DerivedTestTag},
        {"DerivedAsset.Terrain Material", DerivedTestTag},
        {DerivedTestKey, ""},
        {DerivedTestKey, "01020304-0506-0708-090a-0b0c0d0e0f10"},
        {DerivedTestKey, "01020304-0506-0708-090a-0b0c0d0e0f10,0:grass"},
        {DerivedTestKey, "0102030405060708090a0b0c0d0e0f1000000|0:grass"},
        {DerivedTestKey, "01020304-0506-0708-090a-0b0c0d0e0f1g|0:grass"},
        {DerivedTestKey, "010203040-506-0708-090a-0b0c0d0e0f10|0:grass"},
        {DerivedTestKey, "00000000-0000-0000-0000-000000000000|0:grass"},
    };
    for (const Tag& tag : corrupt) {
        CHECK(ReadDerivedAssetTag(tag.key, tag.value, read).Error() == ErrorCode::CorruptData);
    }
}

// 복제 문맥의 sink는 원본 id를 AddAsset과 같은 규칙으로 바꾸므로 파생 id도 따라 바뀐다.
TEST(DerivedAsset_TagFollowsCopies) {
    AssetEnv env;
    REQUIRE(env.Ready());
    const PackageAssetRemap remap[] = {{DerivedTestSource, FixedId(2)}};
    AssetTagSink copy(env.allocator, FixedId(3), FixedId(4), remap);
    REQUIRE(copy.AddDerivedAsset(DerivedTestRecipe()));
    REQUIRE(copy.AddDerivedAsset({DerivedTestGenerator, FixedId(3), DerivedTestValue}));
    REQUIRE(copy.AddDerivedAsset({DerivedTestGenerator, FixedId(5), DerivedTestValue}));
    REQUIRE(copy.Tags().Size() == 3);
    bool found[3] = {};
    for (const PackageTag& tag : copy.Tags()) {
        DerivedAssetRecipe read(env.allocator);
        auto parsed = ReadDerivedAssetTag(tag.key.View(), tag.value.View(), read);
        REQUIRE(parsed);
        CHECK(parsed.Value() && read.value.View() == DerivedTestValue);
        found[0] = found[0] || read.source == FixedId(2);
        found[1] = found[1] || read.source == FixedId(4);
        found[2] = found[2] || read.source == FixedId(5);
    }

    CHECK(found[0] && found[1] && found[2]);
}

// 접두사는 AddDerivedAsset만 쓴다. 태그 값의 상한은 원본 id까지 센다.
TEST(DerivedAsset_TagLimits) {
    constexpr usize SourceBytes = 37;
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetTagSink sink(env.allocator);
    CHECK(sink.Add(DerivedTestKey, DerivedTestTag).Error() == ErrorCode::InvalidArgument);
    CHECK(sink.AddAsset(DerivedTestKey, FixedId(1)).Error() == ErrorCode::InvalidArgument);
    Array<char> text(env.allocator);
    REQUIRE(text.TryResize(PackageMaxStringBytes - SourceBytes));
    for (char& character : text) {
        character = 'a';
    }

    CHECK(sink.AddDerivedAsset(DerivedTestRecipe(StringView(text.Data(), text.Size()))));
    REQUIRE(text.TryPushBack('a'));
    CHECK(sink.AddDerivedAsset(DerivedTestRecipe(StringView(text.Data(), text.Size()))).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(sink.Tags().Size() == 1);
}

// 할당에 실패한 AddDerivedAsset은 태그를 더하지 않는다.
TEST(DerivedAsset_AddFailsWithoutMemory) {
    AssetEnv env;
    REQUIRE(env.Ready());
    test::NFailAllocator failing(env.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        AssetTagSink sink(failing);
        failing.FailOnAttempt(attempt);
        auto result = sink.AddDerivedAsset(DerivedTestRecipe());
        const bool failed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!failed) {
            CHECK(result && sink.Tags().Size() == 1);
            break;
        }

        CHECK(result.Error() == ErrorCode::OutOfMemory && sink.Tags().IsEmpty());
        ++failures;
    }

    CHECK(failures > 0);
}

// 놓은 id를 세는 창구다.
class CountingRecipes final : public DerivedAssetRecipes {
public:
    Result<DerivedAssetUse> Acquire(const DerivedAssetRecipeView& recipe) noexcept override {
        auto id = DerivedAssetId(recipe);
        return id ? Result<DerivedAssetUse>::Success(MakeUse(*this, id.Value()))
                  : Result<DerivedAssetUse>::Failure(id.Error());
    }

    uint32 releases = 0;
    AssetId last{};

private:
    void Release(AssetId id) noexcept override {
        ++releases;
        last = id;
    }
};

// 사용 하나는 이동과 대입을 거쳐도 정확히 한 번 놓인다.
TEST(DerivedAsset_UseReleasesOnce) {
    CountingRecipes recipes;
    auto first = recipes.Acquire(DerivedTestRecipe());
    auto second = recipes.Acquire(DerivedTestRecipe(""));
    REQUIRE(first && second);
    const AssetId firstId = first.Value().Id();
    const AssetId secondId = second.Value().Id();
    {
        DerivedAssetUse held = Move(first.Value());
        CHECK(held.IsValid() && held.Id() == firstId && !first.Value().IsValid());
        CHECK(recipes.releases == 0);
        held = Move(second.Value());
        CHECK(recipes.releases == 1 && recipes.last == firstId && held.Id() == secondId);
        first.Value().Reset();
        second.Value().Reset();
        CHECK(recipes.releases == 1);
    }

    CHECK(recipes.releases == 2 && recipes.last == secondId);
    DerivedAssetUse empty;
    empty.Reset();
    CHECK(!empty.IsValid() && empty.Id().IsNull() && recipes.releases == 2);
}

} // namespace derived_asset_tests_file
