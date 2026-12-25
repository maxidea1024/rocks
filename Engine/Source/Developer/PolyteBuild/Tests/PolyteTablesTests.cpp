#include <Core/Memory/SystemAllocator.h>
#include <PolyteData/PolyteTables.h>
#include <PolyteBuild/PolyteEncode.h>
#include <RenderBase/LcgFractionStream.h>
#include <TestSupport/Test.h>

#include "../../../../Shaders/Shared/PolyteLayout.h"
#include "PolyteTestMeshes.h"

// 인코더가 적은 표를 런타임이 읽는 시험이다(Docs/Design/Polyte 3.3–3.4절).
using namespace rocks;
using namespace rocks::polyte_test;

namespace polyte_tables_tests_file {
namespace {

struct TableCase {
    explicit TableCase(Allocator& allocator) noexcept : encoded(allocator), words(allocator) {
    }

    bool Make(Allocator& allocator, const TestMesh& mesh) noexcept {
        PolyteDag dag(allocator);
        if (!BuildPolyteDag(mesh.Input(), dag) || !EncodePolyteDag(dag, {}, encoded) ||
            !AppendPolyteTables(encoded, words)) {
            return false;
        }

        counts = PolyteTableCountsOf(encoded);
        return true;
    }

    PolyteEncodedMesh encoded;
    PolyteTableCounts counts;
    Array<uint32> words;
};

// 표에서 종류마다 처음 word다.
struct TableStarts {
    explicit TableStarts(const PolyteTableCounts& counts) noexcept
        : parts(usize{counts.pages} * PolytePageRecordWords),
          groups(parts + usize{counts.parts} * PolytePartRecordWords),
          dependencies(groups + usize{counts.groups} * PolyteGroupRecordWords),
          parents(dependencies + counts.dependencies), nodes(parents + counts.parents) {
    }

    usize parts;
    usize groups;
    usize dependencies;
    usize parents;
    usize nodes;
};

} // namespace

TEST(PolyteTables_ReadsTheEncoderResult) {
    SystemAllocator allocator;
    for (uint32 kind = 0; kind < 3; ++kind) {
        TestMesh mesh(allocator);
        if (kind == 0) {
            MakeSphere(mesh, 120, 240);
        } else if (kind == 1) {
            MakeSphere(mesh, 8, 12);
        } else {
            MakeTerrain(mesh, 160, 10000.0f, 400.0f);
        }

        TableCase made(allocator);
        REQUIRE(made.Make(allocator, mesh));
        CHECK(made.words.Size() == made.counts.Words());
        auto opened = PolyteTablesView::Open(made.words.View(), made.counts);
        REQUIRE(opened);
        const PolyteTablesView& tables = opened.Value();
        for (uint32 page = 0; page < made.counts.pages; ++page) {
            const PolytePageRecord record = tables.Page(page);
            const PolyteEncodedPage& source = made.encoded.pages[page];
            CHECK(record.clusterCount == source.clusterCount &&
                  record.firstPart == source.firstPart && record.partCount == source.partCount);
            const Span<const uint32> dependencies = tables.Dependencies(record);
            REQUIRE(dependencies.Size() == source.dependencyCount);
            for (usize index = 0; index < dependencies.Size(); ++index) {
                CHECK(dependencies[index] ==
                      made.encoded.pageDependencies[source.firstDependency + index]);
            }
        }

        for (uint32 part = 0; part < made.counts.parts; ++part) {
            const PolytePartRecord record = tables.Part(part);
            const PolytePartRecord& source = made.encoded.parts[part];
            CHECK(record.group == source.group && record.page == source.page &&
                  record.firstCluster == source.firstCluster &&
                  record.clusterCount == source.clusterCount &&
                  record.hierarchySlot == source.hierarchySlot);
        }

        for (uint32 group = 0; group < made.counts.groups; ++group) {
            const PolyteGroupRecord record = tables.Group(group);
            const Span<const uint32> parents = tables.Parents(record);
            CHECK(record.partCount == made.encoded.groups[group].partCount);
            REQUIRE(parents.Size() == made.encoded.groups[group].parentCount);
            for (const uint32 place : parents) {
                const uint32 page = place >> PolytePlacePageShift;
                REQUIRE(page < made.counts.pages);
                CHECK((place & PolytePlaceClusterMask) < tables.Page(page).clusterCount);
            }
        }

        CHECK(tables.HierarchyWords().Size() == made.encoded.hierarchyWords.Size());
        CHECK(tables.HierarchyDepth() == made.encoded.hierarchyDepth);
    }
}

TEST(PolyteTables_RejectsBrokenTables) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    MakeSphere(mesh, 120, 240);
    TableCase made(allocator);
    REQUIRE(made.Make(allocator, mesh));
    const TableStarts starts(made.counts);
    const uint32 streaming = made.counts.rootPages;
    REQUIRE(streaming < made.counts.pages && made.counts.dependencies != 0);

