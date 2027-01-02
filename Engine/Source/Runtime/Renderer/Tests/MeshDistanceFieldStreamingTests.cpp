#include "../../RenderBase/Tests/CapturedLogs.h"
#include "MeshDistanceFieldTestData.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/ElementRangeAllocator.h>
#include <Renderer/MeshDistanceFieldAtlasAllocator.h>
#include <Renderer/MeshDistanceFieldData.h>
#include <Renderer/MeshDistanceFieldStreaming.h>
#include <Shared/DistanceFieldSceneLayout.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 메시 거리장의 할당자·스트리밍 상태 기계·CPU 표본 시험이다(Docs/Design/Renderer 37.5b절 4). 읽기는
// 시험이 명시로 끝낸다(sleep 없음).
using namespace rocks;
using namespace rocks::render;

namespace mesh_distance_field_streaming_tests_file {

using distance_field_test::Field;
using distance_field_test::FieldSource;

constexpr uint32 BricksPerSlice = MeshDistanceFieldAtlasBricksPerSlice;
constexpr RenderMeshShapeKey Shape{{1, 2}, {3, 4}};

TEST(MeshDistanceFieldAtlas_DepthRounding) {
    CHECK(MeshDistanceFieldAtlasDepth(0) == 0);
    CHECK(MeshDistanceFieldAtlasDepth(1) == 1);
    CHECK(MeshDistanceFieldAtlasDepth(BricksPerSlice) == 1);
    CHECK(MeshDistanceFieldAtlasDepth(BricksPerSlice + 1) == 2);
    CHECK(MeshDistanceFieldAtlasDepth(2 * BricksPerSlice + 1) == 4);
    CHECK(MeshDistanceFieldAtlasDepth(16 * BricksPerSlice + 1) == 32);
    CHECK(MeshDistanceFieldAtlasDepth(32 * BricksPerSlice) == 32);
    CHECK(MeshDistanceFieldAtlasDepth(32 * BricksPerSlice + 1) == 36);
    CHECK(MeshDistanceFieldAtlasDepth(36 * BricksPerSlice) == 36);
    CHECK(MeshDistanceFieldAtlasDepth(37 * BricksPerSlice) == 40);
}

// 묶음 단위로 주고, 나중에 놓은 묶음부터 다시 준다. 상한을 넘으면 그대로다.
TEST(MeshDistanceFieldAtlas_ReusesFreedBlocks) {
    SystemAllocator allocator;
    MeshDistanceFieldAtlasAllocator atlas(allocator);
    Array<uint32> first(allocator);
    Array<uint32> second(allocator);
    Array<uint32> third(allocator);
    CHECK(atlas.Allocate(1, first).Error() == ErrorCode::CapacityExceeded);
    atlas.SetCapacity(4 * 16 + 5);
    CHECK(atlas.CapacityBricks() == 64);
    REQUIRE(atlas.Allocate(17, first));
    REQUIRE(atlas.Allocate(16, second));
    CHECK(first.Size() == 2 && second.Size() == 1);
    CHECK(MeshDistanceFieldAtlasAllocator::BrickAt(first.View(), 16) == 16);
    CHECK(MeshDistanceFieldAtlasAllocator::BrickAt(second.View(), 3) == 35);
    CHECK(atlas.AllocatedBricks() == 48 && atlas.HighWaterBricks() == 48);

    CHECK(atlas.Allocate(33, third).Error() == ErrorCode::CapacityExceeded);
    CHECK(third.IsEmpty() && atlas.AllocatedBricks() == 48);

    atlas.Free(first);
    CHECK(first.IsEmpty() && atlas.AllocatedBricks() == 16 && atlas.HighWaterBricks() == 48);
    REQUIRE(atlas.Allocate(33, third));
    REQUIRE(third.Size() == 3);
    // 놓은 1, 0번 묶음 뒤에 새 묶음이다.
    CHECK(third[0] == 1 && third[1] == 0 && third[2] == 3);
    CHECK(atlas.AllocatedBricks() == 64);

    // brick이 없는 mip은 묶음을 쓰지 않는다.
    REQUIRE(atlas.Allocate(0, first));
    CHECK(first.IsEmpty());
}

TEST(ElementRangeAllocator_MergesAndShrinks) {
    SystemAllocator allocator;
    ElementRangeAllocator ranges(allocator, 100);
    CHECK(ranges.Allocate(0).Error() == ErrorCode::InvalidArgument);
    CHECK(ranges.Allocate(101).Error() == ErrorCode::CapacityExceeded);
    REQUIRE(ranges.Allocate(10).Value() == 0);
    REQUIRE(ranges.Allocate(20).Value() == 10);
    REQUIRE(ranges.Allocate(30).Value() == 30);
    REQUIRE(ranges.Allocate(40).Value() == 60);
    CHECK(ranges.Allocate(1).Error() == ErrorCode::CapacityExceeded);

    // 떨어진 두 구간을 놓고 그 사이를 놓으면 하나로 합쳐진다.
    ranges.Free(0, 10);
    ranges.Free(30, 30);
    CHECK(ranges.Allocate(31).Error() == ErrorCode::CapacityExceeded);
    ranges.Free(10, 20);
    CHECK(ranges.Size() == 100 && ranges.AllocatedCount() == 40);
    REQUIRE(ranges.Allocate(60).Value() == 0);

    // 끝을 놓으면 크기가 줄고, 앞의 빈 구간과 이어지면 함께 준다.
    ranges.Free(0, 60);
    ranges.Free(60, 40);
    CHECK(ranges.Size() == 0 && ranges.AllocatedCount() == 0);
    REQUIRE(ranges.Allocate(5).Value() == 0);
}

TEST(MeshDistanceFieldData_RejectsBrokenFields) {
    SystemAllocator allocator;
    Field field(allocator);
    REQUIRE(field.BuildSphere(50.0, 0.8, 4, 3));
    FieldSource source(allocator, field);
    CHECK(ValidateRenderMeshDistanceField(field.Desc(&source)));

    const auto errorOf = [&](auto&& change) noexcept {
        RenderMeshDistanceFieldMip mips[RenderMeshDistanceFieldMips] = {
            field.mips[0], field.mips[1], field.mips[2]};
        RenderMeshDistanceFieldDesc desc = field.Desc(&source);
        desc.mips = Span<const RenderMeshDistanceFieldMip>(mips, 3);
        change(desc, mips);
        return ValidateRenderMeshDistanceField(desc).Error();
    };
    using Desc = RenderMeshDistanceFieldDesc;
    using Mip = RenderMeshDistanceFieldMip;
    CHECK(errorOf([](Desc& desc, Mip*) noexcept { desc.source = nullptr; }) ==
          ErrorCode::InvalidArgument);
    CHECK(errorOf([](Desc& desc, Mip*) noexcept { desc.extent.y = 0.0; }) ==
          ErrorCode::InvalidArgument);
    CHECK(errorOf([](Desc& desc, Mip*) noexcept { desc.mips = {}; }) == ErrorCode::InvalidArgument);
    CHECK(errorOf([](Desc&, Mip* mips) noexcept { mips[0].brickCountX = 0; }) ==
          ErrorCode::InvalidArgument);
    CHECK(errorOf([](Desc&, Mip* mips) noexcept { mips[0].brickCountZ = 1024; }) ==
          ErrorCode::InvalidArgument);
    CHECK(errorOf([](Desc&, Mip* mips) noexcept { mips[1].brickCount = 9; }) ==
          ErrorCode::InvalidArgument);
    CHECK(errorOf([](Desc&, Mip* mips) noexcept { mips[1].maxDistance = 0.0f; }) ==
          ErrorCode::InvalidArgument);
    CHECK(errorOf([](Desc& desc, Mip*) noexcept {
              desc.coarsestData = desc.coarsestData.Slice(0, desc.coarsestData.Size() - 1);
          }) == ErrorCode::InvalidArgument);

    // 칸 값은 칸 순서대로 0, 1, 2…여야 한다.
    REQUIRE(field.mips[2].brickCount == 1);
    StoreLittleEndian<uint32>(field.bytes[2].Data(), 1u);
    CHECK(ValidateRenderMeshDistanceField(field.Desc(&source)).Error() == ErrorCode::CorruptData);
    StoreLittleEndian<uint32>(field.bytes[2].Data(), RenderMeshDistanceFieldEmptyBrick);
    CHECK(ValidateRenderMeshDistanceField(field.Desc(&source)).Error() == ErrorCode::CorruptData);
}

// 표의 칸이 올린 brick을 가리키고 올린 byte가 mip의 것과 같은지다(그 mip만 올린 갱신에서 본다).
bool UploadMatchesMip(const MeshDistanceFieldStreaming& streaming, const Field& field, uint32 mip,
                      uint32 firstUpload, uint32 firstIndirection) noexcept {
    const RenderMeshDistanceFieldMip& layout = field.mips[mip];
    const uint8* bytes = field.bytes[mip].Data();
    const usize cells = static_cast<usize>(layout.CellCount());
    for (usize cell = 0; cell < cells; ++cell) {
        const uint32 brick = LoadLittleEndian<uint32>(bytes + cell * sizeof(uint32));
        const uint32 stored = streaming.Indirection()[firstIndirection + cell];
        const uint32 expected = brick == RenderMeshDistanceFieldEmptyBrick
                                    ? RenderMeshDistanceFieldEmptyBrick
                                    : streaming.UploadBricks()[firstUpload + brick];
        if (stored != expected) {
            return false;
        }
    }

    return platform::MemoryEquals(streaming.UploadData().Data() +
                                      usize{firstUpload} * RenderMeshDistanceFieldBrickBytes,
                                  bytes + cells * sizeof(uint32),
                                  usize{layout.brickCount} * RenderMeshDistanceFieldBrickBytes);
}

uint32 RowInteger(float value) noexcept {
    return static_cast<uint32>(value);
}

// 객체가 생긴 갱신에 가장 거친 mip이 올라오고, 표의 행이 그 mip을 가리킨다.
TEST(MeshDistanceFieldStreaming_CoarsestMipComesFirst) {
    SystemAllocator allocator;
    Field field(allocator);
    REQUIRE(field.BuildSphere(50.0, 0.8, 4, 3));
    FieldSource source(allocator, field);
    MeshDistanceFieldStreaming streaming(allocator);
    streaming.SetAtlasDepthLimit(32);
    REQUIRE(streaming.Track(7, field.Desc(&source)));
    CHECK(streaming.Track(7, field.Desc(&source)).Error() == ErrorCode::AlreadyExists);
    const uint32 asset = streaming.AssetOf(7);
    REQUIRE(asset != NoDistanceFieldAsset);
    CHECK(streaming.AssetOf(6) == NoDistanceFieldAsset &&
          streaming.AssetOf(1000) == NoDistanceFieldAsset);
    CHECK(streaming.Extent(asset).x == 50.0 && !streaming.IsMostlyTwoSided(asset));
    CHECK(streaming.Mips(asset).Size() == 3);

    REQUIRE(streaming.Update());
    CHECK(streaming.UploadBricks().IsEmpty() && streaming.AtlasDepth() == 0);
    streaming.AddObject(asset, 1);
    REQUIRE(streaming.Update());
    CHECK(streaming.ResidentMips(asset) == 1 && source.reads == 0);
    CHECK(streaming.UploadBricks().Size() == field.mips[2].brickCount);
    CHECK(streaming.AtlasDepth() == 1 && !streaming.DirtyAssets().IsEmpty());
    REQUIRE(streaming.DirtyIndirection().Size() == 1);
    CHECK(streaming.DirtyIndirection()[0] ==
          (ElementRange{0, static_cast<uint32>(field.mips[2].CellCount())}));
    CHECK(UploadMatchesMip(streaming, field, 2, 0, 0));

    const shader::ShaderFloat4* row =
        streaming.AssetRows().Data() + usize{asset} * DistanceFieldAssetFloat4Count;
    CHECK(row[DistanceFieldAssetMipCells].x == static_cast<float>(field.mips[2].brickCountX) &&
          row[DistanceFieldAssetMipCells].w == 1.0f);
    CHECK(row[DistanceFieldAssetMipScale].x == field.mips[2].volumeToBrickScale.x &&
          row[DistanceFieldAssetMipScale].w == 0.0f);
    CHECK(row[DistanceFieldAssetMipAdd].y == field.mips[2].volumeToBrickAdd.y &&
          row[DistanceFieldAssetMipAdd].w == field.mips[2].maxDistance);
    // 올라오지 않은 mip의 칸은 0이다.
    CHECK(row[DistanceFieldAssetMipFloat4Count + DistanceFieldAssetMipCells].x == 0.0f);

    // 올리지 않은 brick이 남아 있으면 아무것도 바뀌지 않는다.
    streaming.ChangeObject(asset, 1, 3);
    REQUIRE(streaming.Update());
    CHECK(source.reads == 0 && streaming.UploadBricks().Size() == field.mips[2].brickCount);
    streaming.MarkUploaded();
    CHECK(streaming.UploadBricks().IsEmpty() && streaming.UploadData().IsEmpty() &&
          streaming.DirtyAssets().IsEmpty() && streaming.DirtyIndirection().IsEmpty());

    // 읽은 mip이 이어서 올라온다.
    REQUIRE(streaming.Update());
    REQUIRE(source.pending.Size() == 1);
    CHECK(source.lastPart == 1);
    source.Complete();
    REQUIRE(streaming.Update());
    CHECK(streaming.ResidentMips(asset) == 2);
    CHECK(UploadMatchesMip(streaming, field, 1, 0, static_cast<uint32>(field.mips[2].CellCount())));
    CHECK(RowInteger(row[DistanceFieldAssetMipCells].w) == 2 &&
          RowInteger(row[DistanceFieldAssetMipFloat4Count + DistanceFieldAssetMipCells].w) == 2);
    CHECK(RowInteger(row[DistanceFieldAssetMipFloat4Count + DistanceFieldAssetMipScale].w) ==
          static_cast<uint32>(field.mips[2].CellCount()));
    streaming.MarkUploaded();
    source.CompleteAll();
    REQUIRE(streaming.Update());
    CHECK(streaming.ResidentMips(asset) == 3 && source.reads == 2);
    const MeshDistanceFieldStreamingStats stats = streaming.Stats();
    CHECK(stats.activeAssets == 1 && stats.completeAssets == 1 && stats.pendingReads == 0);
    CHECK(stats.bricks ==
          field.mips[0].brickCount + field.mips[1].brickCount + field.mips[2].brickCount);
}

// 둘째 mip 요청을 셋째보다 먼저 내고, 에셋마다 읽기는 하나다.
TEST(MeshDistanceFieldStreaming_SecondMipsBeforeThird) {
    SystemAllocator allocator;
    Field field(allocator);
    REQUIRE(field.BuildSphere(50.0, 0.8, 4, 3));
    Array<uint32> order(allocator);
    FieldSource first(allocator, field);
    FieldSource second(allocator, field);
    first.order = &order;
    first.id = 1;
    second.order = &order;
    second.id = 2;
    MeshDistanceFieldStreaming streaming(allocator);
    streaming.SetAtlasDepthLimit(32);
    REQUIRE(streaming.Track(0, field.Desc(&first)));
    const uint32 one = streaming.AssetOf(0);
    streaming.AddObject(one, 2);
    REQUIRE(streaming.Update());
    streaming.MarkUploaded();
    REQUIRE(first.pending.Size() == 1);
    first.Complete();
    REQUIRE(streaming.Update());
    streaming.MarkUploaded();
    REQUIRE(streaming.ResidentMips(one) == 2 && first.pending.IsEmpty());

    REQUIRE(streaming.Track(1, field.Desc(&second)));
    const uint32 two = streaming.AssetOf(1);
    streaming.ChangeObject(one, 2, 3);
    streaming.AddObject(two, 3);
    order.Clear();
    REQUIRE(streaming.Update());
    streaming.MarkUploaded();
    REQUIRE(order.Size() == 2);
    CHECK(order[0] == 21 && order[1] == 10);
    REQUIRE(streaming.Update());
    CHECK(order.Size() == 2 && streaming.Stats().pendingReads == 2);
    first.CompleteAll();
    second.CompleteAll();
}

// 상한을 넘은 mip은 다음 갱신으로 미루고, 적어도 하나는 올린다.
TEST(MeshDistanceFieldStreaming_UploadLimitDefersMips) {
    SystemAllocator allocator;
    Field field(allocator);
    REQUIRE(field.BuildSphere(50.0, 0.8, 4, 2));
    FieldSource sources[] = {FieldSource(allocator, field), FieldSource(allocator, field)};
    MeshDistanceFieldStreaming streaming(allocator);
    streaming.SetAtlasDepthLimit(32);
    MeshDistanceFieldStreamingSettings settings;
    settings.uploadLimitBytes = 1;
    streaming.SetSettings(settings);
    for (uint32 index = 0; index < 2; ++index) {
        REQUIRE(streaming.Track(index, field.Desc(&sources[index])));
        streaming.AddObject(streaming.AssetOf(index), 3);
    }

    // 가장 거친 mip은 상한을 보지 않는다.
    REQUIRE(streaming.Update());
    CHECK(streaming.ResidentMips(0) == 1 && streaming.ResidentMips(1) == 1);
    streaming.MarkUploaded();
    sources[0].CompleteAll();
    sources[1].CompleteAll();
    REQUIRE(streaming.Update());
    streaming.MarkUploaded();
    CHECK(streaming.ResidentMips(0) == 2 && streaming.ResidentMips(1) == 1);
    REQUIRE(streaming.Update());
    CHECK(streaming.ResidentMips(1) == 2);
}

// 목표 깊이에 닿으면 가장 거친 mip만 올린다. forceMips는 거리를 무시한다.
TEST(MeshDistanceFieldStreaming_TargetDepthAndForcedMips) {
    SystemAllocator allocator;
    Field field(allocator);
    REQUIRE(field.BuildSphere(50.0, 0.8, 4, 3));
    FieldSource source(allocator, field);
    MeshDistanceFieldStreaming streaming(allocator);
    streaming.SetAtlasDepthLimit(32);
    MeshDistanceFieldStreamingSettings settings;
    settings.atlasMaxDepth = 1;
    streaming.SetSettings(settings);
    REQUIRE(streaming.Track(0, field.Desc(&source)));
    streaming.AddObject(0, 3);
    REQUIRE(streaming.Update());
    streaming.MarkUploaded();
    CHECK(streaming.ResidentMips(0) == 1 && source.reads == 0);

    settings.atlasMaxDepth = 32;
    settings.forceMips = 1;
    streaming.SetSettings(settings);
    REQUIRE(streaming.Update());
    CHECK(source.reads == 0);
    settings.forceMips = 2;
    streaming.SetSettings(settings);
    streaming.ChangeObject(0, 3, 1);
    REQUIRE(streaming.Update());
    source.CompleteAll();
    REQUIRE(streaming.Update());
    CHECK(streaming.ResidentMips(0) == 2 && source.reads == 1);
}

// 원하는 수가 줄면 갱신마다 한 단계씩, 객체가 없으면 한 번에 놓는다. 소스는 한 번 놓는다.
TEST(MeshDistanceFieldStreaming_DropsAndReleasesOnce) {
    SystemAllocator allocator;
    Field field(allocator);
    REQUIRE(field.BuildSphere(50.0, 0.8, 4, 3));
    FieldSource source(allocator, field);
    MeshDistanceFieldStreaming streaming(allocator);
    streaming.SetAtlasDepthLimit(32);
    REQUIRE(streaming.Track(0, field.Desc(&source)));
    streaming.AddObject(0, 3);
    streaming.AddObject(0, 1);
    for (uint32 step = 0; step < 4; ++step) {
        REQUIRE(streaming.Update());
        streaming.MarkUploaded();
        source.CompleteAll();
    }

    REQUIRE(streaming.ResidentMips(0) == 3);
    const uint32 depthBefore = streaming.AtlasDepth();
    streaming.RemoveObject(0, 3);
    REQUIRE(streaming.Update());
    CHECK(streaming.ResidentMips(0) == 2 && !streaming.DirtyAssets().IsEmpty());
    streaming.MarkUploaded();
    REQUIRE(streaming.Update());
    CHECK(streaming.ResidentMips(0) == 1);
    streaming.MarkUploaded();

    streaming.ChangeObject(0, 1, 3);
    for (uint32 step = 0; step < 4; ++step) {
        REQUIRE(streaming.Update());
        streaming.MarkUploaded();
        source.CompleteAll();
    }

    REQUIRE(streaming.ResidentMips(0) == 3 && streaming.AtlasDepth() == depthBefore);
    streaming.Untrack(0);
    CHECK(streaming.AssetOf(0) == NoDistanceFieldAsset && source.releases == 0);
    streaming.RemoveObject(0, 3);
    REQUIRE(streaming.Update());
    CHECK(streaming.ResidentMips(0) == 0);
    streaming.CollectReleased();
    CHECK(source.releases == 1);
    streaming.Untrack(0);
    streaming.CollectReleased();
    CHECK(source.releases == 1);

    // 빈 행을 다시 쓴다.
    FieldSource next(allocator, field);
    REQUIRE(streaming.Track(5, field.Desc(&next)));
    CHECK(streaming.AssetOf(5) == 0);
}

// 모양 열쇠가 같은 메시들은 행 하나를 나눠 쓴다(53.14.6절). 하나가 빠져도 올라온 mip이 남고, 소스는
// 받은 추가의 수만큼 놓는다.
TEST(MeshDistanceFieldStreaming_SameShapeSharesOneAsset) {
    SystemAllocator allocator;
    Field field(allocator);
    REQUIRE(field.BuildSphere(50.0, 0.8, 4, 3));
    FieldSource source(allocator, field);
    MeshDistanceFieldStreaming streaming(allocator);
    streaming.SetAtlasDepthLimit(32);
    REQUIRE(streaming.Track(0, field.Desc(&source), Shape));
    CHECK(source.releases == 0);
    REQUIRE(streaming.Track(4, field.Desc(&source), Shape));
    const uint32 asset = streaming.AssetOf(4);
    CHECK(asset == streaming.AssetOf(0) && source.releases == 1);
    CHECK(streaming.Track(4, field.Desc(&source), Shape).Error() == ErrorCode::AlreadyExists);
    CHECK(source.releases == 1);
    streaming.AddObject(asset, 3);
    for (uint32 step = 0; step < 4; ++step) {
        REQUIRE(streaming.Update());
        streaming.MarkUploaded();
        source.CompleteAll();
    }

    REQUIRE(streaming.ResidentMips(asset) == 3);
    const uint32 reads = source.reads;
    // 행을 만든 메시가 먼저 빠진다.
    streaming.Untrack(0);
    REQUIRE(streaming.Update());
    CHECK(streaming.AssetOf(0) == NoDistanceFieldAsset && streaming.AssetOf(4) == asset);
    CHECK(streaming.ResidentMips(asset) == 3 && source.reads == reads && source.releases == 1);
    REQUIRE(streaming.Track(2, field.Desc(&source), Shape));
    CHECK(streaming.AssetOf(2) == asset && source.releases == 2);

    streaming.Untrack(4);
    streaming.Untrack(2);
    streaming.RemoveObject(asset, 3);
    CHECK(source.releases == 2);
    REQUIRE(streaming.Update());
    streaming.CollectReleased();
    CHECK(source.releases == 3 && streaming.ResidentMips(asset) == 0);
}

// 마지막 메시가 빠져 정리를 기다리는 행에는 새 메시를 붙이지 않는다. 옛 행이 사라져도 열쇠는 새
// 행의 것이다.
TEST(MeshDistanceFieldStreaming_ReleasingAssetIsNotShared) {
    SystemAllocator allocator;
    Field field(allocator);
    REQUIRE(field.BuildSphere(50.0, 0.8, 4, 3));
    FieldSource source(allocator, field);
    MeshDistanceFieldStreaming streaming(allocator);
    streaming.SetAtlasDepthLimit(32);
    REQUIRE(streaming.Track(0, field.Desc(&source), Shape));
    const uint32 old = streaming.AssetOf(0);
    streaming.AddObject(old, 1);
    REQUIRE(streaming.Update());
    streaming.MarkUploaded();
    streaming.Untrack(0);
    REQUIRE(streaming.Track(1, field.Desc(&source), Shape));
    const uint32 next = streaming.AssetOf(1);
    CHECK(next != old && source.releases == 0);
    streaming.RemoveObject(old, 1);
    REQUIRE(streaming.Update());
    streaming.CollectReleased();
    CHECK(source.releases == 1);
    REQUIRE(streaming.Track(2, field.Desc(&source), Shape));
    CHECK(streaming.AssetOf(2) == next && source.releases == 2);
}

// 소스가 다르면 앞의 소스가 닫혔을 수 있다. 새 행을 만들고 열쇠를 옮긴다. 앞의 행을 놓아도 옮긴
// 열쇠는 남는다.
TEST(MeshDistanceFieldStreaming_NewSourceTakesTheShape) {
    SystemAllocator allocator;
    render::testing::CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    Field field(allocator);
    REQUIRE(field.BuildSphere(50.0, 0.8, 4, 3));
    FieldSource first(allocator, field);
    FieldSource second(allocator, field);
    MeshDistanceFieldStreaming streaming(allocator);
    REQUIRE(streaming.Track(0, field.Desc(&first), Shape));
    REQUIRE(streaming.Track(1, field.Desc(&second), Shape));
    CHECK(streaming.AssetOf(1) != streaming.AssetOf(0));
    CHECK(first.releases == 0 && second.releases == 0);
    REQUIRE(streaming.Track(2, field.Desc(&second), Shape));
    CHECK(streaming.AssetOf(2) == streaming.AssetOf(1) && second.releases == 1);
    streaming.Untrack(0);
    CHECK(first.releases == 1);
    REQUIRE(streaming.Track(3, field.Desc(&second), Shape));
    CHECK(streaming.AssetOf(3) == streaming.AssetOf(1) && second.releases == 2);
    CHECK(logs.CountAll(LogLevel::Error) == 0);
}

// 열쇠가 같은데 거리장이 다르면 나누지 않고 Error를 남긴다. 빈 열쇠는 늘 따로다.
TEST(MeshDistanceFieldStreaming_DifferentFieldsAreNotShared) {
    SystemAllocator allocator;
    render::testing::CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    Field field(allocator);
    Field larger(allocator);
    Field shorter(allocator);
    REQUIRE(field.BuildSphere(50.0, 0.8, 4, 3) && larger.BuildSphere(60.0, 0.8, 4, 3) &&
            shorter.BuildSphere(50.0, 0.8, 4, 1));
    FieldSource source(allocator, field);
    MeshDistanceFieldStreaming streaming(allocator);
    REQUIRE(streaming.Track(0, field.Desc(&source), Shape));
    REQUIRE(streaming.Track(1, larger.Desc(&source), Shape));
    REQUIRE(streaming.Track(2, shorter.Desc(&source), Shape));
    RenderMeshDistanceFieldDesc twoSided = field.Desc(&source);
    twoSided.mostlyTwoSided = true;
    REQUIRE(streaming.Track(3, twoSided, Shape));
    for (uint32 mesh = 1; mesh < 4; ++mesh) {
        CHECK(streaming.AssetOf(mesh) != streaming.AssetOf(mesh - 1));
    }

    CHECK(source.releases == 0 && streaming.Extent(streaming.AssetOf(1)).x == 60.0);
    CHECK(logs.CountAll(LogLevel::Error) == 3);
    // 따로 둔 메시가 빠져도 처음 메시의 열쇠는 남는다.
    streaming.Untrack(1);
    CHECK(source.releases == 1);
    REQUIRE(streaming.Track(5, field.Desc(&source), Shape));
    CHECK(streaming.AssetOf(5) == streaming.AssetOf(0) && source.releases == 2);

    REQUIRE(streaming.Track(6, field.Desc(&source)));
    REQUIRE(streaming.Track(7, field.Desc(&source)));
    CHECK(streaming.AssetOf(6) != streaming.AssetOf(7) && source.releases == 2);
    CHECK(logs.CountAll(LogLevel::Error) == 3);
}

// 할당에 실패한 추가는 아무것도 남기지 않는다. 소스도 부르는 쪽이 놓는다.
TEST(MeshDistanceFieldStreaming_SharedTrackSurvivesAllocationFailure) {
    SystemAllocator backing;
    Field field(backing);
    REQUIRE(field.BuildSphere(50.0, 0.8, 4, 3));
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= 40; ++attempt) {
        FieldSource source(backing, field);
        test::NFailAllocator allocator(backing);
        MeshDistanceFieldStreaming streaming(allocator);
        allocator.FailOnAttempt(attempt);
        auto tracked = streaming.Track(0, field.Desc(&source), Shape);
        if (!tracked) {
            ++failures;
            CHECK(tracked.Error() == ErrorCode::OutOfMemory && source.releases == 0);
            CHECK(streaming.AssetOf(0) == NoDistanceFieldAsset);
            REQUIRE(streaming.Track(0, field.Desc(&source), Shape));
        }

        REQUIRE(streaming.Track(1, field.Desc(&source), Shape));
        CHECK(streaming.AssetOf(1) == streaming.AssetOf(0) && source.releases == 1);
    }

