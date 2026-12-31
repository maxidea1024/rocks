#include "PolyteCullTestScene.h"
#include "PolyteStreamingTestData.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <PolyteData/PolyteTables.h>
#include <RenderBase/LcgFractionStream.h>
#include <Renderer/PolyteCullReference.h>
#include <Renderer/PolytePageStreaming.h>
#include <Shared/PolyteLayout.h>
#include <TestSupport/Test.h>

// 셰이더의 요청으로 page를 올리고 내리는 시험이다(Docs/Design/Polyte 4.2–4.5절).
using namespace rocks;
using namespace rocks::render;
using namespace rocks::polyte_streaming_test;

namespace polyte_page_requests_tests_file {

// 메시 하나와 그 요청 판이다. 판의 값은 page 번호로 적는다.
struct RequestBench {
    RequestBench(uint32 rings, uint32 streamingSlots)
        : mesh(allocator), source(allocator, mesh), streaming(allocator), gpu(allocator),
          values(allocator), words(allocator) {
        BuildSphere(mesh, rings);
        Start(streamingSlots);
    }

    RequestBench(const polyte_test::TestTree& tree, uint32 streamingSlots)
        : mesh(allocator), source(allocator, mesh), streaming(allocator), gpu(allocator),
          values(allocator), words(allocator) {
        mesh.Build(tree, 2);
        Start(streamingSlots);
    }

    void Start(uint32 streamingSlots) {
        streaming.SetCapacity(PlentyOfSlots, streamingSlots);
        ready = streaming.Track(0, mesh.Desc(&source)).IsOk() &&
                values.TryResize(mesh.PageCount()).IsOk() && Step();
        row = streaming.RowOf(0);
    }

    PolyteTablesView Tables() const {
        return PolyteTablesView::Open(mesh.tables.View(), PolyteTableCountsOf(mesh.encoded))
            .Value();
    }

    uint32 RootPages() const noexcept {
        return mesh.encoded.rootPageCount;
    }

    uint32 StreamedPages() const noexcept {
        return mesh.PageCount() - RootPages();
    }

    void Ask(uint32 page, uint32 value = 1) noexcept {
        values[page] = value;
    }

    void AskNothing() noexcept {
        for (uint32& value : values) {
            value = 0;
        }
    }

    void AskAll(uint32 value = 1) noexcept {
        for (uint32& value_ : values) {
            value_ = value;
        }
    }

    // page와 그것이 기대는 page 전부다.
    void AddClosure(uint32 page, Array<uint8>& out) const {
        const PolyteTablesView tables = Tables();
        REQUIRE(out.TryResize(mesh.PageCount()));
        out[page] = 1;
        for (uint32 other = page + 1; other > RootPages(); --other) {
            if (out[other - 1] == 0) {
                continue;
            }

            for (const uint32 needed : tables.Dependencies(tables.Page(other - 1))) {
                CHECK(needed < other - 1);
                out[needed] = 1;
            }
        }
    }

    bool Send() {
        // 다른 메시의 번호가 앞에 있을 수 있다.
        words.Clear();
        if (!words.TryResize(streaming.RequestCount())) {
            return false;
        }

        const uint32 first = streaming.RequestCount() - mesh.PageCount();
        for (uint32 page = 0; page < mesh.PageCount(); ++page) {
            words[first + page] = values[page];
        }

        return streaming.SetRequests(words.View()).IsOk();
    }

    bool Step() {
        if (!streaming.Update()) {
            return false;
        }

        gpu.Upload(streaming);
        return true;
    }

    // 같은 요청을, 앞서 쓰던 page를 내려도 될 만큼 읽을 것이 없을 때까지 되풀이한다.
    bool Settle() {
        uint32 quiet = 0;
        for (uint32 step = 0; step < 128; ++step) {
            if (!Send() || !Step()) {
                return false;
            }

            quiet = source.pending.IsEmpty() ? quiet + 1 : 0;
            if (quiet > PolyteKeepRequests) {
                return true;
            }

            source.CompleteAll();
        }

        return false;
    }

    bool IsResident(uint32 page) const noexcept {
        return streaming.IsRequestResident(streaming.RequestCount() - mesh.PageCount() + page);
    }

