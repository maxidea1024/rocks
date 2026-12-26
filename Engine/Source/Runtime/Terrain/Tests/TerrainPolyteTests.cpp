// Polyte 묶음의 나누기, 설정, 내용 해시, 레시피 글 시험이다(Docs/Design/Terrain 16.3절, 16.10절
// TN15f1).
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Platform/Memory.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Polyte/TerrainPolyteContent.h>
#include <Terrain/Polyte/TerrainPolyteGroups.h>
#include <Terrain/Polyte/TerrainPolyteRecipe.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/TerrainSizing.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "TerrainWorldTestSupport.h"

namespace rocks::test::terrain_polyte_tests_file {

namespace {

constexpr int32 PolyteQuads = 63;
constexpr int32 PolyteSmallQuads = 7;
constexpr uint64 MaxPolyteAttempts = 64;
constexpr AssetId PolyteGrass{Guid{0x504f4c59, 1}};
constexpr StringView PolyteRecipeText =
    "01234567-89ab-cdef-0123-456789abcdef|-3,12|2,1,6,16,0.1|"
    "0100000000000000000000000000000000000000000000000000000000000002";

// 칸의 component를 두는 입력이다.
bool MakeBases(Span<const IntVec2> cells, int32 quads, Array<IntVec2>& out) noexcept {
    out.Clear();
    for (const IntVec2 cell : cells) {
        if (!out.TryPushBack(cell * quads)) {
            return false;
        }
    }

    return true;
}

// group번 묶음이 칸 cell이고 component 번호가 차례로 expected인지다.
bool IsGroup(const TerrainPolyteGroups& groups, usize group, IntVec2 cell,
             Span<const int32> expected) noexcept {
    const Span<const int32> components = groups.Components(group);
    if (!(groups.Cell(group) == cell) || components.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < expected.Size(); ++index) {
        if (components[index] != expected[index]) {
            return false;
        }
    }

    return true;
}

ErrorCode GroupError(int32 quads, Span<const IntVec2> bases) noexcept {
    return TerrainPolyteGroups::Create(quads, bases).Error();
}

TerrainPolyteRecipe SampleRecipe() noexcept {
    TerrainPolyteRecipe recipe;
    recipe.terrainGuid = Guid{0x0123456789abcdef, 0x0123456789abcdef};
    recipe.firstCell = IntVec2(-3, 12);
    recipe.settings.numSubsections = 2;
    recipe.settings.lodIndex = 1;
    recipe.settings.positionPrecision = 6;
    recipe.settings.hasSkirt = true;
    recipe.settings.skirtDepth = 0.1f;
    recipe.contentHash.bytes[0] = 1;
    recipe.contentHash.bytes[ContentHash::Bytes - 1] = 2;
    return recipe;
}

} // namespace

// 자리는 절대 칸이다. 음수는 아래로 내리고, 빈 자리는 묶음이 되지 않으며, 입력 순서는 상관없다.
TEST(Terrain_PolyteGroupsByAbsoluteCell) {
    const IntVec2 cells[] = {{8, 0}, {7, 7}, {0, 0}, {-1, -1}, {-8, -8}, {-9, 0}, {1, 0}};
    Array<IntVec2> bases(TerrainAllocator());
    REQUIRE(MakeBases(cells, PolyteQuads, bases));
    auto made = TerrainPolyteGroups::Create(PolyteQuads, bases.View());
    REQUIRE(made);
    const TerrainPolyteGroups& groups = made.Value();
    REQUIRE(groups.Count() == 4);
    const int32 northWest[] = {4, 3};
    const int32 west[] = {5};
    const int32 origin[] = {2, 6, 1};
    const int32 east[] = {0};
    CHECK(IsGroup(groups, 0, {-1, -1}, northWest));
    CHECK(IsGroup(groups, 1, {-2, 0}, west));
    CHECK(IsGroup(groups, 2, {0, 0}, origin));
    CHECK(IsGroup(groups, 3, {1, 0}, east));

    auto empty = TerrainPolyteGroups::Create(PolyteQuads, {});
    REQUIRE(empty);
    CHECK(empty.Value().Count() == 0);
}

// 작은 쪽에 component를 더해도 앞에 있던 묶음의 자리와 component가 그대로다.
TEST(Terrain_PolyteGroupsStayWhenTerrainGrows) {
    const IntVec2 cells[] = {{-1, -1}, {0, 0}, {1, 0}, {8, 0}};
    Array<IntVec2> bases(TerrainAllocator());
    REQUIRE(MakeBases(Span<const IntVec2>(cells + 1, 3), PolyteQuads, bases));
    auto before = TerrainPolyteGroups::Create(PolyteQuads, bases.View());
    REQUIRE(before);
    REQUIRE(before.Value().Count() == 2);
    REQUIRE(MakeBases(cells, PolyteQuads, bases));
    auto after = TerrainPolyteGroups::Create(PolyteQuads, bases.View());
    REQUIRE(after);
    REQUIRE(after.Value().Count() == 3);
    const int32 first[] = {0, 1};
    const int32 firstMoved[] = {1, 2};
    const int32 second[] = {2};
    const int32 secondMoved[] = {3};
    CHECK(IsGroup(before.Value(), 0, {0, 0}, first) &&
          IsGroup(after.Value(), 1, {0, 0}, firstMoved));
    CHECK(IsGroup(before.Value(), 1, {1, 0}, second) &&
          IsGroup(after.Value(), 2, {1, 0}, secondMoved));
}

// 큰 component는 적게 묶는다. 어느 크기에서도 묶음의 한 변은 1020 quad를 넘지 않는다.
TEST(Terrain_PolyteGroupsOfLargeComponents) {
    static_assert(TerrainPolyteGroups::Side(63) == 8 && TerrainPolyteGroups::Side(126) == 8 &&
                  TerrainPolyteGroups::Side(127) == 8);
    static_assert(TerrainPolyteGroups::Side(254) == 4 && TerrainPolyteGroups::Side(255) == 4);
    static_assert(TerrainPolyteGroups::Side(510) == 2);
    static_assert(TerrainPolyteGroups::GroupCell({-1, 9}, 8) == IntVec2(-1, 1));
    static_assert(TerrainPolyteGroups::GroupCell({-8, -9}, 8) == IntVec2(-1, -2));
    for (int32 quads = TerrainSizing::MinSubsectionSizeQuads;
         quads <= TerrainSizing::MaxSubsectionSizeQuads * TerrainSizing::MaxNumSubsections;
         ++quads) {
        CHECK(!TerrainSizing::IsValidComponentSizeQuads(quads) ||
              TerrainPolyteGroups::Side(quads) * quads <= 1020);
    }

    constexpr int32 LargeQuads = 254;
    const IntVec2 cells[] = {{3, 0}, {4, 0}};
    Array<IntVec2> bases(TerrainAllocator());
    REQUIRE(MakeBases(cells, LargeQuads, bases));
    auto groups = TerrainPolyteGroups::Create(LargeQuads, bases.View());
    REQUIRE(groups);
    CHECK(groups.Value().Count() == 2);
}

TEST(Terrain_PolyteGroupsRejectBadInput) {
    const IntVec2 aligned[] = {{0, 0}};
    const IntVec2 loose[] = {{1, 0}};
    const IntVec2 repeated[] = {{63, 0}, {63, 0}};
    CHECK(GroupError(64, aligned) == ErrorCode::InvalidArgument);
    CHECK(GroupError(PolyteQuads, loose) == ErrorCode::InvalidArgument);
    CHECK(GroupError(PolyteQuads, repeated) == ErrorCode::InvalidArgument);
}

// 묶음의 원점까지 int32에 들어야 한다.
TEST(Terrain_PolyteGroupsRejectFarCells) {
    constexpr int32 Lowest = NumericLimits<int32>::Min() / PolyteQuads;
    constexpr int32 Highest = NumericLimits<int32>::Max() / PolyteQuads;
    constexpr int32 LowestGroup = NumericLimits<int32>::Min() / (PolyteQuads * 8) * 8;
    static_assert(!TerrainPolyteGroups::IsPlaceable({Lowest, 0}, PolyteQuads));
    static_assert(!TerrainPolyteGroups::IsPlaceable({0, Lowest}, PolyteQuads));
    static_assert(!TerrainPolyteGroups::IsPlaceable({Highest, 0}, PolyteQuads));
    static_assert(TerrainPolyteGroups::IsPlaceable({LowestGroup, 0}, PolyteQuads));
    static_assert(!TerrainPolyteGroups::IsPlaceable({LowestGroup - 1, 0}, PolyteQuads));
    static_assert(TerrainPolyteGroups::IsPlaceable({0, Highest - 1}, PolyteQuads));
    const IntVec2 low[] = {{LowestGroup * PolyteQuads, 0}};
    const IntVec2 tooLow[] = {{Lowest * PolyteQuads, 0}};
    const IntVec2 tooHigh[] = {{0, Highest * PolyteQuads}};
    CHECK(TerrainPolyteGroups::Create(PolyteQuads, low));
    CHECK(GroupError(PolyteQuads, tooLow) == ErrorCode::InvalidArgument);
    CHECK(GroupError(PolyteQuads, tooHigh) == ErrorCode::InvalidArgument);
}

// 글은 고정이다: 바뀌면 만들어 둔 메시의 id가 모두 달라진다.
TEST(Terrain_PolyteRecipeRoundTrip) {
    SystemAllocator allocator;
    const TerrainPolyteRecipe recipe = SampleRecipe();
    String text(allocator);
    REQUIRE(recipe.Encode(allocator, text));
    CHECK(text.View() == PolyteRecipeText);
    auto read = TerrainPolyteRecipe::Parse(allocator, text.View());
    REQUIRE(read);
    CHECK(read.Value().terrainGuid == recipe.terrainGuid);
    CHECK(read.Value().firstCell == recipe.firstCell);
    CHECK(read.Value().settings == recipe.settings);
    CHECK(read.Value().contentHash == recipe.contentHash);

    // skirt가 없는 것과 깊이가 0인 것은 다르다.
    TerrainPolyteRecipe bare = recipe;
    bare.settings.hasSkirt = false;
    bare.settings.skirtDepth = 0.0f;
    bare.settings.maxEdgeLengthFactor = 0.3f;
    REQUIRE(bare.Encode(allocator, text));
    CHECK(text.View().Contains("|2,1,6,0.3,-|"));
    read = TerrainPolyteRecipe::Parse(allocator, text.View());
    REQUIRE(read);
    CHECK(read.Value().settings == bare.settings);
    bare.settings.hasSkirt = true;
    REQUIRE(bare.Encode(allocator, text));
    CHECK(text.View().Contains("|2,1,6,0.3,0|"));
}

TEST(Terrain_PolyteRecipeRejects) {
    SystemAllocator allocator;
    // 앞 조각과 뒤 조각 사이의 원래 글을 바꾼 글이다.
    struct Change {
        StringView from;
        StringView to;
    };
    const Change changes[] = {
        {"01234567-89ab", "01234567-89aX"},
        {"01234567-89ab-cdef-0123-456789abcdef", "00000000-0000-0000-0000-000000000000"},
        {"-3,12", "-3"},
        {"-3,12", "-3,12,0"},
        {"-3,12", "-3,+12"},
        {"-3,12", "-3,012"},
        {"-3,12", "-3, 12"},
        {"-3,12", "-3,99999999999"},
        {"2,1,6", "3,1,6"},
        {"2,1,6", "2,-1,6"},
        {"2,1,6", "2,1,44"},
        {"2,1,6", "2,1,-21"},
        {"16,0.1", "16"},
        {"16,0.1", "16.0,0.1"},
        {"16,0.1", "inf,0.1"},
        {"16,0.1", "16,nan"},
        {"16,0.1", "16,-0.1"},
        {"16,0.1", "16,"},
        {"0002", "00zz"},
        {"0002", "0002|"},
        {"0002", "02"},
    };
    REQUIRE(TerrainPolyteRecipe::Parse(allocator, PolyteRecipeText));
    for (const Change& change : changes) {
        const usize at = PolyteRecipeText.Find(change.from);
        REQUIRE(at != StringView::NotFound);
        const usize after = at + change.from.ByteCount();
        String text(allocator);
        REQUIRE(text.TryAppend(PolyteRecipeText.SliceBytes(0, at)));
        REQUIRE(text.TryAppend(change.to));
        REQUIRE(text.TryAppend(
            PolyteRecipeText.SliceBytes(after, PolyteRecipeText.ByteCount() - after)));
        CHECK(TerrainPolyteRecipe::Parse(allocator, text.View()).Error() ==
              ErrorCode::InvalidArgument);
    }

    CHECK(TerrainPolyteRecipe::Parse(allocator, "").Error() == ErrorCode::InvalidArgument);

    // 쓰지 못하는 값은 out을 건드리지 않는다.
    String kept(allocator);
    REQUIRE(kept.TryAssign("kept"));
    TerrainPolyteRecipe unnamed = SampleRecipe();
    unnamed.terrainGuid = Guid{};
    CHECK(unnamed.Encode(allocator, kept).Error() == ErrorCode::InvalidArgument);
    TerrainPolyteRecipe hiddenDepth = SampleRecipe();
    hiddenDepth.settings.hasSkirt = false;
    CHECK(hiddenDepth.Encode(allocator, kept).Error() == ErrorCode::InvalidArgument);
    CHECK(kept.View() == "kept");
}

TEST(Terrain_PolyteRecipeAllocationFailures) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    bool encoded = false;
    bool parsed = false;
    for (uint64 attempt = 1; attempt < MaxPolyteAttempts && !(encoded && parsed); ++attempt) {
        String text(failing);
        failing.FailOnAttempt(attempt);
        const Result<void> written = SampleRecipe().Encode(failing, text);
        failing.DisableFailure();
        encoded = written.IsOk();
        CHECK(encoded || (written.Error() == ErrorCode::OutOfMemory && text.View().IsEmpty()));
        failing.FailOnAttempt(attempt);
        const auto read = TerrainPolyteRecipe::Parse(failing, PolyteRecipeText);
        failing.DisableFailure();
        parsed = read.IsOk();
        CHECK(parsed || read.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(encoded && parsed);
}

#if ROCKS_WITH_EDITOR_DATA
namespace {

// proxy의 값과 scale로 정한 설정이다. 정하지 못하면 오류를 error에 둔다.
TerrainPolyteSettings DecideWith(World& world, ObjectHandle terrain, const Vec3d& scale,
                                 ErrorCode& error) noexcept {
    TerrainPolyteSettings settings;
    error = ErrorCode::NotFound;
    (void)world.With<TerrainProxy>(terrain, [&](TerrainProxy& proxy) noexcept {
        auto decided = TerrainPolyteSettings::Decide(proxy, scale);
        error = decided ? ErrorCode::None : decided.Error();
        if (decided) {
            settings = decided.Value();
        }
    });
    return settings;
}

// component 하나의 재료다. 높이가 seed마다 다르다.
bool FillPolyteData(TerrainComponentEditData& out, uint16 seed) noexcept {
    auto made = TerrainComponentEditData::TryCreate(PolyteSmallQuads);
    if (!made) {
        return false;
    }

    out = Move(made.Value());
    for (usize index = 0; index < out.VertexCount(); ++index) {
        out.merged.heights[index] = static_cast<uint16>(seed + index);
    }

    return true;
}

// layer의 weight 평면을 value로 채워 더한다.
bool AddPolyteWeights(TerrainComponentEditData& data, AssetId layer, uint8 value) noexcept {
    TerrainMergedWeights weights;
    weights.layerInfo = layer;
    if (!weights.weights.TryResize(data.VertexCount())) {
        return false;
    }

    for (uint8& weight : weights.weights) {
        weight = value;
    }

    return data.merged.weights.TryPushBack(Move(weights)).IsOk();
}

ContentHash PolyteHash(const TerrainPolyteSettings& settings,
                       Span<const TerrainPolyteSource> sources) noexcept {
    auto hash = TerrainPolyteContentHash(settings, sources);
    CHECK(hash);
    return hash ? hash.Value() : ContentHash{};
}

} // namespace

// 정밀도는 UE와 같이 log2(가장 큰 축 scale) + 속성을 0 쪽으로 자른 값이다.
TEST(Terrain_PolyteSettingsDecide) {
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto spawned = world.SpawnActor<Terrain>();
    REQUIRE(spawned);
    const ObjectHandle terrain = spawned.Value();
    ErrorCode error = ErrorCode::None;
    const auto change = [&](auto&& body) noexcept {
        CHECK(world.With<TerrainProxy>(terrain, body));
    };
    const auto precision = [&](const Vec3d& scale, int32 property) noexcept {
        change([&](TerrainProxy& proxy) noexcept { proxy.polytePositionPrecision = property; });
        const TerrainPolyteSettings settings = DecideWith(world, terrain, scale, error);
        CHECK(error == ErrorCode::None);
        return settings.positionPrecision;
    };

    const TerrainPolyteSettings initial =
        DecideWith(world, terrain, Vec3d(100.0, 100.0, 100.0), error);
    REQUIRE(error == ErrorCode::None);
    CHECK(initial.numSubsections == 1 && initial.lodIndex == 0 && initial.positionPrecision == 6);
    CHECK(initial.maxEdgeLengthFactor == 16.0f);
    CHECK(!initial.hasSkirt && initial.skirtDepth == 0.0f);

    CHECK(precision(Vec3d(1.0, 1.0, 1.0), 0) == 0);
    CHECK(precision(Vec3d(1.0, -128.0, 3.0), 0) == 7);
    CHECK(precision(Vec3d(1.0, 2.0, 100.0), 3) == 9);
    CHECK(precision(Vec3d(0.5, 0.5, 0.5), 0) == -1);
    CHECK(precision(Vec3d(0.3, 0.3, 0.3), 0) == -1);
    CHECK(precision(Vec3d(0.3, 0.3, 0.3), 1) == 0);
    CHECK(precision(Vec3d(0.3, 0.3, 0.3), 2) == 0);
    constexpr int32 Largest = NumericLimits<int32>::Max();
    constexpr int32 Smallest = NumericLimits<int32>::Min();
    CHECK(precision(Vec3d(100.0, 1.0, 1.0), Largest) ==
          TerrainPolyteSettings::MaxPositionPrecision);
    CHECK(precision(Vec3d(0.3, 0.3, 0.3), Smallest) == TerrainPolyteSettings::MinPositionPrecision);

    // LOD는 subsection 크기(기본 63)가 허락하는 데까지다.
    static_assert(TerrainPolyteSettings::MaxLodIndex(63) == 5);
    static_assert(TerrainPolyteSettings::MaxLodIndex(7) == 2);
    const Vec3d scale(100.0, 100.0, 100.0);
    change([](TerrainProxy& proxy) noexcept { proxy.polyteLodIndex = 20; });
    CHECK(DecideWith(world, terrain, scale, error).lodIndex == 5);
    change([](TerrainProxy& proxy) noexcept { proxy.polyteLodIndex = -1; });
    CHECK(DecideWith(world, terrain, scale, error).lodIndex == 0);

    change([](TerrainProxy& proxy) noexcept {
        proxy.polyteSkirtEnabled = true;
        proxy.polyteSkirtDepth = 0.25f;
        proxy.polyteMaxEdgeLengthFactor = 4.0f;
    });
    TerrainPolyteSettings settings = DecideWith(world, terrain, scale, error);
    CHECK(settings.hasSkirt && settings.skirtDepth == 0.25f);
    CHECK(settings.maxEdgeLengthFactor == 4.0f);
    change([](TerrainProxy& proxy) noexcept {
        proxy.polyteSkirtDepth = -1.0f;
        proxy.polyteMaxEdgeLengthFactor = -0.0f;
    });
    settings = DecideWith(world, terrain, scale, error);
    CHECK(error == ErrorCode::None && TerrainPolyteSettings::Validate(settings));
    CHECK(settings.hasSkirt && settings.skirtDepth == 0.0f);

    // 쓸 수 없는 scale과 실수다.
    constexpr double Infinity = platform::BitCast<double>(uint64{0x7ff0000000000000});
    for (const Vec3d& bad : {Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, Infinity, 1.0)}) {
        (void)DecideWith(world, terrain, bad, error);
        CHECK(error == ErrorCode::InvalidArgument);
    }

    change([](TerrainProxy& proxy) noexcept {
        proxy.polyteSkirtDepth = platform::BitCast<float>(uint32{0x7f800000});
    });
    (void)DecideWith(world, terrain, scale, error);
    CHECK(error == ErrorCode::InvalidArgument);
    REQUIRE(world.Shutdown());
}

// 모양을 바꾸는 값마다 해시가 바뀐다. 칠한 layer는 모양이 아니다.
TEST(Terrain_PolyteContentHashFollowsTheShape) {
    TerrainComponentEditData first;
    TerrainComponentEditData second;
    REQUIRE(FillPolyteData(first, 100));
    REQUIRE(FillPolyteData(second, 200));
    const TerrainPolyteSource sources[] = {{{0, 0}, &first}, {{1, 0}, &second}};
    TerrainPolyteSettings settings;
    const ContentHash base = PolyteHash(settings, sources);
    CHECK(base == PolyteHash(settings, sources));
    CHECK(!(base == ContentHash{}));

    const auto changedBy = [&](auto&& change) noexcept {
        TerrainPolyteSettings copy = settings;
        change(copy);
        return !(PolyteHash(copy, sources) == base);
    };
    CHECK(changedBy([](TerrainPolyteSettings& value) noexcept { value.lodIndex = 1; }));
    CHECK(changedBy([](TerrainPolyteSettings& value) noexcept { value.positionPrecision = 1; }));
    CHECK(changedBy([](TerrainPolyteSettings& value) noexcept { value.maxEdgeLengthFactor = 8; }));
    CHECK(changedBy([](TerrainPolyteSettings& value) noexcept { value.hasSkirt = true; }));

    // 칸, 수, 순서가 다른 재료다.
    const TerrainPolyteSource moved[] = {{{0, 0}, &first}, {{0, 1}, &second}};
    CHECK(!(PolyteHash(settings, moved) == base));
    CHECK(!(PolyteHash(settings, Span<const TerrainPolyteSource>(sources, 1)) == base));

    const auto editedBy = [&](auto&& edit, auto&& undo) noexcept {
        edit();
        const bool isChanged = !(PolyteHash(settings, sources) == base);
        undo();
        return isChanged && PolyteHash(settings, sources) == base;
    };
    CHECK(editedBy([&] { ++second.merged.heights[63]; }, [&] { --second.merged.heights[63]; }));
    CHECK(editedBy([&] { ++first.merged.normalX[5]; }, [&] { --first.merged.normalX[5]; }));
    CHECK(editedBy([&] { ++first.merged.normalY[5]; }, [&] { --first.merged.normalY[5]; }));

    // 구멍이 아닌 칠은 넣지 않는다. 모두 0인 구멍 layer는 없는 것과 같다.
    REQUIRE(AddPolyteWeights(first, PolyteGrass, 255));
    REQUIRE(AddPolyteWeights(first, EngineTerrainHoleLayerId, 0));
    CHECK(PolyteHash(settings, sources) == base);
    first.merged.weights[1].weights[9] = 200;
    CHECK(!(PolyteHash(settings, sources) == base));
}

TEST(Terrain_PolyteContentHashRejects) {
    TerrainComponentEditData first;
    TerrainComponentEditData second;
    REQUIRE(FillPolyteData(first, 100));
    REQUIRE(FillPolyteData(second, 200));
    auto larger = TerrainComponentEditData::TryCreate(15);
    REQUIRE(larger);
    const TerrainPolyteSettings settings;
    const auto error = [&](const TerrainPolyteSettings& value,
                           Span<const TerrainPolyteSource> sources) noexcept {
        return TerrainPolyteContentHash(value, sources).Error();
    };
    const TerrainPolyteSource good[] = {{{0, 0}, &first}, {{1, 0}, &second}};
    const TerrainPolyteSource swapped[] = {{{1, 0}, &second}, {{0, 0}, &first}};
    const TerrainPolyteSource repeated[] = {{{0, 0}, &first}, {{0, 0}, &second}};
    const TerrainPolyteSource missing[] = {{{0, 0}, &first}, {{1, 0}, nullptr}};
    const TerrainPolyteSource apart[] = {{{7, 0}, &first}, {{8, 0}, &second}};
    const TerrainPolyteSource mixed[] = {{{0, 0}, &first}, {{1, 0}, &larger.Value()}};
    REQUIRE(TerrainPolyteContentHash(settings, good));
    CHECK(error(settings, {}) == ErrorCode::InvalidArgument);
    CHECK(error(settings, swapped) == ErrorCode::InvalidArgument);
    CHECK(error(settings, repeated) == ErrorCode::InvalidArgument);
    CHECK(error(settings, missing) == ErrorCode::InvalidArgument);
    CHECK(error(settings, apart) == ErrorCode::InvalidArgument);
    CHECK(error(settings, mixed) == ErrorCode::InvalidArgument);
    const TerrainPolyteSource far[] = {{{NumericLimits<int32>::Max(), 0}, &first}};
    CHECK(error(settings, far) == ErrorCode::InvalidArgument);

    // component가 7 quad이면 subsection은 하나, LOD는 2까지다.
    TerrainPolyteSettings bad = settings;
    bad.numSubsections = 2;
    CHECK(error(bad, good) == ErrorCode::InvalidArgument);
    bad = settings;
    bad.lodIndex = 3;
    CHECK(error(bad, good) == ErrorCode::InvalidArgument);
    bad.lodIndex = 2;
    CHECK(TerrainPolyteContentHash(bad, good));

    REQUIRE(second.merged.heights.TryResize(3));
    CHECK(error(settings, good) == ErrorCode::InvalidArgument);
}

// 구멍을 칠하지 않은 것과 모두 0인 것은 같다.
TEST(Terrain_PolyteSourceHoleWeights) {
    TerrainComponentEditData data;
    REQUIRE(FillPolyteData(data, 100));
    const TerrainPolyteSource source{{0, 0}, &data};
    CHECK(source.HoleWeights().IsEmpty());
    REQUIRE(AddPolyteWeights(data, PolyteGrass, 255));
    REQUIRE(AddPolyteWeights(data, EngineTerrainHoleLayerId, 0));
    CHECK(source.HoleWeights().IsEmpty());
    data.merged.weights[1].weights[9] = 1;
    REQUIRE(source.HoleWeights().Size() == data.VertexCount());
    CHECK(source.HoleWeights()[9] == 1 && source.HoleWeights()[8] == 0);
}

// 메시의 원점은 묶음 칸의 첫 자리다. 큰 component는 묶음이 작다.
TEST(Terrain_PolyteGroupOrigins) {
    static_assert(TerrainPolyteGroups::OriginQuads({0, 0}, 63) == IntVec2(0, 0));
    static_assert(TerrainPolyteGroups::OriginQuads({9, -1}, 63) == IntVec2(504, -504));
    static_assert(TerrainPolyteGroups::OriginQuads({9, -1}, 254) == IntVec2(2032, -1016));
    static_assert(TerrainPolyteGroups::OriginQuads({9, -1}, 510) == IntVec2(4080, -1020));
}
#endif

} // namespace rocks::test::terrain_polyte_tests_file
