#include "VolumeLightmapTableTestSupport.h"

#include <Core/Containers/Array.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Renderer/RenderVolumeLightmapTable.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 합친 색인을 바뀐 칸만 고치는 시험이다(Docs/Design/Ignis 14.17.7절). 고친 결과를 칸마다 덮는
// 마지막 볼륨의 표본과 견준다.
using namespace rocks;

namespace volume_lightmap_indirection_tests_file {

using namespace volume_lightmap_table_test;

namespace {

constexpr IntVec3 WideCells(16, 16, 8);

// BuildBase가 만드는 벽돌 수다.
constexpr usize BaseBricks = 8;

// 벽돌 하나로 모두 덮은 바탕이다. 첫 배치의 자리는 1024개다.
bool BuildWideBase(Volume& volume, uint32 seed) noexcept {
    volume.cells = WideCells;
    if (!volume.indirection.TryResize(Count(WideCells) * 4) || !FillBricks(volume, seed, 1, 1)) {
        return false;
    }

    for (usize cell = 0; cell < Count(WideCells); ++cell) {
        volume.indirection[cell * 4 + 3] = 16;
    }

    return true;
}

// 칸 firstCell부터 bricks개를 덮는 조각이다.
bool BuildWidePart(Volume& volume, uint32 seed, uint32 firstCell, uint32 bricks) noexcept {
    volume.cells = WideCells;
    if (!volume.indirection.TryResize(Count(WideCells) * 4) ||
        !FillBricks(volume, seed, 1, bricks)) {
        return false;
    }

    for (uint32 brick = 0; brick < bricks; ++brick) {
        const int32 cell = static_cast<int32>(firstCell + brick);
        const IntVec3 position(cell % 16, cell / 16 % 16, cell / 256);
        if (!volume.positions.TryPushBack(position)) {
            return false;
        }

        SetEntry(volume, position, brick, 1);
    }

    return true;
}

} // namespace

// 조각을 무작위로 더하고, 켜고, 끄고, 켠 채로 빼고, 바탕을 껐다 켜며, 몇 프레임은 실패한다. 확정한
// 프레임마다 색인이 지금 켠 볼륨들과 같다.
TEST(Renderer_VolumeLightmapIndirectionFollowsRandomChanges) {
    SystemAllocator allocator;
    constexpr uint32 PartCount = 6;
    constexpr uint32 Steps = 400;
    struct Part {
        UniquePtr<Volume> volume;
        uint32 generation = 0;
    };

    RandomStream random(20261228);
    Volume base(allocator);
    REQUIRE(BuildBase(base, 1));
    Fixture fixture(allocator);
    fixture.AddUsed(Id(0), base);
    bool isBaseUsed = true;
    Part parts[PartCount];
    // 켠 차례다. 셀의 조각과 다른 조각을 나누어 든다.
    Array<Volume*> usedCells(allocator);
    Array<Volume*> usedParts(allocator);
    uint32 editFrames = 0;
    uint32 lostFrames = 0;
    for (uint32 step = 0; step < Steps; ++step) {
        if (random.NextUInt32Below(16) == 0) {
            isBaseUsed = !isBaseUsed;
            fixture.Use(Id(0), isBaseUsed);
        } else {
            const uint32 index = random.NextUInt32Below(PartCount);
            Part& part = parts[index];
            Volume* const volume = part.volume.Get();
            const RenderVolumeLightmapId id = Id(index + 1, part.generation);
            Array<Volume*>& used = volume != nullptr && volume->isCell ? usedCells : usedParts;
            usize order = 0;
            while (order < used.Size() && used[order] != volume) {
                ++order;
            }

            if (volume == nullptr) {
                auto made = UniquePtr<Volume>::TryMake(allocator, allocator);
                REQUIRE(made.IsOk());
                const uint32 bricks = 1 + random.NextUInt32Below(24);
                const uint32 firstCell = random.NextUInt32Below(CellCount - bricks + 1);
                REQUIRE(BuildPart(*made.Value(), step + 2, firstCell, bricks));
                made.Value()->isCell = random.NextUInt32Below(2) == 0;
                part.volume = Move(made.Value());
                ++part.generation;
                fixture.Add(Id(index + 1, part.generation), *part.volume);
            } else if (volume->status.State() != RenderVolumeLightmapState::Ready ||
                       (order < used.Size() && random.NextUInt32Below(2) == 0)) {
                // 올리는 중이거나 켠 조각을 그대로 뺀다.
                fixture.Remove(id);
                if (order < used.Size()) {
                    REQUIRE(used.TryRemoveAt(order).IsOk());
                }

                part.volume.Reset();
            } else if (order < used.Size()) {
                fixture.Use(id, false);
                REQUIRE(used.TryRemoveAt(order).IsOk());
            } else {
                fixture.Use(id, true);
                REQUIRE(used.TryPushBack(volume).IsOk());
            }
        }

        if (random.NextUInt32Below(4) == 0) {
            fixture.LoseFrame();
            ++lostFrames;
            continue;
        }

        (void)fixture.Frame();
        editFrames += fixture.writtenCells != 0 ? 1u : 0u;
        CHECK(fixture.table.UsedCellPartCount() == usedCells.Size());
        CHECK(fixture.table.UsedPartCount() == usedCells.Size() + usedParts.Size());
        // 뺀 조각의 자리는 남지 않는다.
        usize bricks = BaseBricks;
        for (const Part& part : parts) {
            bricks += part.volume.Get() != nullptr ? part.volume->positions.Size() : 0;
        }

        CHECK(fixture.table.UsedSlotCount() == bricks);
        if (!isBaseUsed) {
            CHECK(fixture.table.Indirection().IsEmpty());
            continue;
        }

        Array<Volume*> order(allocator);
        REQUIRE((order.TryPushBack(&base).IsOk() && order.TryAppend(usedCells.View()).IsOk() &&
                 order.TryAppend(usedParts.View()).IsOk()));
        REQUIRE(fixture.MatchesIndirection());
        REQUIRE(MatchesLastVolume(fixture.atlas, order.View()));
    }

    CHECK(fixture.table.ContractViolations() == 0);
    CHECK((editFrames > Steps / 8 && lostFrames > Steps / 8));
}

// 바뀐 칸을 적을 메모리가 없으면 색인을 전부 다시 만든다. 칸을 잃지 않는다.
TEST(Renderer_VolumeLightmapIndirectionRebuildsWithoutMemory) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    Volume base(allocator);
    Volume part(allocator);
    REQUIRE((BuildBase(base, 1) && BuildPart(part, 2, 8, 30)));
    Fixture fixture(allocator);
    fixture.AddUsed(Id(0), base);
    fixture.Add(Id(1), part);
    (void)fixture.Frame();
    REQUIRE(part.status.State() == RenderVolumeLightmapState::Ready);
    const RenderVolumeLightmapUse use{Id(1), true};
    SceneChangeList changes;
    changes.volumeLightmapUses = Span<const RenderVolumeLightmapUse>(&use, 1);
    REQUIRE(fixture.table.Reserve(changes));
    allocator.FailFromAttempt(1);
    fixture.table.Apply(changes);
    CHECK(allocator.Attempts() != 0);
    allocator.DisableFailure();
    (void)fixture.Frame();
    CHECK((fixture.isWholeWritten && fixture.table.UsedPartCount() == 1));
    Volume* const order[] = {&base, &part};
    CHECK((fixture.MatchesIndirection() && MatchesLastVolume(fixture.atlas, order)));