    CHECK(failures > 4);
}

// 읽는 사이 객체와 메시가 없어지면 취소하고, complete가 온 뒤에 소스를 놓는다.
TEST(MeshDistanceFieldStreaming_ReleaseWaitsForTheRead) {
    SystemAllocator allocator;
    Field field(allocator);
    REQUIRE(field.BuildSphere(50.0, 0.8, 4, 3));
    FieldSource source(allocator, field);
    MeshDistanceFieldStreaming streaming(allocator);
    streaming.SetAtlasDepthLimit(32);
    REQUIRE(streaming.Track(0, field.Desc(&source)));
    streaming.AddObject(0, 2);
    REQUIRE(streaming.Update());
    streaming.MarkUploaded();
    REQUIRE(source.pending.Size() == 1);
    streaming.RemoveObject(0, 2);
    streaming.Untrack(0);
    CHECK(source.cancels == 1);
    REQUIRE(streaming.Update());
    streaming.MarkUploaded();
    CHECK(source.releases == 0 && streaming.ResidentMips(0) == 0);
    source.Complete(ErrorCode::Cancelled);
    streaming.CollectReleased();
    CHECK(source.releases == 1);

    // 원하는 수가 준 읽기는 끝나도 버리고, 다시 원하면 새로 읽는다.
    FieldSource other(allocator, field);
    REQUIRE(streaming.Track(1, field.Desc(&other)));
    const uint32 asset = streaming.AssetOf(1);
    streaming.AddObject(asset, 2);
    REQUIRE(streaming.Update());
    streaming.MarkUploaded();
    streaming.ChangeObject(asset, 2, 1);
    REQUIRE(streaming.Update());
    CHECK(other.cancels == 1);
    other.Complete();
    streaming.ChangeObject(asset, 1, 2);
    REQUIRE(streaming.Update());
    CHECK(streaming.ResidentMips(asset) == 1 && other.reads == 2);
    other.CompleteAll();
    REQUIRE(streaming.Update());
    CHECK(streaming.ResidentMips(asset) == 2);
}

