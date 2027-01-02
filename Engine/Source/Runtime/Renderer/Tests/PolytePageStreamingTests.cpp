#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/LcgFractionStream.h>
#include <Renderer/PolytePageAllocator.h>
#include <Renderer/PolytePageStreaming.h>
#include <Renderer/RenderMeshPolyteData.h>
#include <Renderer/RendererPolyte.h>
#include <TestSupport/Test.h>

#include "PolyteStreamingTestData.h"

// Polyte page 자리와 스트리밍 상태의 시험이다(Docs/Design/Polyte 4장과 7.2절).
using namespace rocks;
using namespace rocks::render;
using namespace rocks::polyte_streaming_test;

TEST(PolytePageAllocator_SharesSlotsBetweenRoots) {
    SystemAllocator allocator;
    PolytePageAllocator pages(allocator);
    CHECK(pages.AllocateRoot().Error() == ErrorCode::CapacityExceeded);
    pages.SetCapacity(4, 2);
    CHECK(pages.FreeStreamingPages() == 2 && pages.StreamingRoom() == 2);
    REQUIRE(pages.AllocateRoot().Value() == 0);
    REQUIRE(pages.AllocateStreaming().Value() == 4);
    REQUIRE(pages.AllocateRoot().Value() == 1);
    REQUIRE(pages.AllocateRoot().Value() == 2);
    REQUIRE(pages.AllocateRoot().Value() == 3);
    REQUIRE(pages.AllocateRoot().Value() == 8);
    CHECK(pages.SlotCount() == 3 && pages.RootPages() == 5 && pages.StreamingPages() == 1);
    CHECK(pages.FreeStreamingPages() == 1);
    REQUIRE(pages.AllocateStreaming().Value() == 12);
    CHECK(pages.AllocateStreaming().Error() == ErrorCode::CapacityExceeded);

    // 루트 칸에 난 자리는 루트가 먼저 채운다.
    pages.Free(2);
    REQUIRE(pages.AllocateRoot().Value() == 2);
    REQUIRE(pages.AllocateRoot().Value() == 9);

    // 앞의 빈 칸부터 쓰고 끝의 빈 칸은 줄인다.
    pages.Free(4);
    REQUIRE(pages.AllocateStreaming().Value() == 4);
    pages.Free(12);
    CHECK(pages.SlotCount() == 3);
    pages.Free(8);
    pages.Free(9);
    CHECK(pages.SlotCount() == 2 && pages.FreeStreamingPages() == 1);
    for (uint32 unit = 0; unit <= 4; ++unit) {
        pages.Free(unit);
    }

    CHECK(pages.SlotCount() == 0 && pages.RootPages() == 0 && pages.StreamingPages() == 0);
    REQUIRE(pages.AllocateRoot().Value() == 0);
}

TEST(PolytePageAllocator_StaysConsistentUnderRandomUse) {
    SystemAllocator allocator;
    PolytePageAllocator pages(allocator);
    pages.SetCapacity(24, 16);
    struct Place {
        uint32 unit = 0;
        uint32 count = 0;
    };

    Array<Place> places(allocator);
    LcgFractionStream random(77);
    for (uint32 step = 0; step < 4000; ++step) {
        const float pick = random.NextFraction();
        if (pick < 0.45f && !places.IsEmpty()) {
            const usize index =
                static_cast<usize>(random.NextFraction() * static_cast<float>(places.Size() - 1));
            pages.Free(places[index].unit);
            REQUIRE(places.TryRemoveAtSwap(index));
            continue;
        }

        const bool root = pick < 0.75f;
        auto unit = root ? pages.AllocateRoot() : pages.AllocateStreaming();
        if (!unit) {
            CHECK(unit.Error() == ErrorCode::CapacityExceeded);
            continue;
        }

        const Place added{unit.Value(), root ? 1u : 4u};
        CHECK(root || added.unit % 4 == 0);
        CHECK(added.unit + added.count <= pages.SlotCount() * 4 && pages.SlotCount() <= 24);
        for (const Place& other : places) {
            CHECK(added.unit + added.count <= other.unit || other.unit + other.count <= added.unit);
        }

        REQUIRE(places.TryPushBack(added));
    }

    CHECK(pages.StreamingPages() <= 16);
}

