#include <Base/NumericLimits.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderData/RenderVirtualTextureVolumeDesc.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/RenderVirtualTextureVolumeTable.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "CapturedLogs.h"

// 장면의 가상 텍스처 볼륨 테이블 시험이다(Docs/Design/VirtualTexture 5.3절).
using namespace rocks;
using namespace rocks::render;
using renderer_test::CapturedLogs;

namespace render_virtual_texture_volume_table_tests_file {

constexpr char ScaleWarning[] = "Virtual texture volume {Index} for {Asset} is not used: its scale "
                                "must be greater than 0 on every axis";
constexpr char SharedWarning[] =
    "{Count} volumes hold the virtual texture {Asset}; only the one added last is used";

RenderVirtualTextureId TextureOf(uint64 value) noexcept {
    return RenderVirtualTextureId{AssetId{Guid{0x5654, value}}};
}

RenderVirtualTextureVolumeId VolumeOf(uint32 index, uint32 generation = 1) noexcept {
    return RenderVirtualTextureVolumeId{SlotHandle{index, generation}};
}

RenderVirtualTextureVolumeDesc DescOf(uint64 texture, uint64 order) noexcept {
    RenderVirtualTextureVolumeDesc desc;
    desc.texture = TextureOf(texture);
    desc.localToWorld.scale = Vec3d(1000.0, 1000.0, 500.0);
    desc.order = order;
    return desc;
}

struct VolumeBench {
    explicit VolumeBench(Allocator& memory) noexcept : table(memory) {
    }

    bool Apply(const SceneChangeList& changes) noexcept {
        if (!table.Reserve(changes)) {
            return false;
        }

        table.Apply(changes);
        table.Choose(polyte);
        return true;
    }

    bool Add(uint32 index, const RenderVirtualTextureVolumeDesc& desc,
             uint32 generation = 1) noexcept {
        const RenderVirtualTextureVolumeAdd add{VolumeOf(index, generation), desc};
        SceneChangeList changes;
        changes.virtualTextureVolumeAdds = Span<const RenderVirtualTextureVolumeAdd>(&add, 1);
        return Apply(changes);
    }

    bool Update(uint32 index, const RenderVirtualTextureVolumeDesc& desc,
                uint32 generation = 1) noexcept {
        const RenderVirtualTextureVolumeUpdate update{VolumeOf(index, generation), desc};
        SceneChangeList changes;
        changes.virtualTextureVolumeUpdates =
            Span<const RenderVirtualTextureVolumeUpdate>(&update, 1);
        return Apply(changes);
    }

    bool Remove(uint32 index, uint32 generation = 1) noexcept {
        const RenderVirtualTextureVolumeId id = VolumeOf(index, generation);
        SceneChangeList changes;
        changes.virtualTextureVolumeRemoves = Span<const RenderVirtualTextureVolumeId>(&id, 1);
        return Apply(changes);
    }

    // texture가 쓰는 볼륨의 등록 순서다. 없으면 0이다.
    uint64 ActiveOrder(uint64 texture) const noexcept {
        const RenderVirtualTextureVolumeDesc* const desc = table.FindActive(TextureOf(texture));
        return desc != nullptr ? desc->order : 0;
    }

    RenderVirtualTextureVolumeTable table;
    bool polyte = true;
};

} // namespace render_virtual_texture_volume_table_tests_file

using namespace render_virtual_texture_volume_table_tests_file;

TEST(RenderVirtualTextureVolumeTable_AppliesAddsUpdatesAndRemoves) {
    SystemAllocator allocator;
    VolumeBench bench(allocator);
    REQUIRE(bench.Add(2, DescOf(1, 1)));
    CHECK(bench.table.RowCount() == 3 && bench.table.LiveCount() == 1);
    CHECK(!bench.table.IsRowAlive(0) && bench.table.IsRowAlive(2));
    CHECK(bench.ActiveOrder(1) == 1 && bench.ActiveOrder(2) == 0);

    RenderVirtualTextureVolumeDesc moved = DescOf(1, 1);
    moved.localToWorld.translation = Vec3d(10.0, 20.0, 30.0);
    moved.values.tileCountLog2 = 4;
    REQUIRE(bench.Update(2, moved));
    const RenderVirtualTextureVolumeDesc* const found = bench.table.Find(VolumeOf(2));
    REQUIRE(found != nullptr);
    CHECK(found->localToWorld.translation == Vec3d(10.0, 20.0, 30.0));
    CHECK(bench.table.FindActive(TextureOf(1)) == found && found->values.tileCountLog2 == 4);

    REQUIRE(bench.Remove(2));
    CHECK(bench.table.LiveCount() == 0 && bench.table.Find(VolumeOf(2)) == nullptr);
    CHECK(bench.table.Choices().IsEmpty() && bench.ActiveOrder(1) == 0);

    // 지운 자리는 더 새로운 generation이 쓴다.
    REQUIRE(bench.Add(2, DescOf(3, 2), 2));
    CHECK(bench.table.Find(VolumeOf(2, 2)) != nullptr && bench.ActiveOrder(3) == 2);
    CHECK(bench.table.ContractViolations() == 0);
}