// 읽기 실패·손상 byte는 그 mip을 다시 요청하지 않고 거친 mip을 계속 쓴다.
TEST(MeshDistanceFieldStreaming_FailedReadsKeepCoarserMips) {
    SystemAllocator allocator;
    Field field(allocator);
    REQUIRE(field.BuildSphere(50.0, 0.8, 4, 3));
    FieldSource failed(allocator, field);
    FieldSource corrupt(allocator, field);
    FieldSource refused(allocator, field);
    refused.failStart = ErrorCode::IoError;
    MeshDistanceFieldStreaming streaming(allocator);
    streaming.SetAtlasDepthLimit(32);
    REQUIRE(streaming.Track(0, field.Desc(&failed)));
    REQUIRE(streaming.Track(1, field.Desc(&corrupt)));
    REQUIRE(streaming.Track(2, field.Desc(&refused)));
    for (uint32 asset = 0; asset < 3; ++asset) {
        streaming.AddObject(asset, 3);
    }

    REQUIRE(streaming.Update());
    streaming.MarkUploaded();
    REQUIRE(failed.pending.Size() == 1 && corrupt.pending.Size() == 1);
    failed.Complete(ErrorCode::IoError);
    corrupt.Complete();
    for (uint32 step = 0; step < 3; ++step) {
        REQUIRE(streaming.Update());
        streaming.MarkUploaded();
        if (!corrupt.pending.IsEmpty()) {
            corrupt.Complete(ErrorCode::None, true);
        }
    }

    CHECK(streaming.ResidentMips(0) == 1 && failed.reads == 1);
    CHECK(streaming.ResidentMips(1) == 2 && corrupt.reads == 2);
    CHECK(streaming.ResidentMips(2) == 1 && refused.reads == 1);
    // 읽을 수 있는 것은 모두 올라왔다.
    CHECK(streaming.Stats().completeAssets == 3);
}