TEST(PolyteStreaming_InstallsTheRootPagesTogether) {
    SystemAllocator allocator;
    StreamedMesh mesh(allocator);
    BuildSphere(mesh, 120, 3);
    REQUIRE(mesh.encoded.rootPageCount == 3);
    PageSource source(allocator, mesh);
    REQUIRE(ValidateRenderMeshPolyte(mesh.Desc(&source), mesh.sections));

    PolytePageStreaming streaming(allocator);
    streaming.SetLoadAll(true);
    mesh.fallbackError = 0.375f;
    REQUIRE(streaming.Track(7, mesh.Desc(&source)));
    CHECK(streaming.Track(7, mesh.Desc(&source)).Error() == ErrorCode::AlreadyExists);
    const uint32 row = streaming.RowOf(7);
    REQUIRE(row != NoPolyteMesh);
    CHECK(streaming.RowOf(6) == NoPolyteMesh && streaming.RowOf(900) == NoPolyteMesh);
    CHECK(streaming.WaitingRootMeshes() == 1);

    // 루트 page 둘만 들어갈 자리면 하나도 올리지 않는다.
    streaming.SetCapacity(0, 0);
    GpuMirror gpu(allocator);
    REQUIRE(streaming.Update());
    CHECK(!streaming.IsReady(row) && streaming.Uploads().IsEmpty());
    CHECK(streaming.Stats().rootPages == 0 && source.reads == 0);
    // 자리가 없는 메시는 기다리는 것으로 세지 않는다.
    CHECK(streaming.WaitingRootMeshes() == 0);
    gpu.Upload(streaming);
    CHECK(gpu.rows[row].y == 0);

    streaming.SetCapacity(PlentyOfSlots, 0);
    REQUIRE(streaming.Update());
    CHECK(streaming.IsReady(row) && streaming.Uploads().Size() == 3);
    CHECK(streaming.SlotCount() == 1);
    CHECK(streaming.MaxHierarchyDepth() == mesh.encoded.hierarchyDepth);
    gpu.Upload(streaming);
    CHECK(gpu.rows[row].y == mesh.encoded.hierarchyDepth);
    CHECK(platform::BitCast<float>(gpu.rows[row].z) == 0.375f);
    const uint32 coarse = CheckClosed(gpu, row, mesh);
    CHECK(coarse < mesh.finestTriangles / 4);

    // 스트리밍 자리가 없으면 읽지 않는다.
    CHECK(source.reads == 0 && streaming.Stats().pendingReads == 0);
    streaming.Untrack(7);
    CHECK(source.releases == 1 && streaming.SlotCount() == 0 && !streaming.HasMeshes());
}

TEST(PolyteStreaming_StaysWatertightWhileLoading) {
    SystemAllocator allocator;
    StreamedMesh mesh(allocator);
    BuildSphere(mesh, 140);
    const uint32 streamed = mesh.PageCount() - mesh.encoded.rootPageCount;
    REQUIRE(streamed >= 5);
    PageSource source(allocator, mesh);
    PolytePageStreaming streaming(allocator);
    streaming.SetLoadAll(true);
    streaming.SetCapacity(PlentyOfSlots, PlentyOfSlots);
    REQUIRE(streaming.Track(0, mesh.Desc(&source)));
    const uint32 row = streaming.RowOf(0);
    GpuMirror gpu(allocator);
    REQUIRE(streaming.Update());
    CHECK(source.pending.Size() == streamed);
    gpu.Upload(streaming);

    // 뒤에서부터 끝내도 종속 page가 올라온 뒤에만 들어간다.
    LcgFractionStream random(5);
    uint32 finest = CheckClosed(gpu, row, mesh);
    while (!source.pending.IsEmpty()) {
        source.Complete(static_cast<usize>(random.NextFraction() *
                                           static_cast<float>(source.pending.Size() - 1)));
        REQUIRE(streaming.Update());
        gpu.Upload(streaming);
        const uint32 now = CheckClosed(gpu, row, mesh);
        CHECK(now >= finest);
        finest = now;
    }

    CHECK(finest == mesh.finestTriangles);
    const PolyteStreamingStats stats = streaming.Stats();
    CHECK(stats.streamingPages == streamed && stats.pendingReads == 0 && stats.failedPages == 0);
    CHECK(stats.meshes == 1 && stats.readyMeshes == 1);

    // 다 올라온 뒤에는 바뀌는 것이 없다.
    REQUIRE(streaming.Update());
    CHECK(streaming.Uploads().IsEmpty() && streaming.DirtyHierarchy().IsEmpty() &&
          streaming.DirtyLeaves().IsEmpty() && streaming.DirtyMeshRows().IsEmpty());
    CHECK(source.reads == streamed);
}