    SystemAllocator allocator;
    StreamedMesh mesh;
    PageSource source;
    PolytePageStreaming streaming;
    GpuMirror gpu;
    Array<uint32> values;
    Array<uint32> words;
    uint32 row = 0;
    bool ready = false;
};

uint32 CountMarks(const Array<uint8>& marks) noexcept {
    uint32 count = 0;
    for (const uint8 mark : marks) {
        count += mark;
    }

    return count;
}

// 요청한 page와 그것이 기대는 page만, 기대는 것부터 읽는다.
TEST(PolyteRequests_LoadsOnlyWhatIsAsked) {
    RequestBench bench(200, PlentyOfSlots);
    REQUIRE(bench.ready && bench.StreamedPages() >= 8);
    REQUIRE(bench.Send() && bench.Step());
    CHECK(bench.source.reads == 0 && bench.streaming.Stats().requestedPages == 0);

    const uint32 asked = bench.mesh.PageCount() - 1;
    Array<uint8> closure(bench.allocator);
    bench.AddClosure(asked, closure);
    const uint32 count = CountMarks(closure);
    REQUIRE(count < bench.StreamedPages());
    bench.Ask(asked);
    REQUIRE(bench.Send() && bench.streaming.Stats().requestedPages == count);
    REQUIRE(bench.Step() && bench.source.pending.Size() == count);
    for (usize index = 1; index < bench.source.pending.Size(); ++index) {
        CHECK(bench.source.pending[index - 1]->part < bench.source.pending[index]->part);
    }

    // 읽는 중에 같은 요청이 와도 다시 읽지 않는다.
    REQUIRE(bench.Send() && bench.Step() && bench.source.reads == count);
    bench.source.CompleteAll();
    REQUIRE(bench.Step());
    for (uint32 page = bench.RootPages(); page < bench.mesh.PageCount(); ++page) {
        CHECK(bench.IsResident(page) == (closure[page] != 0));
    }

    CHECK(bench.streaming.Stats().streamingPages == count);
    const uint32 partial = CheckClosed(bench.gpu, bench.row, bench.mesh);
    CHECK(partial < bench.mesh.finestTriangles);

    // 요청이 사라져도 자리가 남으면 둔다.
    bench.AskNothing();
    REQUIRE(bench.Settle() && bench.streaming.Stats().streamingPages == count);
    bench.AskAll();
    REQUIRE(bench.Settle());
    CHECK(CheckClosed(bench.gpu, bench.row, bench.mesh) == bench.mesh.finestTriangles);
    CHECK(bench.streaming.Stats().evictedPages == 0);
    CHECK(bench.source.reads == bench.StreamedPages());
}

// 급한 요청과 그것이 기대는 page를 먼저 읽는다. 자리가 모자라면 급하지 않은 것이 빠진다.
TEST(PolyteRequests_ReadsTheUrgentPagesFirst) {
    RequestBench bench(200, PlentyOfSlots);
    REQUIRE(bench.ready);
    const uint32 urgent = bench.mesh.PageCount() - 1;
    Array<uint8> closure(bench.allocator);
    bench.AddClosure(urgent, closure);
    const uint32 count = CountMarks(closure);
    bench.AskAll();
    bench.Ask(urgent, 7);
    REQUIRE(bench.Send() && bench.Step() && bench.source.pending.Size() == bench.StreamedPages());
    for (uint32 index = 0; index < bench.source.pending.Size(); ++index) {
        CHECK((closure[bench.source.pending[index]->part] != 0) == (index < count));
    }

    bench.source.CompleteAll();
    RequestBench small(200, count);
    REQUIRE(small.ready);
    small.AskAll();
    small.Ask(urgent, 7);
    REQUIRE(small.Settle() && small.source.reads == count);
    for (uint32 page = small.RootPages(); page < small.mesh.PageCount(); ++page) {
        CHECK(small.IsResident(page) == (closure[page] != 0));
    }

    CHECK(small.streaming.Stats().evictedPages == 0);
}

// 화면이 바뀌면 쓰지 않는 page를 내리고 그 자리에 새 page를 올린다. 내린 뒤에도 빈틈이 없다.
TEST(PolyteRequests_EvictsTheUnusedPages) {
    RequestBench bench(200, PlentyOfSlots);
    REQUIRE(bench.ready);
    const uint32 first = bench.mesh.PageCount() - 1;
    Array<uint8> firstClosure(bench.allocator);
    bench.AddClosure(first, firstClosure);
    uint32 second = first;
    while (second > bench.RootPages() && firstClosure[second] != 0) {
        --second;
    }

    REQUIRE(firstClosure[second] == 0);
    Array<uint8> secondClosure(bench.allocator);
    bench.AddClosure(second, secondClosure);
    const uint32 slots = math::Max(CountMarks(firstClosure), CountMarks(secondClosure));
    bench.streaming.SetCapacity(PlentyOfSlots, slots);
    uint64 revision = 0;
    for (uint32 turn = 0; turn < 4; ++turn) {
        const bool useFirst = turn % 2 == 0;
        const Array<uint8>& wanted = useFirst ? firstClosure : secondClosure;
        bench.AskNothing();
        bench.Ask(useFirst ? first : second);
        REQUIRE(bench.Settle());
        for (uint32 page = bench.RootPages(); page < bench.mesh.PageCount(); ++page) {
            CHECK(wanted[page] == 0 || bench.IsResident(page));
        }

        const PolyteStreamingStats stats = bench.streaming.Stats();
        CHECK(stats.streamingPages <= slots && (stats.evictedPages != 0) == (turn != 0));
        CHECK(bench.streaming.RevisionOf(bench.row) > revision);
        revision = bench.streaming.RevisionOf(bench.row);
        (void)CheckClosed(bench.gpu, bench.row, bench.mesh);
    }
}

// 요청이 한 판 걸러 와도(몇 프레임에 한 번 그리는 view) 쓰는 page를 번갈아 내리지 않는다. 합쳐서
// 자리보다 많으면 화질이 내려간다.
TEST(PolyteRequests_KeepsPagesOfViewsThatSkipFrames) {
    RequestBench bench(200, PlentyOfSlots);
    REQUIRE(bench.ready);
    const uint32 first = bench.mesh.PageCount() - 1;
    Array<uint8> closure(bench.allocator);
    bench.AddClosure(first, closure);
    const uint32 kept = CountMarks(closure);
    bench.Ask(first);
    REQUIRE(bench.Settle() && bench.streaming.Stats().streamingPages == kept);
    bench.streaming.SetCapacity(PlentyOfSlots, kept);
    const uint32 reads = bench.source.reads;
    const uint64 revision = bench.streaming.RevisionOf(bench.row);
    for (uint32 turn = 0; turn < PolyteKeepRequests * 4; ++turn) {
        bench.AskNothing();
        if (turn % 2 == 0) {
            bench.AskAll();
        } else {
            bench.Ask(first);
        }

        REQUIRE(bench.Send() && bench.Step());
        CHECK(bench.streaming.Stats().usedPages == bench.StreamedPages());
    }

    CHECK(bench.source.reads == reads && bench.streaming.Stats().evictedPages == 0);
    CHECK(bench.streaming.RevisionOf(bench.row) == revision && bench.streaming.Quality() < 1.0f);
    // 요청이 끊기면 정한 판만큼 뒤에 쓰지 않는 것이 된다.
    bench.AskNothing();
    for (uint32 turn = 1; turn < PolyteKeepRequests; ++turn) {
        REQUIRE(bench.Send() && bench.Step());
    }

    CHECK(bench.streaming.Stats().usedPages != 0);
    REQUIRE(bench.Send() && bench.streaming.Stats().usedPages == 0);
}

// 아무 요청이나 이어져도 빈틈이 없고, 지금 요청한 page는 내리지 않는다. 읽기는 일부만 끝난다.
TEST(PolyteRequests_StaysWatertightUnderRandomRequests) {
    RequestBench bench(200, PlentyOfSlots);
    REQUIRE(bench.ready);
    const uint32 last = bench.mesh.PageCount() - 1;
    Array<uint8> closure(bench.allocator);
    bench.AddClosure(last, closure);
    const uint32 slots = math::Max(CountMarks(closure), bench.StreamedPages() / 2);
    bench.streaming.SetCapacity(PlentyOfSlots, slots);
    LcgFractionStream random(31);
    const auto pick = [&](uint32 count) {
        const float place = random.NextFraction() * static_cast<float>(count);
        return math::Min(static_cast<uint32>(place), count - 1);
    };
    // 화면이 얼마 동안 보는 page들이다. 쓰는 것으로 보는 판 수보다 오래 머문다.
    uint32 focus[3] = {};
    for (uint32 step = 0; step < 240; ++step) {
        if (step % (PolyteKeepRequests * 2) == 0) {
            for (uint32& page : focus) {
                page = bench.RootPages() + pick(bench.StreamedPages());
            }
        }

        bench.AskNothing();
        closure.Clear();
        for (uint32 count = pick(3) + 1; count > 0; --count) {
            const uint32 page = focus[pick(3)];
            bench.Ask(page, 1 + pick(5));
            bench.AddClosure(page, closure);
        }

        Array<uint8> kept(bench.allocator);
        REQUIRE(kept.TryResize(bench.mesh.PageCount()));
        for (uint32 page = bench.RootPages(); page <= last; ++page) {
            kept[page] = closure[page] != 0 && bench.IsResident(page) ? 1 : 0;
        }

        REQUIRE(bench.Send() && bench.Step());
        for (uint32 page = bench.RootPages(); page <= last; ++page) {
            CHECK(kept[page] == 0 || bench.IsResident(page));
        }

        const PolyteStreamingStats stats = bench.streaming.Stats();
        CHECK(stats.streamingPages + stats.pendingReads <= slots);
        for (uint32 count = pick(4); count > 0 && !bench.source.pending.IsEmpty(); --count) {
            const uint32 index = pick(static_cast<uint32>(bench.source.pending.Size()));
            bench.source.Complete(index);
        }

        if (step % 12 == 11) {
            (void)CheckClosed(bench.gpu, bench.row, bench.mesh);
        }
    }

    CHECK(bench.streaming.Stats().evictedPages != 0 && bench.streaming.Stats().failedPages == 0);
    bench.AskNothing();
    bench.Ask(last);
    closure.Clear();
    bench.AddClosure(last, closure);
    REQUIRE(bench.Settle());
    for (uint32 page = bench.RootPages(); page <= last; ++page) {
        CHECK(closure[page] == 0 || bench.IsResident(page));
    }

    (void)CheckClosed(bench.gpu, bench.row, bench.mesh);
}

// 조립 메시의 page를 내리면 그 묶음의 문도 닫혀, 붙임 대신 거친 cluster가 그려진다.
TEST(PolyteRequests_EvictingClosesTheAttachments) {
    SystemAllocator allocator;
    polyte_test::TestTree tree(allocator);
    tree.Fill(40, polyte_test::PlacementShape::Any);
    polyte_test::TestMesh large(allocator);
    polyte_test::MakeSphere(large, 90, 180);
    tree.parts[0] = polyte_test::PartInputOf(large);
    RequestBench bench(tree, PlentyOfSlots);
    REQUIRE(bench.ready);
    const uint32 coarse = CheckCovered(bench.gpu, bench.row, bench.mesh);
    bench.AskAll();
    REQUIRE(bench.Settle() && bench.streaming.Stats().streamingPages == bench.StreamedPages());
    const uint32 finest = CheckCovered(bench.gpu, bench.row, bench.mesh);
    CHECK(finest > coarse);

    // 자리를 하나씩 줄이며 아무 page나 요청한다.
    LcgFractionStream random(63);
    for (uint32 slots = bench.StreamedPages(); slots-- > 0;) {
        bench.streaming.SetCapacity(PlentyOfSlots, slots);
        bench.AskNothing();
        const float place = random.NextFraction() * static_cast<float>(bench.StreamedPages() - 1);
        bench.Ask(bench.RootPages() + static_cast<uint32>(place));
        REQUIRE(bench.Settle());
        CHECK(bench.streaming.Stats().streamingPages <= slots);
        (void)CheckCovered(bench.gpu, bench.row, bench.mesh);
    }

    CHECK(bench.streaming.Stats().evictedPages != 0);
    CHECK(CheckCovered(bench.gpu, bench.row, bench.mesh) == coarse);

    // 다시 올리면 처음처럼 열린다.
    bench.streaming.SetCapacity(PlentyOfSlots, PlentyOfSlots);
    bench.AskAll();
    REQUIRE(bench.Settle());
    CHECK(CheckCovered(bench.gpu, bench.row, bench.mesh) == finest);
}

// 설정이 자리를 줄이면 쓰는 page까지 내리고, 다시 읽으려고 되풀이하지 않는다.
TEST(PolyteRequests_ShrinkingThePoolDropsPages) {
    RequestBench bench(200, PlentyOfSlots);
    REQUIRE(bench.ready);
    bench.AskAll();
    REQUIRE(bench.Settle() && bench.streaming.Stats().streamingPages == bench.StreamedPages());
    bench.streaming.SetCapacity(PlentyOfSlots, 2);
    // 내리기만 하면 이미 그린 그림이 낡지 않는다.
    const uint64 revision = bench.streaming.RevisionOf(bench.row);
    REQUIRE(bench.Step());
    CHECK(bench.streaming.Stats().streamingPages == 2);
    CHECK(bench.streaming.RevisionOf(bench.row) == revision);
    CHECK(CheckClosed(bench.gpu, bench.row, bench.mesh) < bench.mesh.finestTriangles);
    const uint32 reads = bench.source.reads;
    REQUIRE(bench.Settle() && bench.source.reads == reads);
    bench.streaming.SetCapacity(PlentyOfSlots, 0);
    REQUIRE(bench.Settle() && bench.streaming.Stats().streamingPages == 0);
    (void)CheckClosed(bench.gpu, bench.row, bench.mesh);
}

// 장치의 상한까지 찼으면 새 메시의 루트 page가 스트리밍 page의 자리를 가져간다.
TEST(PolyteRequests_RootPagesTakeTheStreamingSpace) {
    SystemAllocator allocator;
    StreamedMesh mesh(allocator);
    BuildSphere(mesh, 140, 3);
    REQUIRE(mesh.encoded.rootPageCount == 3);
    PageSource sourceA(allocator, mesh);
    PageSource sourceB(allocator, mesh);
    PolytePageStreaming streaming(allocator);
    const uint32 streamed = mesh.PageCount() - 3;
    REQUIRE(streamed >= 2);
    streaming.SetCapacity(1 + streamed, 1 + streamed);
    REQUIRE(streaming.Track(0, mesh.Desc(&sourceA)));
    GpuMirror gpu(allocator);
    REQUIRE(streaming.Update());
    gpu.Upload(streaming);
    Array<uint32> words(allocator);
    REQUIRE(words.TryResize(mesh.PageCount()));
    for (uint32& word : words) {
        word = 1;
    }

    REQUIRE(streaming.SetRequests(words.View()) && streaming.Update());
    gpu.Upload(streaming);
    sourceA.CompleteAll();
    REQUIRE(streaming.Update());
    gpu.Upload(streaming);
    CHECK(streaming.Stats().streamingPages == streamed && streaming.SlotCount() == streamed + 1);

    // 쓰는 page는 내리지 않으므로 화면이 쓰지 않게 된 뒤에 올라간다.
    REQUIRE(streaming.Track(1, mesh.Desc(&sourceB)));
    REQUIRE(streaming.Update());
    gpu.Upload(streaming);
    CHECK(!streaming.IsReady(streaming.RowOf(1)) && streaming.Stats().evictedPages == 0);
    for (uint32 turn = 0; turn < PolyteKeepRequests; ++turn) {
        CHECK(!streaming.IsReady(streaming.RowOf(1)));
        REQUIRE(streaming.SetRequests(Span<const uint32>()) && streaming.Update());
        gpu.Upload(streaming);
    }

    CHECK(streaming.IsReady(streaming.RowOf(1)) && streaming.Stats().evictedPages == 1);
    CHECK(CheckClosed(gpu, streaming.RowOf(0), mesh) < mesh.finestTriangles);
    (void)CheckClosed(gpu, streaming.RowOf(1), mesh);
}

// 읽지 못한 page는 잡아 둔 자리를 돌려준다. 거기에 기대는 page도 포기한다.
TEST(PolyteRequests_FailedReadsReturnTheSpace) {
    RequestBench bench(140, PlentyOfSlots);
    REQUIRE(bench.ready);
    bench.Ask(bench.RootPages());
    REQUIRE(bench.Send() && bench.Step() && bench.source.pending.Size() == 1);
    for (uint32 attempt = 0; attempt < PolyteReadAttempts; ++attempt) {
        REQUIRE(bench.source.pending.Size() == 1);
        bench.source.Complete(0, ErrorCode::IoError);
        REQUIRE(bench.Step());
    }

    CHECK(bench.source.pending.IsEmpty() && bench.streaming.Stats().failedPages == 1);
    CHECK(bench.streaming.Stats().streamingPages == 0 && bench.streaming.SlotCount() == 1);
    bench.AskAll();
    REQUIRE(bench.Settle());
    const PolyteStreamingStats stats = bench.streaming.Stats();
    CHECK(stats.failedPages + stats.streamingPages == bench.StreamedPages());
    // 포기한 page는 자리를 바라지 않는다.
    CHECK(stats.requestedPages == stats.streamingPages && stats.usedPages == stats.streamingPages);
    CHECK(CheckClosed(bench.gpu, bench.row, bench.mesh) < bench.mesh.finestTriangles);
}

// 계층의 잎 칸은 메시마다 겹치지 않는 요청 번호를 갖는다. 루트 page만 쓰는 칸은 요청하지 않는다.
TEST(PolyteRequests_NumbersFollowTheMesh) {
    using namespace polyte_layout;
    SystemAllocator allocator;
    StreamedMesh mesh(allocator);
    BuildSphere(mesh, 140);
    PageSource sourceA(allocator, mesh);
    PageSource sourceB(allocator, mesh);
    PolytePageStreaming streaming(allocator);
    streaming.SetCapacity(PlentyOfSlots, PlentyOfSlots);
    REQUIRE(streaming.Track(0, mesh.Desc(&sourceA)) && streaming.Track(1, mesh.Desc(&sourceB)));
    CHECK(streaming.RequestCount() == mesh.PageCount() * 2);
    GpuMirror gpu(allocator);
    REQUIRE(streaming.Update());
    gpu.Upload(streaming);
    const auto tables =
        PolyteTablesView::Open(mesh.tables.View(), PolyteTableCountsOf(mesh.encoded));
    REQUIRE(tables);
    const Span<const uint32> source = tables.Value().HierarchyWords();
    uint32 requesting = 0;
    for (uint32 index = 0; index < 2; ++index) {
        const uint32 firstNode = gpu.rows[streaming.RowOf(index)].x;
        const uint32 firstRequest = index * mesh.PageCount();
        for (uint32 slot = 0; slot < source.Size() / PolyteNodeWords * PolyteNodeChildren; ++slot) {
            const uint32 word = slot / PolyteNodeChildren * PolyteNodeWords + PolyteNodeChildInfo +
                                slot % PolyteNodeChildren * PolyteNodeChildInfoWords;
            if ((source[word + 1] & PolyteNodeInterior) != 0) {
                continue;
            }

            const uint32 first = source[word] & PolyteNodePageMask;
            const uint32 count = source[word] >> PolyteNodePageCountShift;
            const bool streamed = first + count > mesh.encoded.rootPageCount;
            const uint32 expected =
                streamed ? (firstRequest + first) | (count << PolyteNodeRequestCountShift) : 0u;
            CHECK(gpu.hierarchy[usize{firstNode} * PolyteNodeWords + word] == expected);
            requesting += streamed ? 1 : 0;
        }
    }

    CHECK(requesting != 0);
    Array<uint32> words(allocator);
    REQUIRE(words.TryResize(streaming.RequestCount()));
    words[mesh.PageCount() * 2 - 1] = PolyteRequestPrimary | 1u;
    REQUIRE(streaming.SetRequests(words.View()) && streaming.Update());
    gpu.Upload(streaming);
    CHECK(sourceA.reads == 0 && sourceB.reads != 0);
    CHECK(streaming.Stats().requestedPages == sourceB.reads);

    // 놓은 메시의 번호는 다시 쓴다.
    PageSource sourceC(allocator, mesh);
    streaming.Untrack(0);
    REQUIRE(streaming.Track(5, mesh.Desc(&sourceC)));
    CHECK(streaming.RequestCount() == mesh.PageCount() * 2);
    sourceB.CompleteAll();
}

// 요청이 자리를 오래 넘으면 화질을 낮춘다. 모두 올리는 설정은 화질을 건드리지 않는다.
TEST(PolyteRequests_LowersTheQualityWhenThePoolIsSmall) {
    RequestBench bench(140, 2);
    REQUIRE(bench.ready && bench.StreamedPages() > 2);
    bench.AskAll();
    REQUIRE(bench.Send() && bench.streaming.Quality() == 1.0f);
    REQUIRE(bench.Send() && bench.Send());
    CHECK(bench.streaming.Quality() < 1.0f);
    bench.streaming.SetLoadAll(true);
    CHECK(bench.streaming.Quality() == 1.0f);
    REQUIRE(bench.Send() && bench.Send() && bench.Send());
    CHECK(bench.streaming.Quality() == 1.0f);
}
} // namespace polyte_page_requests_tests_file