// 자리가 없으면 올라온 mip이 0이고, 자리가 나는 갱신에 올라온다.
TEST(MeshDistanceFieldStreaming_WaitsForAtlasSpace) {
    SystemAllocator allocator;
    Field large(allocator);
    Field small(allocator);
    REQUIRE(large.BuildDense(50.0, 25, 1));
    REQUIRE(small.BuildDense(50.0, 10, 1));
    MeshDistanceFieldStreaming streaming(allocator);
    streaming.SetAtlasDepthLimit(1);
    REQUIRE(streaming.Track(0, large.Desc(nullptr)));
    REQUIRE(streaming.Track(1, small.Desc(nullptr)));
    streaming.AddObject(0, 1);
    streaming.AddObject(1, 1);
    REQUIRE(streaming.Update());
    streaming.MarkUploaded();
    CHECK(streaming.ResidentMips(0) == 1 && streaming.ResidentMips(1) == 0);
    CHECK(streaming.AssetRows()[DistanceFieldAssetFloat4Count + DistanceFieldAssetMipCells].w ==
          0.0f);
    CHECK(streaming.Stats().completeAssets == 1);
    streaming.RemoveObject(0, 1);
    REQUIRE(streaming.Update());
    CHECK(streaming.ResidentMips(0) == 0 && streaming.ResidentMips(1) == 1);
    CHECK(streaming.AtlasDepth() == 1);
}