// page 하나만 늦게 와도 두 단계가 겹쳐 그려지지 않는다. 한 묶음이 두 page에 걸쳐 있을 때 뒤
// page만 없으면, 그 묶음 위의 거친 cluster와 아래의 자세한 cluster가 함께 그려지기 쉽다.
TEST(PolyteStreaming_StaysClosedWithoutAnyOnePage) {
    SystemAllocator allocator;
    StreamedMesh mesh(allocator);
    // 걸친 묶음 아래에, 부모가 앞 page에만 있는 묶음이 생기는 크기다.
    BuildSphere(mesh, 230);
    const auto openEdges = [&](const GpuMirror& gpu, uint32 row, usize& triangles) {
        MirrorCut cut(allocator);
        SelectMirrorCut(gpu, row, 0.0f, mesh.sections, cut);
        triangles = cut.corners.Size() / 3;
        return CountOpenEdges(cut.corners);
    };
    for (uint32 late = mesh.encoded.rootPageCount; late < mesh.PageCount(); ++late) {
        PageSource source(allocator, mesh);
        PolytePageStreaming streaming(allocator);
        streaming.SetLoadAll(true);
        streaming.SetCapacity(PlentyOfSlots, PlentyOfSlots);
        REQUIRE(streaming.Track(0, mesh.Desc(&source)));
        GpuMirror gpu(allocator);
        REQUIRE(streaming.Update());
        for (usize index = source.pending.Size(); index != 0; --index) {
            if (source.pending[index - 1]->part != late) {
                source.Complete(index - 1);
            }
        }

        // 갱신마다 올릴 수 있는 page가 하나는 올라오므로, page 수만큼이면 더 올릴 것이 없다.
        REQUIRE(source.pending.Size() == 1);
        for (uint32 round = 0; round < mesh.PageCount(); ++round) {
            REQUIRE(streaming.Update());
            gpu.Upload(streaming);
        }

        usize triangles = 0;
        CHECK(openEdges(gpu, streaming.RowOf(0), triangles) == 0);
        CHECK(triangles < mesh.finestTriangles);

        source.Complete(0);
        for (uint32 round = 0; round < mesh.PageCount(); ++round) {
            REQUIRE(streaming.Update());
            gpu.Upload(streaming);
        }

        CHECK(openEdges(gpu, streaming.RowOf(0), triangles) == 0);
        CHECK(triangles == mesh.finestTriangles);
    }
}

// 묶음의 page가 다 올라온 갱신에서 문이 열리고, 같은 갱신에서 그 위의 거친 cluster가 물러난다.
TEST(PolyteStreaming_OpensTheAttachmentsTogether) {
    SystemAllocator allocator;
    polyte_test::TestTree tree(allocator);
    tree.Fill(40, polyte_test::PlacementShape::Any);
    polyte_test::TestMesh large(allocator);
    polyte_test::MakeSphere(large, 90, 180);
    tree.parts[0] = polyte_test::PartInputOf(large);
    StreamedMesh mesh(allocator);
    mesh.Build(tree, 2);
    const uint32 streamed = mesh.PageCount() - mesh.encoded.rootPageCount;
    REQUIRE(streamed >= 4 && mesh.encoded.attachments.Size() == 80);
    uint32 lateGates = 0;
    for (const PolyteGroupRecord& group : mesh.encoded.groups) {
        const uint32 last = mesh.encoded.parts[group.firstPart].page + group.partCount - 1;
        lateGates += group.gateSlot != PolyteNoGate && last >= mesh.encoded.rootPageCount ? 1 : 0;
    }

    REQUIRE(lateGates != 0);
    // 다른 메시 뒤에 놓아 노드 번호가 0에서 시작하지 않게 한다.
    StreamedMesh other(allocator);
    BuildSphere(other, 40);
    PageSource otherSource(allocator, other);
    PageSource source(allocator, mesh);
    REQUIRE(ValidateRenderMeshPolyte(mesh.Desc(&source), mesh.sections));
    PolytePageStreaming streaming(allocator);
    streaming.SetLoadAll(true);
    streaming.SetCapacity(PlentyOfSlots, PlentyOfSlots);
    REQUIRE(streaming.Track(5, other.Desc(&otherSource)));
    REQUIRE(streaming.Track(0, mesh.Desc(&source)));
    const uint32 row = streaming.RowOf(0);
    GpuMirror gpu(allocator);
    REQUIRE(streaming.Update());
    CHECK(streaming.MaxHierarchyDepth() == mesh.encoded.hierarchyDepth);
    gpu.Upload(streaming);
    const uint32 coarse = CheckCovered(gpu, row, mesh);
    LcgFractionStream random(15);
    while (!source.pending.IsEmpty()) {
        source.Complete(static_cast<usize>(random.NextFraction() *
                                           static_cast<float>(source.pending.Size() - 1)));
        REQUIRE(streaming.Update());
        gpu.Upload(streaming);
        (void)CheckCovered(gpu, row, mesh);
    }

    otherSource.CompleteAll();
    for (uint32 round = 0; round < mesh.PageCount(); ++round) {
        REQUIRE(streaming.Update());
        gpu.Upload(streaming);
    }

    MirrorCut finest(allocator);
    SelectMirrorCut(gpu, row, 0.0f, mesh, finest);
    CHECK(CheckCovered(gpu, row, mesh) == finest.corners.Size() / 3);
    CHECK(finest.corners.Size() / 3 > usize{coarse} * 2);
    CHECK(streaming.Stats().streamingPages ==
          streamed + other.PageCount() - other.encoded.rootPageCount);

    // 장치를 잃으면 문도 처음부터 다시 연다.
    streaming.Reset();
    GpuMirror fresh(allocator);
    REQUIRE(streaming.Update());
    fresh.Upload(streaming, true);
    CHECK(CheckCovered(fresh, row, mesh) == coarse);
    source.CompleteAll();
    otherSource.CompleteAll();
}

