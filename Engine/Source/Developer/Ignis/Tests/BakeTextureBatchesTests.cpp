// 텍스처 묶음 나누기 시험이다(Docs/Design/Ignis 14.9.4절 "빌드"): 새 텍스처는 사슬의 세 배와 입력,
// 바로 앞 묶음에서 남는 텍스처는 사슬만 센다. 상한을 넘는 조합은 혼자 한 묶음이다.
#include "../Private/Texture/BakeTextureBatches.h"

#include <Core/Math/Color.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace bake_texture_batches_tests_file {

using namespace rocks::bake_texture;

namespace {

constexpr uint64 Chain = 10;
constexpr uint64 Input = 5;
// 새 텍스처 하나의 예상 byte다.
constexpr uint64 NewTexture = Chain * 3 + Input;
constexpr uint32 First[] = {0};
constexpr uint32 Second[] = {1};
constexpr uint32 Third[] = {2};
constexpr uint32 FirstTwo[] = {0, 1};
constexpr uint32 LastTwo[] = {1, 2};
constexpr BakeTextureCost Costs[] = {{Chain, Input}, {Chain, Input}, {Chain, Input}};

struct Planner {
    explicit Planner(uint64 limit) noexcept : batches(allocator, limit) {
        ready = batches.Initialize(Span<const BakeTextureCost>(Costs, 3)).IsOk();
    }

    template <usize Count>
    uint32 Place(const uint32 (&textures)[Count]) noexcept {
        return batches.Place(Span<const uint32>(textures, Count));
    }

    SystemAllocator allocator;
    BakeTextureBatchPlanner batches;
    bool ready = false;
};

} // namespace

// 상한에 꼭 맞으면 한 묶음이고, 1 byte 모자라면 나눈다. 같은 묶음의 텍스처는 다시 세지 않는다.
TEST(BakeTextureBatches_Limit) {
    Planner exact(NewTexture * 2);
    REQUIRE(exact.ready);
    CHECK(exact.Place(First) == 0);
    CHECK(exact.Place(Second) == 0);
    CHECK(exact.Place(FirstTwo) == 0);
    CHECK(exact.Place(Third) == 1);

    Planner tight(NewTexture * 2 - 1);
    REQUIRE(tight.ready);
    CHECK(tight.Place(First) == 0);
    CHECK(tight.Place(Second) == 1);
}

// 앞 묶음에서 남는 텍스처는 다시 빌드하지 않으므로 사슬만 센다. 한 묶음을 건너뛰면 새 텍스처다.
TEST(BakeTextureBatches_KeptTexture) {
    // 상한은 새 텍스처 둘보다 1 byte 작다.
    Planner planner(NewTexture * 2 - 1);
    REQUIRE(planner.ready);
    CHECK(planner.Place(Second) == 0);
    CHECK(planner.Place(First) == 1);
    // 1번은 묶음 0에서 남아 사슬만 든다.
    CHECK(planner.Place(Second) == 1);
    // 2번은 새 텍스처라 넘친다.
    CHECK(planner.Place(Third) == 2);
    CHECK(planner.Place(LastTwo) == 2);
    // 0번도 바로 앞 묶음에서 남아 사슬만 들어 자리가 있다.
    CHECK(planner.Place(FirstTwo) == 2);
}

// 텍스처를 쓰지 않는 조합은 묶음을 바꾸지 않고, 혼자 넘는 조합은 혼자 한 묶음이다.
TEST(BakeTextureBatches_EmptyAndOversized) {
    Planner planner(1);
    REQUIRE(planner.ready);
    CHECK(planner.batches.Place({}) == 0);
    CHECK(planner.Place(FirstTwo) == 0);
    CHECK(planner.batches.Place({}) == 0);
    CHECK(planner.Place(First) == 0);
    CHECK(planner.Place(LastTwo) == 1);
    CHECK(planner.Place(First) == 2);
}

// 사슬 byte: 4 × 2 원본은 4 × 2, 2 × 1, 1 × 1 texel(RGBA32F)이고 입력은 bulk 크기다. cube는 면마다
// 센다. 쿠킹 텍스처는 저장된 mip만 센다.
TEST(BakeTextureBatches_Cost) {
    SystemAllocator allocator;
    BakeTextureSource source(allocator);
    source.sizeX = 4;
    source.sizeY = 2;
    source.sizeZ = 1;
    source.slices = 1;
    source.mips = 1;
    source.sourceBulk.rawBytes = Input;
    constexpr uint64 Texels = 4 * 2 + 2 * 1 + 1;
    const BakeTextureCost plane = BakeTextureCostOf(source);
    CHECK(plane.chainBytes == Texels * sizeof(LinearColor));
    CHECK(plane.inputBytes == Input);

    constexpr uint32 CubeFaces = 6;
    source.slices = CubeFaces;
    CHECK(BakeTextureCostOf(source).chainBytes == Texels * CubeFaces * sizeof(LinearColor));

    source.slices = 1;
    source.cooked = true;
    TextureMipData mip;
    mip.byteSize = Chain;
    REQUIRE(source.platform.mips.TryPushBack(mip).IsOk());
    const BakeTextureCost cooked = BakeTextureCostOf(source);
    CHECK(cooked.chainBytes == 4 * 2 * sizeof(LinearColor));
    CHECK(cooked.inputBytes == Chain);
}

} // namespace bake_texture_batches_tests_file
