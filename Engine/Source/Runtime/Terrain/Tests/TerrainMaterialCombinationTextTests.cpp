#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Terrain/Render/TerrainMaterialCombinationText.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 지형 조합 레시피 값의 시험이다(Docs/Design/Terrain 14.5.1절): 정규형, escape, 거부, 할당 실패.
using namespace rocks;
namespace terrain_material_combination_text_tests_file {

namespace {

constexpr uint64 MaxEncodeAttempts = 64;

ErrorCode EncodeError(Span<const TerrainCombinationLayer> layers) noexcept {
    SystemAllocator allocator;
    String text(allocator);
    return EncodeTerrainMaterialCombination(allocator, layers, TerrainCombinationKind::Heightmap,
                                            text)
        .Error();
}

} // namespace

// 순서와 대소문자가 달라도 같은 글이다. 글이 바뀌면 이미 쿠킹한 조합의 id가 모두 달라진다.
TEST(TerrainMaterialCombinationText_IsCanonical) {
    SystemAllocator allocator;
    const TerrainCombinationLayer sorted[] = {{"grass", 0}, {"rock", 1}, {"snow", 12}};
    const TerrainCombinationLayer mixed[] = {{"SNOW", 12}, {"Grass", 0}, {"rocK", 1}};
    for (const Span<const TerrainCombinationLayer> layers :
         {Span<const TerrainCombinationLayer>(sorted),
          Span<const TerrainCombinationLayer>(mixed)}) {
        String text(allocator);
        REQUIRE(EncodeTerrainMaterialCombination(allocator, layers,
                                                 TerrainCombinationKind::Heightmap, text));
        CHECK(text.View() == "0:grass,1:rock,12:snow");
    }

    String empty(allocator);
    REQUIRE(empty.TryAssign("old"));
    REQUIRE(
        EncodeTerrainMaterialCombination(allocator, {}, TerrainCombinationKind::Heightmap, empty));
    CHECK(empty.View().IsEmpty());

    // ASCII가 아닌 이름은 그대로 둔다.
    const TerrainCombinationLayer korean[] = {{"바위", 4294967295u}};
    String text(allocator);
    REQUIRE(EncodeTerrainMaterialCombination(allocator, korean, TerrainCombinationKind::Heightmap,
                                             text));
    CHECK(text.View() == "4294967295:바위");
}

// 구분자와 제어 문자는 '%'와 대문자 16진 두 자리다. ':'는 첫 번째만 구분자라 그대로 둔다.
TEST(TerrainMaterialCombinationText_EscapesSeparators) {
    SystemAllocator allocator;
    const TerrainCombinationLayer layers[] = {{"a,b", 0}, {"c%d", 1}, {"e\nf\x7f", 2}, {"g:h", 3}};
    String text(allocator);
    REQUIRE(EncodeTerrainMaterialCombination(allocator, layers, TerrainCombinationKind::Heightmap,
                                             text));
    CHECK(text.View() == "0:a%2Cb,1:c%25d,2:e%0Af%7F,3:g:h");
    const TerrainCombinationLayer korean[] = {{"젖은,Grass%흙", 0}};
    REQUIRE(EncodeTerrainMaterialCombination(allocator, korean, TerrainCombinationKind::Heightmap,
                                             text));
    CHECK(text.View() == "0:젖은%2Cgrass%25흙");
}

// 종류의 마커는 맨 앞이고, 마커가 없는 글은 마커가 생기기 전과 같다.
TEST(TerrainMaterialCombinationText_KindMarkers) {
    SystemAllocator allocator;
    const TerrainCombinationLayer layers[] = {{"hole", 1}, {"grass", 0}};
    String text(allocator);
    REQUIRE(EncodeTerrainMaterialCombination(allocator, layers,
                                             TerrainCombinationKind::HeightmapHoles, text));
    CHECK(text.View() == "holes,0:grass,1:hole");
    REQUIRE(EncodeTerrainMaterialCombination(allocator, layers, TerrainCombinationKind::Heightmap,
                                             text));
    CHECK(text.View() == "0:grass,1:hole");
    REQUIRE(EncodeTerrainMaterialCombination(allocator, {}, TerrainCombinationKind::HeightmapHoles,
                                             text));
    CHECK(text.View() == "holes");
    REQUIRE(
        EncodeTerrainMaterialCombination(allocator, layers, TerrainCombinationKind::Polyte, text));
    CHECK(text.View() == "polyte,0:grass,1:hole");
    REQUIRE(EncodeTerrainMaterialCombination(allocator, {}, TerrainCombinationKind::Polyte, text));
    CHECK(text.View() == "polyte");
    // 마커와 같은 이름의 layer는 번호가 앞에 와서 섞이지 않는다. '|'는 그대로 둔다.
    const TerrainCombinationLayer named[] = {{"holes", 0}, {"Polyte", 1}, {"wet|a,b", 2}};
    REQUIRE(EncodeTerrainMaterialCombination(allocator, named, TerrainCombinationKind::Heightmap,
                                             text));
    CHECK(text.View() == "0:holes,1:polyte,2:wet|a%2Cb");
    REQUIRE(
        EncodeTerrainMaterialCombination(allocator, named, TerrainCombinationKind::Polyte, text));
    CHECK(text.View() == "polyte,0:holes,1:polyte,2:wet|a%2Cb");
}

// 같은 이름은 번호가 다르면 번호 순으로 둘 다 적고, 번호까지 같으면 하나다.
TEST(TerrainMaterialCombinationText_RepeatedNames) {
    SystemAllocator allocator;
    const TerrainCombinationLayer layers[] = {
        {"Grass", 10}, {"rock", 1}, {"grass", 2}, {"GRASS", 2}};
    String text(allocator);
    REQUIRE(EncodeTerrainMaterialCombination(allocator, layers, TerrainCombinationKind::Heightmap,
                                             text));
    CHECK(text.View() == "2:grass,10:grass,1:rock");
}

TEST(TerrainMaterialCombinationText_RejectsBadNames) {
    const char broken[] = {'\xc3', '('};
    const TerrainCombinationLayer unnamed[] = {{"grass", 0}, {"", 1}};
    const TerrainCombinationLayer invalid[] = {{StringView(broken, sizeof(broken)), 0}};
    CHECK(EncodeError(unnamed) == ErrorCode::InvalidArgument);
    CHECK(EncodeError(invalid) == ErrorCode::InvalidArgument);
}

TEST(TerrainMaterialCombinationText_AllocationFailures) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    const TerrainCombinationLayer layers[] = {
        {"A layer name that does not fit in any inline text buffer of this function", 0},
        {"Another layer name that does not fit in any inline text buffer of this function", 1}};
    bool encoded = false;
    for (uint64 attempt = 1; attempt < MaxEncodeAttempts && !encoded; ++attempt) {
        String text(failing);
        failing.FailOnAttempt(attempt);
        const Result<void> result = EncodeTerrainMaterialCombination(
            failing, layers, TerrainCombinationKind::HeightmapHoles, text);
        failing.DisableFailure();
        encoded = result.IsOk();
        CHECK(encoded || (result.Error() == ErrorCode::OutOfMemory && text.View().IsEmpty()));
    }

    CHECK(encoded);
}

} // namespace terrain_material_combination_text_tests_file