// 이미 합친 표면을 바꾸는 mip만 기록한다: 늦게 올라온 가장 거친 mip과, 읽은 고운 mip.
TEST(MeshDistanceFieldStreaming_ResidentLog) {
    SystemAllocator allocator;
    Field field(allocator);
    REQUIRE(field.BuildSphere(50.0, 0.8, 4, 3));
    FieldSource source(allocator, field);
    MeshDistanceFieldStreaming streaming(allocator);
    streaming.SetAtlasDepthLimit(32);
    REQUIRE(streaming.Track(3, field.Desc(&source)));
    const uint32 asset = streaming.AssetOf(3);
    streaming.AddObject(asset, 3);
    REQUIRE(streaming.Update());
    streaming.MarkUploaded();
    // 객체가 생긴 갱신에 올라왔으므로 그 객체는 거리장 없이 합쳐진 적이 없다.
    CHECK(streaming.ResidentMips(asset) == 1 && streaming.ResidentChangeCount() == 0);
    for (uint32 step = 0; step < 3; ++step) {
        source.CompleteAll();
        REQUIRE(streaming.Update());
        streaming.MarkUploaded();
    }

    REQUIRE(streaming.ResidentMips(asset) == 3 && streaming.ResidentChangeCount() == 2);
    for (uint64 number = 0; number < 2; ++number) {
        CHECK(streaming.ResidentChange(number).asset == asset &&
              !streaming.ResidentChange(number).firstMip);
    }

    CHECK(streaming.LastFirstMipChange() == 0);
    // 빠지는 mip은 기록하지 않는다.
    streaming.ChangeObject(asset, 3, 1);
    REQUIRE(streaming.Update());
    CHECK(streaming.ResidentChangeCount() == 2);
}