    // 다음 변경은 다시 칸만 고친다.
    fixture.Use(Id(1), false);
    (void)fixture.Frame();
    CHECK((!fixture.isWholeWritten && fixture.writtenCells == 30));
    CHECK(fixture.table.ContractViolations() == 0);
}

// 칸 번호까지 올리는 것이 전체보다 크지 않을 때만 칸을 고친다.
TEST(Renderer_VolumeLightmapIndirectionWritesOnlyChangedCells) {
    SystemAllocator allocator;
    Volume base(allocator);
    Volume first(allocator);
    Volume second(allocator);
    Volume wide(allocator);
    REQUIRE((BuildBase(base, 1) && BuildPart(first, 2, 4, 8) && BuildPart(second, 3, 8, 10) &&
             BuildPart(wide, 4, 20, CellCount / 2 + 1)));
    Fixture fixture(allocator);
    fixture.AddUsed(Id(0), base);
    CHECK(fixture.isWholeWritten);
    fixture.AddUsed(Id(1), first);
    CHECK((!fixture.isWholeWritten && fixture.writtenCells == 8));
    // 바뀐 것이 없으면 쓰지 않는다.
    (void)fixture.Frame();
    CHECK((!fixture.isWholeWritten && fixture.writtenCells == 0));

    // 한 packet이 겹치는 두 조각을 바꾼다: 칸 4–11과 8–17이다.
    fixture.Add(Id(2), second);
    (void)fixture.Frame();
    CHECK(fixture.writtenCells == 0);
    const RenderVolumeLightmapUse uses[] = {{Id(1), false}, {Id(2), true}};
    SceneChangeList changes;
    changes.volumeLightmapUses = uses;
    fixture.Apply(changes);
    (void)fixture.Frame();
    CHECK((!fixture.isWholeWritten && fixture.writtenCells == 14));
    Volume* const overlapped[] = {&base, &second};
    CHECK((fixture.MatchesIndirection() && MatchesLastVolume(fixture.atlas, overlapped)));

    // 색인의 반을 넘는 조각은 전체를 올린다.
    fixture.AddUsed(Id(3), wide);
    CHECK((fixture.isWholeWritten && fixture.writtenCells == 0));
    fixture.Use(Id(2), false);
    (void)fixture.Frame();
    CHECK((!fixture.isWholeWritten && fixture.writtenCells == 10));
    Volume* const widened[] = {&base, &wide};
    CHECK((fixture.MatchesIndirection() && MatchesLastVolume(fixture.atlas, widened)));

    // 바탕을 껐다 켜면 전부다.
    fixture.Use(Id(0), false);
    (void)fixture.Frame();
    CHECK((!fixture.isWholeWritten && fixture.writtenCells == 0));
    fixture.Use(Id(0), true);
    (void)fixture.Frame();
    CHECK((fixture.isWholeWritten && MatchesLastVolume(fixture.atlas, widened)));
}