    // 크기가 다르다.
    CHECK(!PolyteTablesView::Open(made.words.View().Left(made.words.Size() - 1), made.counts));
    PolyteTableCounts counts = made.counts;
    ++counts.nodes;
    CHECK(!PolyteTablesView::Open(made.words.View(), counts));
    counts = made.counts;
    counts.rootPages = counts.pages + 1;
    CHECK(!PolyteTablesView::Open(made.words.View(), counts));
    CHECK(!PolyteTablesView::Open({}, PolyteTableCounts{}));

    struct Change {
        usize word;
        uint32 value;
    };
    const Change changes[] = {
        // page의 조각 구간이 이어지지 않는다.
        {1, 1},
        // 조각이 다른 묶음, page, 구간을 가리킨다.
        {starts.parts, made.counts.groups},
        {starts.parts + 1, made.counts.pages},
        {starts.parts + 2, 1},
        {starts.parts + 4, made.counts.nodes * 4},
        // 묶음의 조각과 부모 구간이다.
        {starts.groups, made.counts.parts},
        {starts.groups + 3, made.counts.parents + 1},
        // 종속 page는 루트가 아니고 자기보다 앞이어야 한다.
        {starts.dependencies, 0},
        {starts.dependencies, made.counts.pages - 1},
        {starts.parents, made.counts.pages << PolytePlacePageShift},
        // 뿌리 노드의 첫 칸: 자식 번호, page 범위, 종류다.
        {starts.nodes + polyte_layout::PolyteNodeBoxExtent + 3, made.counts.nodes},
        {starts.nodes + polyte_layout::PolyteNodeChildInfo, 1},
        {starts.nodes + polyte_layout::PolyteNodeChildInfo + 1, 0},
    };
    for (const Change& change : changes) {
        const uint32 before = made.words[change.word];
        made.words[change.word] = change.value;
        const bool broken = !PolyteTablesView::Open(made.words.View(), made.counts);
        CHECK(broken || before == change.value);
        made.words[change.word] = before;
    }

    CHECK(PolyteTablesView::Open(made.words.View(), made.counts));
}

// 아무 word나 망가져도 열기가 거부하거나, 열린 표의 읽기가 범위를 벗어나지 않는다.
TEST(PolyteTables_SurvivesCorruptWords) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    MakeSphere(mesh, 60, 120);
    TableCase made(allocator);
    REQUIRE(made.Make(allocator, mesh));
    render::LcgFractionStream random(7);
    for (uint32 round = 0; round < 4000; ++round) {
        const auto word =
            static_cast<usize>(random.NextFraction() * static_cast<float>(made.words.Size() - 1));
        const uint32 before = made.words[word];
        const auto bit = static_cast<uint32>(random.NextFraction() * 31.0f);
        made.words[word] = round % 2 == 0 ? before ^ (1u << bit) : ~before;
        auto opened = PolyteTablesView::Open(made.words.View(), made.counts);
        if (opened) {
            const PolyteTablesView& tables = opened.Value();
            uint64 sum = 0;
            for (uint32 page = 0; page < made.counts.pages; ++page) {
                for (const uint32 other : tables.Dependencies(tables.Page(page))) {
                    sum += tables.Page(other).clusterCount;
                }
            }

            for (uint32 part = 0; part < made.counts.parts; ++part) {
                const PolytePartRecord record = tables.Part(part);
                sum += tables.Page(record.page).clusterCount;
                for (const uint32 place : tables.Parents(tables.Group(record.group))) {
                    sum += tables.Page(place >> PolytePlacePageShift).clusterCount;
                }
            }

            CHECK(sum != 0);
        }

        made.words[word] = before;
    }
}

} // namespace polyte_tables_tests_file