TEST(MeshDistanceFieldStreaming_ResidentLogReportsLateSurfaces) {
    SystemAllocator allocator;
    Field large(allocator);
    Field small(allocator);
    REQUIRE(large.BuildDense(50.0, 25, 1));
    REQUIRE(small.BuildDense(50.0, 10, 1));
    MeshDistanceFieldStreaming streaming(allocator);
    streaming.SetAtlasDepthLimit(1);
    REQUIRE(streaming.Track(0, large.Desc(nullptr)));
    REQUIRE(streaming.Track(1, small.Desc(nullptr)));
    streaming.AddObject(0, 1);
    streaming.AddObject(1, 1);
    REQUIRE(streaming.Update());
    streaming.MarkUploaded();
    REQUIRE(streaming.ResidentMips(1) == 0 && streaming.ResidentChangeCount() == 0);
    streaming.RemoveObject(0, 1);
    REQUIRE(streaming.Update());
    REQUIRE(streaming.ResidentMips(1) == 1 && streaming.ResidentChangeCount() == 1);
    CHECK(streaming.ResidentChange(0).asset == 1 && streaming.ResidentChange(0).firstMip);
    CHECK(streaming.LastFirstMipChange() == 1);
}

// 갱신 뒤에 같은 프레임의 다른 장면이 객체를 더하면, 그 표면이 다음 갱신에 올라온 것을 알린다.
TEST(MeshDistanceFieldStreaming_ResidentLogReportsLaterScenes) {
    SystemAllocator allocator;
    Field field(allocator);
    REQUIRE(field.BuildDense(50.0, 10, 1));
    MeshDistanceFieldStreaming streaming(allocator);
    streaming.SetAtlasDepthLimit(32);
    REQUIRE(streaming.Track(0, field.Desc(nullptr)));
    REQUIRE(streaming.Update());
    streaming.MarkUploaded();
    streaming.AddObject(0, 1);
    streaming.MarkMissedCoarsest();
    REQUIRE(streaming.Update());
    REQUIRE(streaming.ResidentMips(0) == 1 && streaming.ResidentChangeCount() == 1);
    CHECK(streaming.ResidentChange(0).firstMip);
}