// 켠 조각을 끄지 않고 뺀 packet에서 새 조각이 그 자리를 쓴다. 옛 칸이 새 벽돌을 가리키면 안 된다.
TEST(Renderer_VolumeLightmapIndirectionLeavesReusedSlots) {
    SystemAllocator allocator;
    Volume base(allocator);
    Volume old(allocator);
    Volume next(allocator);
    REQUIRE((BuildBase(base, 1) && BuildPart(old, 2, 0, 8) && BuildPart(next, 3, 20, 8)));
    Fixture fixture(allocator);
    fixture.AddUsed(Id(0), base);
    fixture.AddUsed(Id(1), old);
    const RenderVolumeLightmapId removed = Id(1);
    const RenderVolumeLightmapAdd added{Id(2), DescOf(next)};
    SceneChangeList changes;
    changes.volumeLightmapRemoves = Span<const RenderVolumeLightmapId>(&removed, 1);
    changes.volumeLightmapAdds = Span<const RenderVolumeLightmapAdd>(&added, 1);
    fixture.Apply(changes);
    // 실패한 프레임이 고칠 칸을 잃지 않는다.
    fixture.LoseFrame();
    CHECK(fixture.Frame() == 8);
    CHECK((fixture.writtenCells == 8 && fixture.table.UsedSlotCount() == 16));
    Volume* const order[] = {&base, &next};
    CHECK(MatchesLastVolume(fixture.atlas, Span<Volume* const>(order, 1)));
    fixture.Use(Id(2), true);
    (void)fixture.Frame();
    CHECK((fixture.writtenCells == 8 && MatchesLastVolume(fixture.atlas, order)));
}

// 같은 칸을 덮는 조각이 여럿이면 남은 것 가운데 마지막이 이긴다. 셀의 조각은 나중에 켜도 다른
// 조각에 진다.
TEST(Renderer_VolumeLightmapIndirectionKeepsTheCoverOrder) {
    SystemAllocator allocator;
    Volume base(allocator);
    Volume first(allocator);
    Volume second(allocator);
    Volume cell(allocator);
    REQUIRE((BuildBase(base, 1) && BuildPart(first, 2, 8, 12) && BuildPart(second, 3, 8, 12) &&
             BuildPart(cell, 4, 4, 12)));
    cell.isCell = true;
    Fixture fixture(allocator);
    fixture.AddUsed(Id(0), base);
    fixture.AddUsed(Id(1), first);
    fixture.AddUsed(Id(2), second);
    fixture.AddUsed(Id(3), cell);
    Volume* const all[] = {&base, &cell, &first, &second};
    CHECK((fixture.MatchesIndirection() && MatchesLastVolume(fixture.atlas, all)));
    CHECK((fixture.table.UsedPartCount() == 3 && fixture.table.UsedCellPartCount() == 1));

    // 옛 조각이 빠져도 위의 조각이 남는다.
    fixture.Remove(Id(1));
    (void)fixture.Frame();
    Volume* const later[] = {&base, &cell, &second};
    CHECK((fixture.writtenCells == 12 && MatchesLastVolume(fixture.atlas, later)));
    fixture.Remove(Id(2));
    (void)fixture.Frame();
    Volume* const last[] = {&base, &cell};
    CHECK((fixture.writtenCells == 12 && MatchesLastVolume(fixture.atlas, last)));
    fixture.Remove(Id(3));
    (void)fixture.Frame();
    Volume* const only[] = {&base};
    CHECK((fixture.writtenCells == 12 && MatchesLastVolume(fixture.atlas, only)));
    CHECK((fixture.table.UsedPartCount() == 0 && fixture.table.UsedCellPartCount() == 0));
}