// page 하나가 끝까지 오지 않아도 붙임과 거친 단계가 겹치거나 둘 다 빠지지 않는다.
TEST(PolyteStreaming_CoversAssembliesWithoutAnyOnePage) {
    SystemAllocator allocator;
    polyte_test::TestTree tree(allocator);
    tree.Fill(30, polyte_test::PlacementShape::Any, 21);
    polyte_test::TestMesh large(allocator);
    polyte_test::MakeSphere(large, 90, 180);
    tree.parts[0] = polyte_test::PartInputOf(large);
    StreamedMesh mesh(allocator);
    mesh.Build(tree, 2);
    REQUIRE(mesh.PageCount() > mesh.encoded.rootPageCount + 2);
    for (uint32 late = mesh.encoded.rootPageCount; late < mesh.PageCount(); ++late) {
        PageSource source(allocator, mesh);
        PolytePageStreaming streaming(allocator);
        streaming.SetLoadAll(true);
        streaming.SetCapacity(PlentyOfSlots, PlentyOfSlots);
        REQUIRE(streaming.Track(0, mesh.Desc(&source)));
        GpuMirror gpu(allocator);
        REQUIRE(streaming.Update());
        gpu.Upload(streaming);
        for (usize index = source.pending.Size(); index != 0; --index) {
            if (source.pending[index - 1]->part != late) {
                source.Complete(index - 1);
            }
        }

        REQUIRE(source.pending.Size() == 1);
        for (uint32 round = 0; round < mesh.PageCount(); ++round) {
            REQUIRE(streaming.Update());
            gpu.Upload(streaming);
        }

        (void)CheckCovered(gpu, streaming.RowOf(0), mesh);
        source.CompleteAll();
    }
}

TEST(PolyteStreaming_RetriesAndGivesUp) {
    SystemAllocator allocator;
    StreamedMesh mesh(allocator);
    BuildSphere(mesh, 140);
    PageSource source(allocator, mesh);
    PolytePageStreaming streaming(allocator);
    streaming.SetLoadAll(true);
    streaming.SetCapacity(PlentyOfSlots, PlentyOfSlots);
    REQUIRE(streaming.Track(0, mesh.Desc(&source)));
    GpuMirror gpu(allocator);
    REQUIRE(streaming.Update());
    gpu.Upload(streaming);
    const uint32 streamed = static_cast<uint32>(source.pending.Size());
    const uint32 first = source.pending[0]->part;

    // 두 번 실패한 page는 세 번째에 올라온다.
    source.Complete(0, ErrorCode::IoError);
    REQUIRE(streaming.Update());
    REQUIRE(source.pending.Size() == streamed && source.pending.Last()->part == first);
    source.Complete(streamed - 1, ErrorCode::None, true);
    REQUIRE(streaming.Update());
    REQUIRE(source.pending.Size() == streamed && source.pending.Last()->part == first);
    source.Complete(streamed - 1);
    REQUIRE(streaming.Update());
    CHECK(streaming.Stats().failedPages == 0 && streaming.Stats().streamingPages == 1);
    gpu.Upload(streaming);

    // 세 번 실패하면 그 page와 거기에 기대는 page를 포기하지만 빈틈은 없다.
    const uint32 lost = source.pending[0]->part;
    for (uint32 attempt = 0; attempt < PolyteReadAttempts; ++attempt) {
        for (usize index = 0; index < source.pending.Size(); ++index) {
            if (source.pending[index]->part == lost) {
                source.Complete(index, ErrorCode::IoError);
                break;
            }
        }

        REQUIRE(streaming.Update());
    }

    CHECK(streaming.Stats().failedPages == 1);
    source.CompleteAll();
    REQUIRE(streaming.Update());
    gpu.Upload(streaming);
    REQUIRE(streaming.Update());
    const PolyteStreamingStats stats = streaming.Stats();
    CHECK(stats.pendingReads == 0 && stats.failedPages >= 1);
    CHECK(stats.failedPages + stats.streamingPages == streamed);
    CHECK(CheckClosed(gpu, streaming.RowOf(0), mesh) < mesh.finestTriangles);
    CHECK(source.reads == streamed + 2 + PolyteReadAttempts - 1);
}