// GPU 자원을 놓으면 처음부터 다시 올린다.
TEST(MeshDistanceFieldStreaming_ResetUploadsAgain) {
    SystemAllocator allocator;
    Field field(allocator);
    REQUIRE(field.BuildSphere(50.0, 0.8, 4, 2));
    FieldSource source(allocator, field);
    MeshDistanceFieldStreaming streaming(allocator);
    streaming.SetAtlasDepthLimit(32);
    REQUIRE(streaming.Track(0, field.Desc(&source)));
    streaming.AddObject(0, 2);
    REQUIRE(streaming.Update());
    streaming.MarkUploaded();
    streaming.Reset();
    CHECK(streaming.ResidentMips(0) == 0 && streaming.UploadBricks().IsEmpty() &&
          source.cancels == 1);
    source.Complete(ErrorCode::Cancelled);
    for (uint32 step = 0; step < 3; ++step) {
        REQUIRE(streaming.Update());
        streaming.MarkUploaded();
        source.CompleteAll();
    }

    CHECK(streaming.ResidentMips(0) == 2 && source.releases == 0);
}

// 어느 할당이 실패해도 상태가 일관되고, 이어지는 갱신이 모든 mip을 올린다.
TEST(MeshDistanceFieldStreaming_RecoversFromAllocationFailure) {
    SystemAllocator system;
    Field field(system);
    REQUIRE(field.BuildSphere(50.0, 0.8, 4, 3));
    bool failed = true;
    for (uint32 attempt = 1; failed && attempt < 256; ++attempt) {
        test::NFailAllocator failing(system);
        FieldSource source(system, field);
        failed = false;
        {
            MeshDistanceFieldStreaming streaming(failing);
            streaming.SetAtlasDepthLimit(32);
            failing.FailOnAttempt(attempt);
            if (auto tracked = streaming.Track(3, field.Desc(&source)); !tracked) {
                REQUIRE(tracked.Error() == ErrorCode::OutOfMemory);
                REQUIRE(streaming.AssetOf(3) == NoDistanceFieldAsset);
                failed = true;
                REQUIRE(streaming.Track(3, field.Desc(&source)));
            }

            const uint32 asset = streaming.AssetOf(3);
            streaming.AddObject(asset, 3);
            for (uint32 step = 0; step < 8; ++step) {
                if (auto updated = streaming.Update(); updated) {
                    streaming.MarkUploaded();
                } else {
                    REQUIRE(updated.Error() == ErrorCode::OutOfMemory);
                    failed = true;
                }

                source.CompleteAll();
            }

            REQUIRE(streaming.ResidentMips(asset) == 3);
            REQUIRE(source.releases == 0);
        }

        REQUIRE(source.releases == 1);
    }

    CHECK(!failed);
}