// 한 목록의 제거가 추가보다 먼저다. 같은 자리를 바로 다시 쓸 수 있다.
TEST(RenderVirtualTextureVolumeTable_RemovesBeforeItAdds) {
    SystemAllocator allocator;
    VolumeBench bench(allocator);
    REQUIRE(bench.Add(0, DescOf(1, 1)));
    const RenderVirtualTextureVolumeId removed = VolumeOf(0);
    const RenderVirtualTextureVolumeAdd added{VolumeOf(0, 2), DescOf(2, 2)};
    RenderVirtualTextureVolumeUpdate updated{VolumeOf(0, 2), DescOf(2, 2)};
    updated.desc.hidePrimitives = true;
    SceneChangeList changes;
    changes.virtualTextureVolumeRemoves = Span<const RenderVirtualTextureVolumeId>(&removed, 1);
    changes.virtualTextureVolumeAdds = Span<const RenderVirtualTextureVolumeAdd>(&added, 1);
    changes.virtualTextureVolumeUpdates = Span<const RenderVirtualTextureVolumeUpdate>(&updated, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(bench.table.ContractViolations() == 0 && bench.table.LiveCount() == 1);
    REQUIRE(bench.table.FindActive(TextureOf(2)) != nullptr);
    CHECK(bench.table.FindActive(TextureOf(2))->hidePrimitives && bench.ActiveOrder(1) == 0);
}

// 만들지 못한 가상 텍스처는 볼륨이 바뀌어도 다시 만들 때까지 그림이 없는 것이다.
TEST(RenderVirtualTextureVolumeTable_RemembersUnavailableTextures) {
    SystemAllocator allocator;
    VolumeBench bench(allocator);
    REQUIRE((bench.Add(0, DescOf(1, 1)) && bench.Add(1, DescOf(2, 2))));
    CHECK(bench.table.FindDrawable(TextureOf(1)) == bench.table.FindActive(TextureOf(1)));
    uint64 revision = bench.table.ChoiceRevision();
    bench.table.SetUnavailable(TextureOf(1), true);
    CHECK(bench.table.ChoiceRevision() != revision);
    CHECK(bench.table.FindDrawable(TextureOf(1)) == nullptr);
    CHECK(bench.table.FindActive(TextureOf(1)) != nullptr);
    CHECK(bench.table.FindDrawable(TextureOf(2)) != nullptr);
    // 같은 값과 모르는 텍스처는 아무것도 바꾸지 않는다.
    revision = bench.table.ChoiceRevision();
    bench.table.SetUnavailable(TextureOf(1), true);
    bench.table.SetUnavailable(TextureOf(3), true);
    CHECK(bench.table.ChoiceRevision() == revision);

    REQUIRE(bench.Add(2, DescOf(1, 3)));
    CHECK(bench.ActiveOrder(1) == 3 && bench.table.FindDrawable(TextureOf(1)) == nullptr);
    bench.table.SetUnavailable(TextureOf(1), false);
    CHECK(bench.table.FindDrawable(TextureOf(1)) != nullptr);

    // 볼륨이 모두 없어졌다가 다시 들어오면 처음부터 본다.
    bench.table.SetUnavailable(TextureOf(1), true);
    REQUIRE((bench.Remove(0) && bench.Remove(2)));
    REQUIRE(bench.Add(3, DescOf(1, 4)));
    CHECK(bench.table.FindDrawable(TextureOf(1)) != nullptr);
}

TEST(RenderVirtualTextureVolumeTable_RefusesBrokenCommands) {
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    VolumeBench bench(allocator);
    REQUIRE(bench.Add(0, DescOf(1, 1)));
    uint64 violations = 0;

    // 살아 있는 자리, 오래된 generation, 죽은 id다.
    REQUIRE(bench.Add(0, DescOf(2, 2), 2));
    CHECK(bench.table.ContractViolations() == ++violations);
    REQUIRE(bench.Remove(0, 2));
    CHECK(bench.table.ContractViolations() == ++violations);
    REQUIRE(bench.Update(5, DescOf(1, 1)));
    CHECK(bench.table.ContractViolations() == ++violations);
    REQUIRE(bench.Remove(0));
    REQUIRE(bench.Add(0, DescOf(2, 2)));
    CHECK(bench.table.ContractViolations() == ++violations && bench.table.LiveCount() == 0);

    // null id와 상한을 넘는 번호는 자리를 만들지 않는다.
    const RenderVirtualTextureVolumeAdd broken[] = {{RenderVirtualTextureVolumeId{}, DescOf(1, 1)},
                                                    {VolumeOf(RenderIdIndexLimit), DescOf(1, 1)}};
    SceneChangeList changes;
    changes.virtualTextureVolumeAdds = broken;
    REQUIRE(bench.Apply(changes));
    violations += 2;
    CHECK(bench.table.ContractViolations() == violations && bench.table.RowCount() == 1);

    // 갱신은 가상 텍스처와 순서를 바꾸지 못한다.
    REQUIRE(bench.Add(1, DescOf(1, 1)));
    REQUIRE(bench.Update(1, DescOf(2, 1)));
    CHECK(bench.table.ContractViolations() == ++violations);
    REQUIRE(bench.Update(1, DescOf(1, 2)));
    CHECK(bench.table.ContractViolations() == ++violations);
    CHECK(bench.ActiveOrder(1) == 1 && bench.ActiveOrder(2) == 0);
    CHECK(logs.Count(LogLevel::Error, "Render virtual texture volume {Command} ignored for volume "
                                      "{Index}:{Generation}: {Reason}") == violations);
}

TEST(RenderVirtualTextureVolumeTable_ChecksTheValues) {
    const auto valid = [](const RenderVirtualTextureVolumeDesc& desc) noexcept {
        return RenderVirtualTextureVolumeTable::ValidateDesc(desc) == nullptr;
    };
    RenderVirtualTextureVolumeDesc desc = DescOf(1, 1);
    CHECK(valid(desc));
    for (uint8 group = 0; group < VirtualTextureScalabilityGroupCount; ++group) {
        desc.scalabilityGroup = group;
        CHECK(valid(desc));
    }

    desc.scalabilityGroup = VirtualTextureScalabilityGroupCount;
    CHECK(!valid(desc));
    desc = DescOf(1, 0);
    CHECK(!valid(desc));
    desc = DescOf(1, 1);
    desc.texture = RenderVirtualTextureId{};
    CHECK(!valid(desc));
    desc = DescOf(1, 1);
    desc.values.tileCountLog2 = VirtualTextureMaxTileCountLog2 + 1;
    CHECK(!valid(desc));
    desc = DescOf(1, 1);
    desc.localToWorld.translation.x = NumericLimits<double>::Max() * 2.0;
    CHECK(!valid(desc));
    desc = DescOf(1, 1);
    desc.localToWorld.rotation.w = 2.0;
    CHECK(!valid(desc));

    // 크기가 0이거나 음수인 볼륨은 들어간다. 고를 때 뺀다.
    desc = DescOf(1, 1);
    desc.localToWorld.scale = Vec3d(0.0, -1.0, 1.0);
    CHECK(valid(desc));
}

// 같은 가상 텍스처를 담은 볼륨 가운데 등록 순서가 가장 늦은 것을 쓴다. 자리의 번호와 상관없다.
TEST(RenderVirtualTextureVolumeTable_TheLastAddedVolumeWins) {
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    VolumeBench bench(allocator);
    REQUIRE(bench.Add(2, DescOf(1, 1)));
    REQUIRE(bench.Add(3, DescOf(2, 2)));
    CHECK(logs.Count(LogLevel::Warning, SharedWarning) == 0);
    REQUIRE(bench.Add(0, DescOf(1, 3)));
    CHECK(bench.ActiveOrder(1) == 3 && bench.ActiveOrder(2) == 2);
    REQUIRE(bench.table.Choices().Size() == 2);
    CHECK(logs.Count(LogLevel::Warning, SharedWarning) == 1);

    // 셋이 되어도 다시 알리지 않는다. 앞선 순서가 뒤에 와도 이기지 못한다.
    REQUIRE(bench.Add(1, DescOf(1, 2), 1));
    CHECK(bench.ActiveOrder(1) == 3);
    for (const VirtualTextureVolumeChoice& choice : bench.table.Choices()) {
        CHECK(choice.candidates == (choice.texture == TextureOf(1) ? 3u : 1u));
    }

    CHECK(logs.Count(LogLevel::Warning, SharedWarning) == 1);

    // 쓰던 것을 지우면 앞의 것이 이긴다. 하나로 줄었다가 늘면 다시 알린다.
    REQUIRE(bench.Remove(0));
    CHECK(bench.ActiveOrder(1) == 2);
    REQUIRE(bench.Remove(1));
    CHECK(bench.ActiveOrder(1) == 1 && logs.Count(LogLevel::Warning, SharedWarning) == 1);
    REQUIRE(bench.Add(0, DescOf(1, 4), 2));
    CHECK(bench.ActiveOrder(1) == 4 && logs.Count(LogLevel::Warning, SharedWarning) == 2);
}

// 크기가 0 이하인 축이 있으면 앞의 볼륨이 이긴다. 바로잡았다가 다시 틀리면 다시 알린다.
TEST(RenderVirtualTextureVolumeTable_SkipsVolumesWithoutASize) {
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    VolumeBench bench(allocator);
    REQUIRE(bench.Add(0, DescOf(1, 1)));
    const Vec3d scales[] = {Vec3d(0.0, 1.0, 1.0), Vec3d(1.0, -1.0, 1.0), Vec3d(1.0, 1.0, 0.0)};
    uint32 warnings = 0;
    RenderVirtualTextureVolumeDesc desc = DescOf(1, 2);
    REQUIRE(bench.Add(1, desc));
    for (const Vec3d& scale : scales) {
        desc.localToWorld.scale = scale;
        REQUIRE(bench.Update(1, desc));
        CHECK(bench.ActiveOrder(1) == 1);
        CHECK(logs.Count(LogLevel::Warning, ScaleWarning) == ++warnings);
        // 틀린 채로 바뀌면 다시 알리지 않는다.
        desc.localToWorld.translation.x += 1.0;
        REQUIRE(bench.Update(1, desc));
        CHECK(logs.Count(LogLevel::Warning, ScaleWarning) == warnings);
        desc.localToWorld.scale = Vec3d::One();
        REQUIRE(bench.Update(1, desc));
        CHECK(bench.ActiveOrder(1) == 2);
    }
}

// Polyte를 쓰지 않으면 polyteOnly 볼륨을 고르지 않는다. 볼륨이 그대로여도 다시 고른다.
TEST(RenderVirtualTextureVolumeTable_PolyteOnlyVolumesNeedPolyte) {
    SystemAllocator allocator;
    VolumeBench bench(allocator);
    REQUIRE(bench.Add(0, DescOf(1, 1)));
    RenderVirtualTextureVolumeDesc desc = DescOf(1, 2);
    desc.polyteOnly = true;
    REQUIRE(bench.Add(1, desc));
    desc = DescOf(2, 3);
    desc.polyteOnly = true;
    REQUIRE(bench.Add(2, desc));
    CHECK(bench.ActiveOrder(1) == 2 && bench.ActiveOrder(2) == 3);
    bench.table.Choose(false);
    CHECK(bench.ActiveOrder(1) == 1 && bench.ActiveOrder(2) == 0);
    bench.table.Choose(true);
    CHECK(bench.ActiveOrder(1) == 2 && bench.ActiveOrder(2) == 3);
}

// 자리를 잡지 못하면 테이블은 그대로다. 자리를 잡은 뒤에는 할당하지 않는다.
TEST(RenderVirtualTextureVolumeTable_FailedReservesChangeNothing) {
    SystemAllocator system;
    for (uint32 attempt = 1;; ++attempt) {
        REQUIRE(attempt < 16);
        test::NFailAllocator failing(system);
        VolumeBench bench(failing);
        const RenderVirtualTextureVolumeAdd adds[] = {{VolumeOf(0), DescOf(1, 1)},
                                                      {VolumeOf(1), DescOf(2, 2)}};
        SceneChangeList changes;
        changes.virtualTextureVolumeAdds = adds;
        failing.FailOnAttempt(attempt);
        const Result<void> reserved = bench.table.Reserve(changes);
        if (!reserved) {
            CHECK(reserved.Error() == ErrorCode::OutOfMemory && bench.table.RowCount() == 0);
            continue;
        }

        const uint64 attempts = failing.Attempts();
        bench.table.Apply(changes);
        bench.table.Choose(true);
        CHECK(bench.table.Choices().Size() == 2);
        // 고르기는 두 목록을 번갈아 쓴다.
        bench.table.Choose(false);
        bench.table.Choose(true);
        CHECK(bench.table.Choices().Size() == 2 && failing.Attempts() == attempts);
        break;
    }
}
