#include <Core/Memory/SystemAllocator.h>
#include <Renderer/VirtualTextureDamage.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 다시 그릴 범위를 모으는 규칙의 시험이다(Docs/Design/VirtualTexture 8.3절).
using namespace rocks;
using namespace rocks::render;

namespace virtual_texture_damage_tests_file {

constexpr RenderVirtualTextureId Textures[] = {RenderVirtualTextureId{AssetId{Guid{0x4454, 1}}},
                                               RenderVirtualTextureId{AssetId{Guid{0x4454, 2}}}};

// 한 변이 10 cm이고 X로 at만큼 떨어진 상자다.
Box<double> Cube(double at, double size = 10.0) noexcept {
    return Box<double>(Vec3d(at, 0.0, 0.0), Vec3d(at + size, size, size));
}

Span<const RenderVirtualTextureId> First() noexcept {
    return Span<const RenderVirtualTextureId>(Textures, 1);
}

} // namespace virtual_texture_damage_tests_file

using namespace virtual_texture_damage_tests_file;

TEST(VirtualTextureDamage_KeepsTexturesAndPrioritiesApart) {
    SystemAllocator allocator;
    VirtualTextureDamage damage(allocator);
    CHECK(damage.IsEmpty());
    damage.Add(Textures, Cube(0.0), false);
    damage.Add(First(), Cube(0.0), true);
    damage.Add({}, Cube(500.0), false);
    REQUIRE(damage.Textures().Size() == 2);
    const VirtualTextureDamage::Texture& first = damage.Textures()[0];
    const VirtualTextureDamage::Texture& second = damage.Textures()[1];
    CHECK(first.texture == Textures[0] && second.texture == Textures[1]);
    // 같은 자리라도 우선순위마다 따로 갖는다.
    CHECK(first.Boxes(false).Size() == 1 && first.Boxes(true).Size() == 1);
    CHECK(second.Boxes(false).Size() == 1 && second.Boxes(true).IsEmpty());

    damage.Clear();
    CHECK(damage.IsEmpty() && damage.Textures().IsEmpty());
}

TEST(VirtualTextureDamage_DropsCoveredAndInvalidBoxes) {
    SystemAllocator allocator;
    VirtualTextureDamage damage(allocator);
    damage.Add(First(), Box<double>::Empty(), false);
    CHECK(damage.IsEmpty());
    damage.Add(First(), Cube(0.0), false);
    damage.Add(First(), Cube(2.0, 5.0), false);
    REQUIRE(damage.Textures().Size() == 1);
    CHECK(damage.Textures()[0].Boxes(false).Size() == 1);
    damage.Add(First(), Cube(50.0), false);
    CHECK(damage.Textures()[0].Boxes(false).Size() == 2);
    // 둘을 모두 덮는 상자가 오면 하나만 남는다.
    damage.Add(First(), Cube(-10.0, 100.0), false);
    REQUIRE(damage.Textures()[0].Boxes(false).Size() == 1);
    CHECK(damage.Textures()[0].Boxes(false)[0].max.x == 90.0);
}

// 상한을 넘으면 가까운 둘을 합친다. 먼 상자끼리 합쳐 사이를 모두 다시 그리지 않는다.
TEST(VirtualTextureDamage_MergesTheClosestPairWhenFull) {
    SystemAllocator allocator;
    VirtualTextureDamage damage(allocator);
    for (uint32 index = 0; index < VirtualTextureDamage::MaxBoxes; ++index) {
        damage.Add(First(), Cube(1000.0 * index), false);
    }

    damage.Add(First(), Cube(3020.0), false);
    const Span<const Box<double>> boxes = damage.Textures()[0].Boxes(false);
    REQUIRE(boxes.Size() == VirtualTextureDamage::MaxBoxes);
    CHECK(boxes[3].min.x == 3000.0 && boxes[3].max.x == 3030.0);
    CHECK(boxes[2].max.x == 2010.0 && boxes[4].min.x == 4000.0);

    // 이미 있던 둘이 더 가까우면 그 둘을 합치고 새것에 자리를 준다.
    VirtualTextureDamage other(allocator);
    other.Add(First(), Cube(15.0), false);
    for (uint32 index = 0; index + 1 < VirtualTextureDamage::MaxBoxes; ++index) {
        other.Add(First(), Cube(1000.0 * index), false);
    }

    other.Add(First(), Cube(90000.0), false);
    const Span<const Box<double>> kept = other.Textures()[0].Boxes(false);
    REQUIRE(kept.Size() == VirtualTextureDamage::MaxBoxes);
    CHECK(kept[0].min.x == 0.0 && kept[0].max.x == 25.0 && kept[1].min.x == 90000.0);
}

// 목록을 늘리지 못하면 모두 다시 그리라고 알린다. 범위를 조용히 잃지 않는다.
TEST(VirtualTextureDamage_AsksForEverythingWithoutMemory) {
    SystemAllocator memory;
    test::NFailAllocator allocator(memory);
    VirtualTextureDamage damage(allocator);
    allocator.FailOnAttempt(1);
    damage.Add(Textures, Cube(0.0), false);
    allocator.DisableFailure();
    CHECK(damage.IsEverything() && !damage.IsEmpty() && damage.Textures().IsEmpty());
    damage.Add(First(), Cube(0.0), true);
    CHECK(damage.Textures().IsEmpty());
    damage.Clear();
    damage.Add(First(), Cube(0.0), true);
    CHECK(!damage.IsEverything() && damage.Textures().Size() == 1);
}

// 모두 다시 그리는 우선순위에는 상자를 모으지 않는다. 다른 우선순위는 그대로다.
TEST(VirtualTextureDamage_AllReplacesTheBoxes) {
    SystemAllocator allocator;
    test::NFailAllocator memory(allocator);
    VirtualTextureDamage damage(memory);
    damage.Add(First(), Cube(0.0), false);
    damage.Add(First(), Cube(0.0), true);
    damage.AddAll(Textures[0], false);
    damage.Add(First(), Cube(500.0), false);
    REQUIRE(damage.Textures().Size() == 1);
    const VirtualTextureDamage::Texture& texture = damage.Textures()[0];
    CHECK(texture.all[0] && !texture.all[1]);
    CHECK(texture.Boxes(false).IsEmpty() && texture.Boxes(true).Size() == 1);
    damage.Clear();
    CHECK(damage.IsEmpty());
    damage.AddAll(Textures[1], true);
    REQUIRE(damage.Textures().Size() == 1);
    CHECK(damage.Textures()[0].all[1] && !damage.Textures()[0].all[0]);

    VirtualTextureDamage unlisted(memory);
    memory.FailFromAttempt(1);
    unlisted.AddAll(Textures[0], false);
    memory.DisableFailure();
    CHECK(unlisted.IsEverything());
}