// 구 거리장의 표본이 해석 거리와 맞는다. 부호화 폭 밖은 그 폭으로 잘린다.
TEST(MeshDistanceFieldSampling_SphereMatchesTheAnalyticDistance) {
    SystemAllocator allocator;
    Field field(allocator);
    constexpr double Radius = 0.7;
    REQUIRE(field.BuildSphere(50.0, Radius, 4, 3));
    const Span<const MeshDistanceFieldMipBytes> mips = field.Views();
    constexpr int32 Steps = 11;
    for (uint32 mip = 0; mip < 3; ++mip) {
        const double band = mips[mip].mip.maxDistance;
        const double voxel = field.VoxelSize(mip);
        // 부호화 한 단계의 반과, 곡면을 선형으로 이은 오차다.
        const double tolerance = band / 255.0 + 0.2 * voxel;
        uint32 closeCount = 0;
        bool inside = true;
        bool clamped = true;
        for (int32 index = 0; index < Steps * Steps * Steps; ++index) {
            const Vec3d position(-1.0 + 2.0 * (index % Steps) / (Steps - 1),
                                 -1.0 + 2.0 * (index / Steps % Steps) / (Steps - 1),
                                 -1.0 + 2.0 * (index / Steps / Steps) / (Steps - 1));
            const double exact = position.Length() - Radius;
            const double value = SampleMeshDistanceField(mips[mip], position);
            clamped = clamped && math::Abs(value) <= band * (1.0 + 1.0e-9);
            // 구의 중심 가까이는 거리의 곡률이 커서 뺀다.
            if (math::Abs(exact) < 0.7 * band && position.Length() > 3.0 * voxel) {
                ++closeCount;
                inside = inside && math::Abs(value - exact) <= tolerance;
            }
        }

        CHECK(inside && clamped && closeCount > 50);
    }
}

// brick 경계의 양쪽 값이 이어지고, 빈 칸은 부호화 폭이다.
TEST(MeshDistanceFieldSampling_BricksJoinWithoutSeams) {
    SystemAllocator allocator;
    Field field(allocator);
    REQUIRE(field.BuildSphere(50.0, 0.4, 6, 1));
    REQUIRE(field.mips[0].brickCount < field.mips[0].CellCount());
    const MeshDistanceFieldMipBytes mip = field.Views()[0];
    const double brick = 1.0 / static_cast<double>(mip.mip.volumeToBrickScale.x);
    const double start = -static_cast<double>(mip.mip.volumeToBrickAdd.x) * brick;
    bool joined = true;
    for (uint32 face = 1; face < 6; ++face) {
        for (uint32 step = 0; step < 40; ++step) {
            const double along = -0.98 + 0.049 * step;
            const double at = start + brick * face;
            const double left =
                SampleMeshDistanceField(mip, Vec3d(at - 1.0e-7, along, along * 0.5));
            const double right =
                SampleMeshDistanceField(mip, Vec3d(at + 1.0e-7, along, along * 0.5));
            joined = joined && math::Abs(left - right) < 1.0e-5;
        }
    }

    CHECK(joined);
    CHECK(SampleMeshDistanceField(mip, Vec3d(-1.0, -1.0, -1.0)) == mip.mip.maxDistance);
}

// 표면에서 멀면 거친 mip에서 멈추고, 가까우면 올라온 것 가운데 가장 고운 mip을 읽는다.
TEST(MeshDistanceFieldSampling_PicksTheFinerMipNearTheSurface) {
    SystemAllocator allocator;
    Field field(allocator);
    REQUIRE(field.BuildSphere(50.0, 0.7, 4, 3));
    const Span<const MeshDistanceFieldMipBytes> mips = field.Views();
    const Vec3d surface(0.7, 0.01, 0.0);
    CHECK(DistanceToMeshSurface(mips, 3, surface) == SampleMeshDistanceField(mips[0], surface));
    CHECK(DistanceToMeshSurface(mips, 2, surface) == SampleMeshDistanceField(mips[1], surface));
    CHECK(DistanceToMeshSurface(mips, 1, surface) == SampleMeshDistanceField(mips[2], surface));

    const Vec3d corner(1.0, 1.0, 1.0);
    REQUIRE(SampleMeshDistanceField(mips[2], corner) > 0.25 * mips[2].mip.maxDistance);
    CHECK(DistanceToMeshSurface(mips, 3, corner) == SampleMeshDistanceField(mips[2], corner));

    // 기울기는 표면에서 바깥을 본다.
    const Vec3d gradient = MeshDistanceFieldGradient(mips[0], Vec3d(0.0, 0.7, 0.0));
    CHECK(gradient.y > 0.0 && math::Abs(gradient.x) < 0.1 * gradient.y &&
          math::Abs(gradient.z) < 0.1 * gradient.y);
}

} // namespace mesh_distance_field_streaming_tests_file
