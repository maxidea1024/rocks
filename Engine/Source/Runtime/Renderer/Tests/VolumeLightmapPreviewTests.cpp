#include "VolumeLightmapTableTestSupport.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/RenderVolumeLightmapTable.h>
#include <TestSupport/Test.h>

// 볼륨 라이트맵 테이블의 미리보기 바탕 시험이다(Docs/Design/Ignis 14.20.6·14.20.10절 IG-V3a).
// 미리보기가 켜진 동안 화면은 그것만 쓰고, 끄면 그동안 바뀐 것까지 게시된 볼륨으로 돌아온다.
using namespace rocks;

namespace volume_lightmap_preview_tests_file {

using namespace volume_lightmap_table_test;

constexpr RenderVolumeLightmapId BaseId{SlotHandle{0, 1}};
constexpr RenderVolumeLightmapId PartId{SlotHandle{1, 1}};
constexpr RenderVolumeLightmapId OtherPartId{SlotHandle{2, 1}};
constexpr RenderVolumeLightmapId PreviewId{SlotHandle{3, 1}};
constexpr RenderVolumeLightmapId OtherPreviewId{SlotHandle{4, 1}};
constexpr RenderVolumeLightmapId NextId{SlotHandle{5, 1}};
// 게시된 바탕과 칸의 수도 모양도 다르다.
constexpr IntVec3 PreviewCells(8, 4, 4);
constexpr uint32 PreviewBricks = 16;

// 켜고 끄기를 한 packet에 담는다.
void Switch(Fixture& fixture, RenderVolumeLightmapId off, RenderVolumeLightmapId on) noexcept {
    const RenderVolumeLightmapUse uses[] = {{off, false}, {on, true}};
    SceneChangeList changes;
    changes.volumeLightmapUses = uses;
    fixture.Apply(changes);
}

bool HasIndirection(const Fixture& fixture, const Array<uint32>& expected) noexcept {
    return fixture.MatchesIndirection() && fixture.atlas.indirection.Size() == expected.Size() &&
           platform::MemoryCompare(fixture.atlas.indirection.Data(), expected.Data(),
                                   expected.Size() * sizeof(uint32)) == 0;
}

TEST(Renderer_VolumeLightmapPreviewRestoresThePublishedVolumes) {
    SystemAllocator allocator;
    Volume base(allocator);
    Volume part(allocator);
    Volume preview(allocator);
    REQUIRE((BuildBase(base, 1) && BuildPart(part, 2, 5, 20) &&
             BuildPreview(preview, 3, PreviewCells, 2)));
    // 물체를 더해 장면이 넓어지면 범위의 시작도 다르다.
    preview.min = VolumeMin - Vec3d(300.0, 150.0, 50.0);
    Fixture fixture(allocator);
    fixture.AddUsed(BaseId, base);
    fixture.AddUsed(PartId, part);
    Volume* const published[] = {&base, &part};
    REQUIRE(MatchesLastVolume(fixture.atlas, published));
    Array<uint32> before(allocator);
    REQUIRE(before.TryAppend(fixture.table.Indirection()));
    const usize sampleBricks = fixture.table.SampleBricks().Value().Size();

    // 올리기만 해서는 아무것도 바뀌지 않는다.
    fixture.Add(PreviewId, preview);
    CHECK(fixture.Frame() == PreviewBricks);
    CHECK(preview.status.State() == RenderVolumeLightmapState::Ready);
    CHECK((!fixture.isWholeWritten && fixture.writtenCells == 0));
    CHECK(HasIndirection(fixture, before));
    CHECK(fixture.table.Grid().dimensions == Cells);

    fixture.Use(PreviewId, true);
    (void)fixture.Frame();
    CHECK((fixture.isWholeWritten && fixture.table.Grid().dimensions == PreviewCells));
    CHECK(fixture.table.Grid().bounds.max == BoundsOf(PreviewCells, preview.min).max);
    CHECK(fixture.MatchesIndirection());
    Volume* const shown[] = {&preview};
    CHECK(MatchesLastVolume(fixture.atlas, shown));
    // 표본 구도 미리보기의 벽돌만 보인다.
    CHECK(fixture.table.SampleBricks().Value().Size() == PreviewBricks);

    fixture.Use(PreviewId, false);
    (void)fixture.Frame();
    CHECK(fixture.table.Grid().dimensions == Cells);
    CHECK(HasIndirection(fixture, before));
    CHECK(MatchesLastVolume(fixture.atlas, published));
    CHECK(fixture.table.SampleBricks().Value().Size() == sampleBricks);
    fixture.Remove(PreviewId);
    (void)fixture.Frame();
    CHECK(HasIndirection(fixture, before));
    CHECK(fixture.table.UsedSlotCount() == 8 + 20);
    CHECK(fixture.table.ContractViolations() == 0);
}

// 미리보기가 켜진 동안의 조각은 올리지도 합치지도 않다가, 끄면 그때의 상태로 나온다.
TEST(Renderer_VolumeLightmapPreviewKeepsWhatChangedBeneath) {
    SystemAllocator allocator;
    Volume base(allocator);
    Volume part(allocator);
    Volume other(allocator);
    Volume preview(allocator);
    REQUIRE((BuildBase(base, 1) && BuildPart(part, 2, 5, 20) && BuildPart(other, 4, 10, 30) &&
             BuildPreview(preview, 3, PreviewCells, 2)));
    Fixture fixture(allocator);
    fixture.AddUsed(BaseId, base);
    fixture.AddUsed(PartId, part);
    fixture.AddUsed(PreviewId, preview);
    Volume* const shown[] = {&preview};
    REQUIRE(MatchesLastVolume(fixture.atlas, shown));

    fixture.Add(OtherPartId, other);
    CHECK(fixture.Frame() == 30);
    fixture.Use(OtherPartId, true);
    fixture.Use(PartId, false);
    (void)fixture.Frame();
    CHECK((!fixture.isWholeWritten && fixture.writtenCells == 0));
    CHECK(MatchesLastVolume(fixture.atlas, shown));

    fixture.Use(PreviewId, false);
    // 기록하지 못한 프레임 뒤에도 다시 만든다.
    fixture.LoseFrame();
    (void)fixture.Frame();
    Volume* const published[] = {&base, &other};
    CHECK((fixture.isWholeWritten && MatchesLastVolume(fixture.atlas, published)));

    // 켜진 채 빼도 돌아온다.
    fixture.Use(PreviewId, true);
    (void)fixture.Frame();
    fixture.Use(PartId, true);
    fixture.Remove(PreviewId);
    (void)fixture.Frame();
    Volume* const all[] = {&base, &other, &part};
    CHECK(MatchesLastVolume(fixture.atlas, all));
    CHECK(fixture.table.ContractViolations() == 0);
}

// 굽기가 끝나면 새로 게시한 바탕이 앞의 바탕 자리에 들어온다. 바뀌는 동안 볼륨이 없는 프레임이
// 없다.
TEST(Renderer_VolumeLightmapPreviewCoversTheChangeOfTheBase) {
    SystemAllocator allocator;
    constexpr IntVec3 NextCells(8, 8, 8);
    Volume base(allocator);
    Volume part(allocator);
    Volume preview(allocator);
    Volume next(allocator);
    REQUIRE((BuildBase(base, 1) && BuildPart(part, 2, 5, 20) &&
             BuildPreview(preview, 3, PreviewCells, 2) && BuildPreview(next, 5, NextCells, 4)));
    next.isPreview = false;
    Fixture fixture(allocator);
    fixture.AddUsed(BaseId, base);
    fixture.AddUsed(PartId, part);
    fixture.AddUsed(PreviewId, preview);
    Volume* const shown[] = {&preview};

    const RenderVolumeLightmapId removes[] = {BaseId, PartId};
    const RenderVolumeLightmapAdd add{NextId, DescOf(next)};
    SceneChangeList changes;
    changes.volumeLightmapRemoves = removes;
    changes.volumeLightmapAdds = Span<const RenderVolumeLightmapAdd>(&add, 1);
    fixture.Apply(changes);
    CHECK(fixture.table.IsEnabled());
    CHECK(fixture.Frame() == 8);
    CHECK((next.status.State() == RenderVolumeLightmapState::Ready && fixture.table.IsEnabled()));
    CHECK(MatchesLastVolume(fixture.atlas, shown));

    Switch(fixture, PreviewId, NextId);
    CHECK(fixture.table.IsEnabled());
    (void)fixture.Frame();
    Volume* const published[] = {&next};
    CHECK((fixture.atlas.cells == NextCells && MatchesLastVolume(fixture.atlas, published)));
    fixture.Remove(PreviewId);
    (void)fixture.Frame();
    CHECK(MatchesLastVolume(fixture.atlas, published));
    CHECK((fixture.table.UsedSlotCount() == 8 && fixture.table.ContractViolations() == 0));
}

// 미리보기는 바탕의 수에 들지 않는다. 새것을 켜면 앞의 것은 꺼진다.
TEST(Renderer_VolumeLightmapPreviewIsReplacedByTheNextOne) {
    SystemAllocator allocator;
    Volume first(allocator);
    Volume second(allocator);
    Volume early(allocator);
    Volume base(allocator);
    REQUIRE((BuildPreview(first, 1, PreviewCells, 2) && BuildPreview(second, 2, Cells, 4) &&
             BuildPart(early, 3, 0, 4) && BuildBase(base, 4)));
    Fixture fixture(allocator);
    // 한 번도 굽지 않은 레벨이다. 게시된 바탕 없이 켜진다.
    fixture.AddUsed(PreviewId, first);
    fixture.AddUsed(OtherPreviewId, second);
    Volume* const shown[] = {&second};
    CHECK((fixture.atlas.cells == Cells && MatchesLastVolume(fixture.atlas, shown)));
    // 앞의 것은 이미 꺼졌다. 다시 꺼도 지금 것은 남는다.
    fixture.Use(PreviewId, false);
    fixture.Remove(PreviewId);
    (void)fixture.Frame();
    CHECK(MatchesLastVolume(fixture.atlas, shown));

    // 조각은 게시된 바탕에만 붙는다. 격자가 같아도 미리보기에는 붙지 않는다.
    fixture.Add(PartId, early);
    CHECK(early.status.Reason() == ErrorCode::NotReady);
    fixture.AddUsed(BaseId, base);
    CHECK((!fixture.isWholeWritten && fixture.writtenCells == 0));
    CHECK(MatchesLastVolume(fixture.atlas, shown));
    fixture.Use(OtherPreviewId, false);
    (void)fixture.Frame();
    Volume* const published[] = {&base};
    CHECK(MatchesLastVolume(fixture.atlas, published));
    CHECK(fixture.table.ContractViolations() == 0);
}

// 받지 못하는 미리보기는 거부하고 게시된 볼륨은 그대로 둔다.
TEST(Renderer_VolumeLightmapPreviewRejectionKeepsThePublishedVolumes) {
    SystemAllocator allocator;
    // 상한 40: 벽돌 크기 4는 축마다 여덟, z는 하나라 자리가 64개다.
    constexpr VolumeLightmapUploadLimits Small{40, uint64{1} << 30, 65535};
    Volume base(allocator);
    Volume big(allocator);
    Volume coarse(allocator);
    Volume partial(allocator);
    Volume fits(allocator);
    REQUIRE((BuildBase(base, 1) && BuildPreview(big, 2, IntVec3(8, 8, 8), 1) &&
             BuildPreview(coarse, 3, PreviewCells, 2, 2) && BuildPart(partial, 4, 0, 4) &&
             BuildPreview(fits, 5, PreviewCells, 2)));
    Fixture fixture(allocator);
    fixture.Add(BaseId, base);
    CHECK(fixture.Frame(Small) == 8);
    fixture.Use(BaseId, true);
    (void)fixture.Frame(Small);
    Volume* const published[] = {&base};
    REQUIRE(MatchesLastVolume(fixture.atlas, published));
    const VolumeLightmapLayout layout = fixture.table.Layout();

    fixture.Add(PreviewId, big);
    CHECK(fixture.Frame(Small) == 0);
    CHECK(big.status.Reason() == ErrorCode::CapacityExceeded);
    fixture.Add(OtherPreviewId, coarse);
    CHECK(fixture.Frame(Small) == 0);
    CHECK(coarse.status.Reason() == ErrorCode::InvalidArgument);
    // 색인이 없는 자료는 미리보기 바탕이 될 수 없다.
    RenderVolumeLightmapAdd wrong{NextId, DescOf(partial)};
    wrong.desc.isPreview = true;
    SceneChangeList changes;
    changes.volumeLightmapAdds = Span<const RenderVolumeLightmapAdd>(&wrong, 1);
    fixture.Apply(changes);
    CHECK(partial.status.Reason() == ErrorCode::InvalidArgument);
    CHECK((fixture.table.Layout() == layout && MatchesLastVolume(fixture.atlas, published)));

    // 거부된 것이 남아 있어도 드는 것은 받는다.
    fixture.Add(OtherPartId, fits);
    CHECK(fixture.Frame(Small) == PreviewBricks);
    fixture.Use(OtherPartId, true);
    (void)fixture.Frame(Small);
    Volume* const shown[] = {&fits};
    CHECK(MatchesLastVolume(fixture.atlas, shown));
    CHECK(fixture.table.ContractViolations() == 0);
}

// 텍스처를 잃으면 켜진 미리보기도 꺼지고, 다시 받은 볼륨은 처음처럼 켜진다.
TEST(Renderer_VolumeLightmapPreviewStopsWithLostTextures) {
    SystemAllocator allocator;
    Volume base(allocator);
    Volume preview(allocator);
    Volume next(allocator);
    REQUIRE(
        (BuildBase(base, 1) && BuildPreview(preview, 2, PreviewCells, 2) && BuildBase(next, 3)));
    Fixture fixture(allocator);
    fixture.AddUsed(BaseId, base);
    fixture.AddUsed(PreviewId, preview);
    fixture.table.RejectAll(ErrorCode::DependencyFailed, "test");
    CHECK(preview.status.Reason() == ErrorCode::DependencyFailed);
    CHECK((!fixture.table.IsEnabled() && fixture.table.UsedSlotCount() == 0));
    (void)fixture.Frame();
    CHECK(fixture.table.Indirection().IsEmpty());
    // 거부를 아직 못 본 끄기는 위반이 아니다.
    fixture.Use(PreviewId, false);
    fixture.AddUsed(NextId, next);
    Volume* const published[] = {&next};
    CHECK((fixture.atlas.cells == Cells && MatchesLastVolume(fixture.atlas, published)));
    CHECK(fixture.table.ContractViolations() == 0);
}

// 미리보기의 색인이 지금 구역에 들지 않으면 텍스처를 늘린다. 자리 사이가 비어 있어도 이미 올린
// 벽돌을 모두 옮긴다.
TEST(Renderer_VolumeLightmapPreviewGrowsTheIndirection) {
    SystemAllocator allocator;
    // 벽돌 크기 4의 첫 배치는 160 × 160이라 한 장에 25600칸이다.
    constexpr IntVec3 LargeCells(32, 32, 32);
    Volume base(allocator);
    Volume removed(allocator);
    Volume part(allocator);
    Volume preview(allocator);
    REQUIRE((BuildBase(base, 1) && BuildPart(removed, 2, 0, 16) && BuildPart(part, 3, 40, 9) &&
             BuildPreview(preview, 4, LargeCells, 16)));
    Fixture fixture(allocator);
    fixture.AddUsed(BaseId, base);
    fixture.AddUsed(PartId, removed);
    fixture.AddUsed(OtherPartId, part);
    fixture.Remove(PartId);
    (void)fixture.Frame();
    const VolumeLightmapLayout small = fixture.table.Layout();
    REQUIRE((small.IndirectionDepth() == 1 && !small.FitsIndirection(Count(LargeCells))));

    fixture.Add(PreviewId, preview);
    CHECK(fixture.Frame() == 8);
    CHECK(fixture.table.Layout().FitsIndirection(Count(LargeCells)));
    CHECK(fixture.table.Layout().Capacity() >= small.Capacity());
    Volume* const published[] = {&base, &part};
    CHECK((fixture.isWholeWritten && MatchesLastVolume(fixture.atlas, published)));
    fixture.Use(PreviewId, true);
    (void)fixture.Frame();
    Volume* const shown[] = {&preview};
    CHECK(MatchesLastVolume(fixture.atlas, shown));

    // 끄고 빼도 배치는 줄지 않는다. 텍스처를 다시 만들지 않기 위해서다.
    const VolumeLightmapLayout large = fixture.table.Layout();
    fixture.Remove(PreviewId);
    (void)fixture.Frame();
    CHECK((fixture.table.Layout() == large && MatchesLastVolume(fixture.atlas, published)));
}

// 색인 때문에 층을 넓히면 장수가 준다. 쓰는 벽돌의 수가 적어도 뒤쪽 자리에 있으면 그 자리까지
// 들어야 한다.
TEST(Renderer_VolumeLightmapPreviewGrowthKeepsHighSlots) {
    SystemAllocator allocator;
    constexpr VolumeLightmapUploadLimits Small{128, uint64{1} << 30, 65535};
    constexpr IntVec3 WideCells(16, 16, 8);
    constexpr IntVec3 LargeCells(64, 64, 96);
    constexpr uint32 PartBricks = 1000;
    const auto buildPart = [&](Volume& part, uint32 seed, uint32 bricks) noexcept {
        part.cells = WideCells;
        if (!part.indirection.TryResize(Count(WideCells) * 4) ||
            !FillBricks(part, seed, 1, bricks)) {
            return false;
        }

        for (uint32 brick = 0; brick < bricks; ++brick) {
            const int32 cell = static_cast<int32>(brick);
            const IntVec3 position(cell % 16, cell / 16 % 16, cell / 256);
            SetEntry(part, position, brick, 1);
            if (!part.positions.TryPushBack(position)) {
                return false;
            }
        }

        return true;
    };
    Volume base(allocator);
    Volume removed(allocator);
    Volume part(allocator);
    Volume preview(allocator);
    REQUIRE((BuildPreview(base, 1, WideCells, 8, 1) && buildPart(removed, 2, 2047) &&
             buildPart(part, 3, PartBricks) && BuildPreview(preview, 4, LargeCells, 32, 1)));
    base.isPreview = false;
    Fixture fixture(allocator);
    const auto addUsed = [&](RenderVolumeLightmapId id, Volume& volume) noexcept {
        fixture.Add(id, volume);
        (void)fixture.Frame(Small);
        fixture.Use(id, true);
        (void)fixture.Frame(Small);
    };
    addUsed(BaseId, base);
    addUsed(PartId, removed);
    addUsed(OtherPartId, part);
    fixture.Remove(PartId);
    (void)fixture.Frame(Small);
    CHECK(fixture.table.Layout().bricks == IntVec3(32, 32, 3));
    Volume* const published[] = {&base, &part};
    CHECK(MatchesLastVolume(fixture.atlas, published));

    fixture.Add(PreviewId, preview);
    CHECK(fixture.Frame(Small) == Count(LargeCells / 32));
    CHECK(fixture.table.Layout().bricks == IntVec3(64, 32, 2));
    CHECK(MatchesLastVolume(fixture.atlas, published));
    // 넓힌 배치에서 색인 전체를 쓴다.
    fixture.Use(PreviewId, true);
    (void)fixture.Frame(Small);
    CHECK((fixture.MatchesIndirection() && fixture.atlas.indirection.Size() == Count(LargeCells)));
    CHECK(fixture.atlas.cells == LargeCells);
}

// 미리보기가 켜진 동안 게시된 볼륨을 켜고 꺼도 화면이 그대로면 색인을 올리지 않는다. 미리보기를
// 끄면 마지막 상태가 나온다.
TEST(Renderer_VolumeLightmapPreviewIgnoresPublishedSwitches) {
    SystemAllocator allocator;
    Volume base(allocator);
    Volume part(allocator);
    Volume cell(allocator);
    Volume preview(allocator);
    REQUIRE((BuildBase(base, 1) && BuildPart(part, 2, 5, 20) && BuildPart(cell, 4, 20, 30) &&
             BuildPreview(preview, 3, PreviewCells, 2)));
    cell.isCell = true;
    Fixture fixture(allocator);
    fixture.AddUsed(BaseId, base);
    fixture.AddUsed(PartId, part);
    fixture.AddUsed(PreviewId, preview);
    Volume* const shown[] = {&preview};
    const auto isUntouched = [&]() noexcept {
        (void)fixture.Frame();
        return !fixture.isWholeWritten && fixture.writtenCells == 0 &&
               MatchesLastVolume(fixture.atlas, shown);
    };
    fixture.Use(BaseId, false);
    CHECK(isUntouched());
    fixture.Use(BaseId, true);
    CHECK(isUntouched());
    fixture.Add(OtherPartId, cell);
    CHECK(isUntouched());
    fixture.Use(OtherPartId, true);
    CHECK(isUntouched());
    CHECK((fixture.table.UsedPartCount() == 2 && fixture.table.UsedCellPartCount() == 1));

    // 셀의 조각은 나중에 켜도 다른 조각의 아래에 놓인다.
    fixture.Use(PreviewId, false);
    (void)fixture.Frame();
    Volume* const published[] = {&base, &cell, &part};
    CHECK(MatchesLastVolume(fixture.atlas, published));

    // 켜진 동안 바탕을 끄면 미리보기를 끈 뒤 아무것도 보이지 않는다.
    fixture.Use(PreviewId, true);
    fixture.Use(BaseId, false);
    (void)fixture.Frame();
    CHECK(MatchesLastVolume(fixture.atlas, shown));
    fixture.Use(PreviewId, false);
    (void)fixture.Frame();
    CHECK((!fixture.table.IsEnabled() && fixture.table.Indirection().IsEmpty()));
    CHECK(fixture.table.ContractViolations() == 0);
}

// 초벌을 쓰는 동안 완성 볼륨이 여러 프레임에 걸쳐 올라오고 텍스처가 늘어난다. 거부되면 초벌이
// 남는다.
TEST(Renderer_VolumeLightmapPreviewStaysWhileTheNextOneIsUploaded) {
    SystemAllocator allocator;
    constexpr uint32 BrickLimit = 200;
    constexpr VolumeLightmapUploadLimits Slow{2048, uint64{1} << 30, BrickLimit};
    // lost(벽돌 256개)는 처음 자리에 들고 fine(2048개)은 텍스처를 늘린다.
    constexpr IntVec3 LostCells(16, 16, 8);
    constexpr IntVec3 FineCells(32, 32, 16);
    constexpr IntVec3 HugeCells(16, 16, 8);
    Volume draft(allocator);
    Volume refused(allocator);
    Volume lost(allocator);
    Volume fine(allocator);
    REQUIRE((BuildPreview(draft, 1, PreviewCells, 2) && BuildPreview(refused, 2, HugeCells, 1) &&
             BuildPreview(lost, 3, LostCells, 2) && BuildPreview(fine, 4, FineCells, 2)));
    Fixture fixture(allocator);
    fixture.AddUsed(PreviewId, draft);
    Volume* const shown[] = {&draft};
    fixture.Add(OtherPreviewId, refused);
    CHECK(fixture.Frame({40, uint64{1} << 30, 65535}) == 0);
    CHECK(refused.status.Reason() == ErrorCode::CapacityExceeded);
    CHECK(MatchesLastVolume(fixture.atlas, shown));

    fixture.Add(NextId, lost);
    CHECK(fixture.Frame(Slow) == BrickLimit);
    fixture.table.RejectUploading(ErrorCode::Unsupported, "test");
    CHECK(lost.status.Reason() == ErrorCode::Unsupported);
    (void)fixture.Frame();
    CHECK(MatchesLastVolume(fixture.atlas, shown));

    const VolumeLightmapLayout before = fixture.table.ResidentLayout();
    const uint32 total = static_cast<uint32>(Count(FineCells / 2));
    REQUIRE(before.Capacity() < PreviewBricks + total);
    fixture.Add(PartId, fine);
    // 늘리는 프레임을 잃어도 켜진 것은 그대로다.
    fixture.LoseFrame(Slow);
    uint32 uploaded = 0;
    while (fine.status.State() == RenderVolumeLightmapState::Uploading) {
        const uint32 bricks = fixture.Frame(Slow);
        REQUIRE(bricks != 0);
        uploaded += bricks;
        CHECK(MatchesLastVolume(fixture.atlas, shown));
    }

    CHECK((uploaded == total && fixture.table.Layout().Capacity() >= PreviewBricks + total));
    Switch(fixture, PreviewId, PartId);
    fixture.Remove(PreviewId);
    (void)fixture.Frame();
    Volume* const next[] = {&fine};
    CHECK((fixture.atlas.cells == FineCells && MatchesLastVolume(fixture.atlas, next)));
    CHECK(fixture.table.ContractViolations() == 0);
}

// 한 packet에서 여러 번 바꿔도 마지막 상태가 나온다.
TEST(Renderer_VolumeLightmapPreviewFollowsTheLastSwitch) {
    SystemAllocator allocator;
    Volume base(allocator);
    Volume first(allocator);
    Volume second(allocator);
    REQUIRE((BuildBase(base, 1) && BuildPreview(first, 2, PreviewCells, 2) &&
             BuildPreview(second, 3, IntVec3(4, 8, 8), 4)));
    Fixture fixture(allocator);
    fixture.AddUsed(BaseId, base);
    fixture.Add(PreviewId, first);
    fixture.Add(OtherPreviewId, second);
    (void)fixture.Frame();
    Volume* const published[] = {&base};
    Volume* const shown[] = {&second};

    const auto apply = [&](Span<const RenderVolumeLightmapUse> uses) noexcept {
        SceneChangeList changes;
        changes.volumeLightmapUses = uses;
        fixture.Apply(changes);
        (void)fixture.Frame();
    };
    const RenderVolumeLightmapUse both[] = {{PreviewId, true}, {OtherPreviewId, true}};
    apply(both);
    CHECK(MatchesLastVolume(fixture.atlas, shown));
    const RenderVolumeLightmapUse back[] = {
        {PreviewId, true}, {PreviewId, false}, {OtherPreviewId, false}};
    apply(back);
    CHECK(MatchesLastVolume(fixture.atlas, published));
    const RenderVolumeLightmapUse blink[] = {{OtherPreviewId, true}, {OtherPreviewId, false}};
    apply(blink);
    CHECK(MatchesLastVolume(fixture.atlas, published));
    CHECK(fixture.table.ContractViolations() == 0);
}

// 게시된 볼륨이 들 자리가 없으면 미리보기를 먼저 거부한다.
TEST(Renderer_VolumeLightmapPreviewYieldsToPublishedVolumes) {
    SystemAllocator allocator;
    // 자리가 64개다(위와 같다).
    constexpr VolumeLightmapUploadLimits Small{40, uint64{1} << 30, 65535};
    Volume base(allocator);
    Volume part(allocator);
    Volume preview(allocator);
    Volume coarse(allocator);
    Volume next(allocator);
    REQUIRE((BuildBase(base, 1) && BuildPart(part, 2, 0, 50) &&
             BuildPreview(preview, 3, PreviewCells, 2) &&
             BuildPreview(coarse, 4, PreviewCells, 2, 2) && BuildBase(next, 5)));
    Fixture fixture(allocator);
    fixture.Add(BaseId, base);
    (void)fixture.Frame(Small);
    fixture.Use(BaseId, true);
    fixture.Add(PreviewId, preview);
    CHECK(fixture.Frame(Small) == PreviewBricks);
    fixture.Use(PreviewId, true);
    (void)fixture.Frame(Small);
    Volume* const shown[] = {&preview};
    CHECK(MatchesLastVolume(fixture.atlas, shown));

    // 조각 50개는 바탕 8개와는 들지만 미리보기까지는 들지 않는다.
    fixture.Add(PartId, part);
    CHECK(fixture.Frame(Small) == 50);
    CHECK((part.status.State() == RenderVolumeLightmapState::Ready &&
           preview.status.Reason() == ErrorCode::CapacityExceeded));
    fixture.Use(PartId, true);
    (void)fixture.Frame(Small);
    Volume* const published[] = {&base, &part};
    CHECK(MatchesLastVolume(fixture.atlas, published));
    CHECK(fixture.table.UsedSlotCount() == 8 + 50);

    // 벽돌 크기가 다른 미리보기도 새 바탕을 막지 않는다. 같은 packet에 먼저 들어도 그렇다.
    Fixture other(allocator);
    const RenderVolumeLightmapAdd adds[] = {{PreviewId, DescOf(coarse)}, {NextId, DescOf(next)}};
    SceneChangeList changes;
    changes.volumeLightmapAdds = adds;
    other.Apply(changes);
    CHECK(other.Frame(Small) == 8);
    CHECK((next.status.State() == RenderVolumeLightmapState::Ready &&
           coarse.status.Reason() == ErrorCode::CapacityExceeded));
    CHECK((fixture.table.ContractViolations() == 0 && other.table.ContractViolations() == 0));
}

} // namespace volume_lightmap_preview_tests_file