TEST(PolyteStreaming_FailsWhenTheSourceRefuses) {
    SystemAllocator allocator;
    StreamedMesh mesh(allocator);
    BuildSphere(mesh, 100);
    PageSource source(allocator, mesh);
    source.failStart = ErrorCode::ShuttingDown;
    PolytePageStreaming streaming(allocator);
    streaming.SetLoadAll(true);
    streaming.SetCapacity(PlentyOfSlots, PlentyOfSlots);
    REQUIRE(streaming.Track(0, mesh.Desc(&source)));
    GpuMirror gpu(allocator);
    REQUIRE(streaming.Update());
    gpu.Upload(streaming);
    CHECK(streaming.Stats().failedPages == mesh.PageCount() - mesh.encoded.rootPageCount);
    CHECK(streaming.Stats().pendingReads == 0);
    CHECK(CheckClosed(gpu, streaming.RowOf(0), mesh) < mesh.finestTriangles);
}

TEST(PolyteStreaming_ReusesTheSpaceOfRemovedMeshes) {
    SystemAllocator allocator;
    StreamedMesh first(allocator);
    BuildSphere(first, 140);
    StreamedMesh second(allocator);
    polyte_test::TestMesh torus(allocator);
    polyte_test::MakeTorus(torus, 90, 120);
    second.Build(torus, 1);
    PageSource sourceA(allocator, first);
    PageSource sourceB(allocator, second);
    PageSource sourceC(allocator, first);

    PolytePageStreaming streaming(allocator);
    streaming.SetLoadAll(true);
    streaming.SetCapacity(PlentyOfSlots, PlentyOfSlots);
    REQUIRE(streaming.Track(3, first.Desc(&sourceA)));
    REQUIRE(streaming.Track(4, second.Desc(&sourceB)));
    GpuMirror gpu(allocator);
    REQUIRE(streaming.Update());
    gpu.Upload(streaming);
    sourceA.Complete(0);
    sourceB.CompleteAll();
    REQUIRE(streaming.Update());
    gpu.Upload(streaming);
    CHECK(CheckClosed(gpu, streaming.RowOf(4), second) == second.finestTriangles);

    // 읽는 중에 놓으면 소스는 읽기가 끝난 뒤에 놓인다.
    const uint32 oldRow = streaming.RowOf(3);
    const uint32 slots = streaming.SlotCount();
    streaming.Untrack(3);
    streaming.Untrack(3);
    CHECK(streaming.RowOf(3) == NoPolyteMesh);
    CHECK(sourceA.releases == 0 && sourceA.cancels == sourceA.pending.Size());
    REQUIRE(streaming.Track(3, first.Desc(&sourceC)));
    CHECK(streaming.RowOf(3) != oldRow);
    REQUIRE(streaming.Update());
    gpu.Upload(streaming);
    CHECK(CheckClosed(gpu, streaming.RowOf(3), first) < first.finestTriangles);
    CHECK(CheckClosed(gpu, streaming.RowOf(4), second) == second.finestTriangles);
    while (!sourceA.pending.IsEmpty()) {
        sourceA.Complete(0,
                         sourceA.pending.Size() % 2 == 0 ? ErrorCode::Cancelled : ErrorCode::None);
    }

    streaming.CollectReleased();
    CHECK(sourceA.releases == 1);
    sourceC.CompleteAll();
    REQUIRE(streaming.Update());
    gpu.Upload(streaming);
    CHECK(CheckClosed(gpu, streaming.RowOf(3), first) == first.finestTriangles);
    CHECK(CheckClosed(gpu, streaming.RowOf(4), second) == second.finestTriangles);
    CHECK(streaming.SlotCount() >= slots);
    CHECK(streaming.Stats().meshes == 2);
    streaming.Untrack(3);
    streaming.Untrack(4);
    CHECK(sourceB.releases == 1 && sourceC.releases == 1 && streaming.SlotCount() == 0);
}