// 텍스처를 늘리는 프레임이 실패하고 다음 프레임에 다른 조각을 켠다. 새 텍스처에는 색인이 없으므로
// 전부 써야 한다.
TEST(Renderer_VolumeLightmapIndirectionRebuildsAfterALostGrowth) {
    SystemAllocator allocator;
    constexpr uint32 LargeBricks = 1500;
    Volume base(allocator);
    Volume small(allocator);
    Volume large(allocator);
    REQUIRE((BuildWideBase(base, 1) && BuildWidePart(small, 2, 100, 10) &&
             BuildWidePart(large, 3, 300, LargeBricks)));
    Fixture fixture(allocator);
    fixture.AddUsed(Id(0), base);
    fixture.Add(Id(1), small);
    (void)fixture.Frame();
    CHECK(small.status.State() == RenderVolumeLightmapState::Ready);
    fixture.Add(Id(2), large);
    fixture.LoseFrame();
    fixture.Use(Id(1), true);
    CHECK(fixture.Frame() == LargeBricks);
    CHECK(fixture.isWholeWritten);
    Volume* const order[] = {&base, &small, &large};
    CHECK(fixture.MatchesIndirection());
    CHECK(MatchesLastVolume(fixture.atlas, Span<Volume* const>(order, 2)));
    fixture.Use(Id(2), true);
    (void)fixture.Frame();
    CHECK((fixture.isWholeWritten && MatchesLastVolume(fixture.atlas, order)));
    fixture.Remove(Id(1));
    (void)fixture.Frame();
    Volume* const rest[] = {&base, &large};
    CHECK((fixture.writtenCells == 10 && MatchesLastVolume(fixture.atlas, rest)));
}

// 올리는 중인 조각의 거부는 색인을 바꾸지 않는다. 텍스처를 잃은 뒤 새로 받은 볼륨은 전부 쓴다.
TEST(Renderer_VolumeLightmapIndirectionSurvivesRejections) {
    SystemAllocator allocator;
    constexpr VolumeLightmapUploadLimits OneBrick{2048, 1, 65535};
    Volume base(allocator);
    Volume part(allocator);
    Volume partial(allocator);
    Volume nextBase(allocator);
    Volume nextPart(allocator);
    REQUIRE((BuildBase(base, 1) && BuildPart(part, 2, 0, 4) && BuildPart(partial, 3, 2, 6) &&
             BuildBase(nextBase, 4) && BuildPart(nextPart, 5, 30, 6)));
    Fixture fixture(allocator);
    fixture.AddUsed(Id(0), base);
    fixture.AddUsed(Id(1), part);
    fixture.Add(Id(2), partial);
    CHECK(fixture.Frame(OneBrick) == 1);
    fixture.table.RejectUploading(ErrorCode::Unsupported, "test");
    (void)fixture.Frame();
    CHECK((!fixture.isWholeWritten && fixture.writtenCells == 0));
    Volume* const kept[] = {&base, &part};
    CHECK((fixture.MatchesIndirection() && MatchesLastVolume(fixture.atlas, kept)));

    // 고칠 칸이 남은 채로 모두 거부한다.
    fixture.Use(Id(1), false);
    fixture.table.RejectAll(ErrorCode::DependencyFailed, "test");
    CHECK((fixture.table.UsedPartCount() == 0 && fixture.table.PendingBrickCount() == 0));
    (void)fixture.Frame();
    fixture.AddUsed(Id(3), nextBase);
    CHECK(fixture.isWholeWritten);
    fixture.AddUsed(Id(4), nextPart);
    CHECK(fixture.writtenCells == 6);
    Volume* const order[] = {&nextBase, &nextPart};
    CHECK((fixture.MatchesIndirection() && MatchesLastVolume(fixture.atlas, order)));
    CHECK(fixture.table.ContractViolations() == 0);
}

} // namespace volume_lightmap_indirection_tests_file