TEST(PolyteStreaming_LoadsAgainAfterReset) {
    SystemAllocator allocator;
    StreamedMesh mesh(allocator);
    BuildSphere(mesh, 140);
    PageSource source(allocator, mesh);
    PolytePageStreaming streaming(allocator);
    streaming.SetLoadAll(true);
    streaming.SetCapacity(PlentyOfSlots, PlentyOfSlots);
    REQUIRE(streaming.Track(0, mesh.Desc(&source)));
    const uint32 row = streaming.RowOf(0);
    CHECK(streaming.RevisionOf(row) == 0);
    uint64 revision = 0;
    {
        GpuMirror gpu(allocator);
        REQUIRE(streaming.Update());
        gpu.Upload(streaming);
        revision = streaming.RevisionOf(row);
        CHECK(revision != 0);
        source.Complete(0);
        REQUIRE(streaming.Update());
        gpu.Upload(streaming);
        CHECK(streaming.RevisionOf(row) > revision);
        revision = streaming.RevisionOf(row);
    }

    // 장치를 잃었다. 옛 읽기는 버리고 새 버퍼에 처음부터 올린다.
    streaming.Reset();
    CHECK(!streaming.IsReady(row) && streaming.SlotCount() == 0);
    CHECK(streaming.RevisionOf(row) == 0);
    CHECK(source.cancels == source.pending.Size());
    const usize old = source.pending.Size();
    GpuMirror gpu(allocator);
    REQUIRE(streaming.Update());
    CHECK(streaming.IsReady(row));
    CHECK(streaming.RevisionOf(row) > revision);
    gpu.Upload(streaming, true);
    CHECK(CheckClosed(gpu, row, mesh) < mesh.finestTriangles);
    for (usize index = 0; index < old; ++index) {
        source.Complete(0);
    }

    REQUIRE(streaming.Update());
    CHECK(streaming.Uploads().IsEmpty());
    source.CompleteAll();
    REQUIRE(streaming.Update());
    gpu.Upload(streaming);
    CHECK(CheckClosed(gpu, row, mesh) == mesh.finestTriangles);
    CHECK(source.releases == 0);
}

TEST(PolyteStreaming_StopsAtThePoolSize) {
    SystemAllocator allocator;
    StreamedMesh mesh(allocator);
    BuildSphere(mesh, 140);
    PageSource source(allocator, mesh);
    PolytePageStreaming streaming(allocator);
    streaming.SetLoadAll(true);
    streaming.SetCapacity(PlentyOfSlots, 3);
    REQUIRE(streaming.Track(0, mesh.Desc(&source)));
    const uint32 row = streaming.RowOf(0);
    GpuMirror gpu(allocator);
    for (uint32 step = 0; step < 4; ++step) {
        REQUIRE(streaming.Update());
        gpu.Upload(streaming);
        source.CompleteAll();
    }

    CHECK(source.reads == 3 && streaming.Stats().streamingPages == 3);
    const uint32 limited = CheckClosed(gpu, row, mesh);
    CHECK(limited < mesh.finestTriangles);

    // 자리가 늘면 이어서 읽는다.
    streaming.SetCapacity(PlentyOfSlots, PlentyOfSlots);
    REQUIRE(streaming.Update());
    source.CompleteAll();
    REQUIRE(streaming.Update());
    gpu.Upload(streaming);
    CHECK(CheckClosed(gpu, row, mesh) == mesh.finestTriangles);
}

TEST(PolyteStreaming_WaitsForTheLastUpload) {
    SystemAllocator allocator;
    StreamedMesh mesh(allocator);
    BuildSphere(mesh, 100);
    PageSource source(allocator, mesh);
    PolytePageStreaming streaming(allocator);
    streaming.SetLoadAll(true);
    streaming.SetCapacity(PlentyOfSlots, PlentyOfSlots);
    REQUIRE(streaming.Track(0, mesh.Desc(&source)));
    GpuMirror gpu(allocator);
    REQUIRE(streaming.Update());
    const usize uploads = streaming.Uploads().Size();
    source.CompleteAll();

    // 올리지 못한 갱신 뒤에는 새로 넣지 않고 바뀐 구간을 그대로 둔다.
    REQUIRE(streaming.Update());
    CHECK(streaming.Uploads().Size() == uploads && !streaming.DirtyHierarchy().IsEmpty());
    gpu.Upload(streaming);
    REQUIRE(streaming.Update());
    CHECK(streaming.Uploads().Size() == mesh.PageCount() - mesh.encoded.rootPageCount);
    gpu.Upload(streaming);
    CHECK(CheckClosed(gpu, streaming.RowOf(0), mesh) == mesh.finestTriangles);
}

TEST(PolyteStreaming_RejectsBrokenDescriptions) {
    SystemAllocator allocator;
    StreamedMesh mesh(allocator);
    BuildSphere(mesh, 60);
    REQUIRE(mesh.PageCount() > mesh.encoded.rootPageCount);
    PageSource source(allocator, mesh);
    const RenderMeshPolyteDesc good = mesh.Desc(&source);
    REQUIRE(ValidateRenderMeshPolyte(good, mesh.sections));
    CHECK(!ValidateRenderMeshPolyte(good, mesh.sections + 1));
    const auto rejected = [&](auto change) {
        RenderMeshPolyteDesc desc = good;
        change(desc);
        auto checked = ValidateRenderMeshPolyte(desc, mesh.sections);
        return !checked && checked.Error() == ErrorCode::InvalidArgument;
    };
    CHECK(rejected([](RenderMeshPolyteDesc& desc) { desc.source = nullptr; }));
    CHECK(rejected([](RenderMeshPolyteDesc& desc) { desc.normalBits = 0; }));
    CHECK(rejected([](RenderMeshPolyteDesc& desc) { desc.fallbackError = -0.5f; }));
    CHECK(rejected([](RenderMeshPolyteDesc& desc) {
        desc.fallbackError = platform::PlatformMath::QuietNaN<float>();
    }));
    CHECK(rejected([](RenderMeshPolyteDesc& desc) { desc.positionPrecision = 60; }));
    CHECK(rejected([](RenderMeshPolyteDesc& desc) { desc.counts.rootPages = 0; }));
    CHECK(rejected([](RenderMeshPolyteDesc& desc) { ++desc.counts.parts; }));
    CHECK(rejected([](RenderMeshPolyteDesc& desc) {
        desc.rootPages = desc.rootPages.Left(desc.rootPages.Size() - 4);
    }));
    CHECK(rejected([](RenderMeshPolyteDesc& desc) {
        desc.pageBytes = desc.pageBytes.Left(desc.pageBytes.Size() - 1);
    }));
    // UV 밀도는 없거나, 섹션마다 넷이고 음수가 아닌 유한한 값이다.
    static constexpr float Densities[] = {1.0f, 0.0f, 2.0f, 3.0f, 4.0f, 0.0f, 0.0f, 5.0f};
    static constexpr float Negative[] = {1.0f, 0.0f, 2.0f, 3.0f, 4.0f, 0.0f, 0.0f, -5.0f};
    static const float NotFinite[] = {
        1.0f, 0.0f, 2.0f, 3.0f, 4.0f, platform::PlatformMath::Infinity<float>(), 0.0f, 5.0f};
    REQUIRE(mesh.sections == 2);
    CHECK(!rejected(
        [](RenderMeshPolyteDesc& desc) { desc.uvDensities = Span<const float>(Densities, 8); }));
    CHECK(rejected(
        [](RenderMeshPolyteDesc& desc) { desc.uvDensities = Span<const float>(Densities, 4); }));
    CHECK(rejected(
        [](RenderMeshPolyteDesc& desc) { desc.uvDensities = Span<const float>(Negative, 8); }));
    CHECK(rejected(
        [](RenderMeshPolyteDesc& desc) { desc.uvDensities = Span<const float>(NotFinite, 8); }));

    // 표의 내용은 Track이 본다. 거절하면 소스를 받지 않는다.
    PolytePageStreaming streaming(allocator);
    streaming.SetLoadAll(true);
    mesh.tables[0] += 1;
    CHECK(streaming.Track(0, mesh.Desc(&source)).Error() == ErrorCode::CorruptData);
    mesh.tables[0] -= 1;
    const uint32 kept = mesh.pageBytes[0];
    mesh.pageBytes[0] = 32;
    CHECK(streaming.Track(0, mesh.Desc(&source)).Error() == ErrorCode::CorruptData);
    mesh.pageBytes[0] = kept;
    CHECK(source.releases == 0 && !streaming.HasMeshes());
    REQUIRE(streaming.Track(0, mesh.Desc(&source)));
}

TEST(PolyteStreaming_DestructorWaitsForReads) {
    SystemAllocator allocator;
    StreamedMesh mesh(allocator);
    BuildSphere(mesh, 100);

    // Cancel 안에서 바로 끝내는 소스다.
    struct CancelledSource final : RenderStreamSource {
        Result<void> Read(RenderStreamRead&, RenderStreamPriority) noexcept override {
            ++reads;
            return Result<void>::Success();
        }

        void Cancel(RenderStreamRead& read) noexcept override {
            ++cancels;
            read.complete(read, ErrorCode::Cancelled);
        }

        void OnRendererReleased() noexcept override {
            ++releases;
        }

        uint32 reads = 0;
        uint32 cancels = 0;
        uint32 releases = 0;
    } source;

    {
        PolytePageStreaming streaming(allocator);
        streaming.SetLoadAll(true);
        streaming.SetCapacity(PlentyOfSlots, PlentyOfSlots);
        REQUIRE(streaming.Track(0, mesh.Desc(&source)));
        REQUIRE(streaming.Update());
        CHECK(source.reads != 0 && source.releases == 0);
    }

    CHECK(source.cancels == source.reads && source.releases == 1);
}

// 장치와 설정이 허락하고 메시가 있을 때만 켜고, 한 프레임에 한 번만 갱신한다.
TEST(RendererPolyte_ActiveOnlyWhileUsable) {
    SystemAllocator allocator;
    StreamedMesh mesh(allocator);
    BuildSphere(mesh, 48);
    REQUIRE(mesh.PageCount() > 1);
    PageSource source(allocator, mesh);
    RendererPolyte polyte(allocator);
    PolyteSettings settings;
    settings.loadAllPages = true;
    polyte.SetSettings(settings);
    REQUIRE(polyte.TrackMesh(0, mesh.Desc(&source)));
    const PolytePageStreaming& streaming = polyte.Streaming();
    REQUIRE(polyte.Update(1));
    CHECK(!polyte.IsActive() && streaming.Uploads().IsEmpty());

    PolyteCaps caps;
    caps.supported = true;
    caps.maxBufferBytes = 512ull * 1024ull * 1024ull;
    polyte.SetCaps(caps);
    CHECK(polyte.PageSlotLimit() == 4096);
    REQUIRE(polyte.Update(2));
    CHECK(polyte.IsActive() && !streaming.Uploads().IsEmpty() && !streaming.HasUploadedPages());
    CHECK(streaming.IsReady(polyte.RowOf(0)));
    polyte.Streaming().MarkUploaded();
    CHECK(streaming.HasUploadedPages());
    source.CompleteAll();
    REQUIRE(polyte.Update(2));
    CHECK(streaming.Uploads().IsEmpty());
    REQUIRE(polyte.Update(3));
    CHECK(!streaming.Uploads().IsEmpty() && streaming.Stats().streamingPages != 0);

    // 끄면 올라온 것을 모두 지우고, 켜면 처음부터 올린다.
    settings.enabled = false;
    polyte.SetSettings(settings);
    REQUIRE(polyte.Update(4));
    CHECK(!polyte.IsActive() && !streaming.HasUploadedPages());
    CHECK(streaming.Stats().rootPages == 0 && streaming.Stats().streamingPages == 0);
    source.CompleteAll();
    settings.enabled = true;
    polyte.SetSettings(settings);
    REQUIRE(polyte.Update(5));
    CHECK(polyte.IsActive() && streaming.Stats().rootPages != 0);

    // Deferred 셰이더가 없는 프로젝트는 장치가 할 수 있어도 올리지 않는다.
    caps.deferredShaders = false;
    polyte.SetCaps(caps);
    REQUIRE(polyte.Update(5));
    CHECK(!polyte.IsActive() && streaming.Stats().rootPages == 0);
    caps.deferredShaders = true;
    polyte.SetCaps(caps);
    REQUIRE(polyte.Update(5));
    CHECK(polyte.IsActive());

    polyte.UntrackMesh(0);
    REQUIRE(polyte.Update(6));
    CHECK(!polyte.IsActive());
    source.CompleteAll();
    REQUIRE(polyte.Update(7));
    CHECK(source.releases == 1);

    // 버퍼는 4 GiB보다 작아야 한다.
    caps.maxBufferBytes = ~uint64{0};
    polyte.SetCaps(caps);
    CHECK(polyte.PageSlotLimit() == 32767);
}
