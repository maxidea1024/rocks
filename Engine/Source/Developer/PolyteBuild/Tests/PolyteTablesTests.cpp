#include <Base/InitializerList.h>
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

    bool Make(Allocator& allocator, const PolyteDagInput& input) noexcept {
        PolyteDag dag(allocator);
        if (!BuildPolyteDag(input, dag) || !EncodePolyteDag(dag, {}, encoded) ||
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
        REQUIRE(made.Make(allocator, mesh.Input()));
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
    REQUIRE(made.Make(allocator, mesh.Input()));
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

// 적힌 종속은 모두 필요한 것이다. 하나라도 다른 page로 바꾸면 부모의 묶음이 덜 올라온 채 그려질 수
// 있으므로 거부한다.
TEST(PolyteTables_RejectsMissingDependencies) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    MakeSphere(mesh, 200, 400);
    TableCase made(allocator);
    REQUIRE(made.Make(allocator, mesh.Input()));
    const TableStarts starts(made.counts);
    REQUIRE(made.counts.dependencies > 10);
    for (uint32 index = 0; index < made.counts.dependencies; ++index) {
        const usize word = starts.dependencies + index;
        const uint32 before = made.words[word];
        for (const uint32 other : {before - 1, before + 1}) {
            made.words[word] = other;
            CHECK(!PolyteTablesView::Open(made.words.View(), made.counts));
        }

        made.words[word] = before;
    }

    CHECK(PolyteTablesView::Open(made.words.View(), made.counts));
}

// 노드 칸의 본 목록은 배열 안에 있고 오름차순이며 메시의 본만 적는다.
TEST(PolyteTables_RejectsBrokenBoneLists) {
    using namespace polyte_layout;
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    MakeSphere(mesh, 60, 120);
    TestSkin skin(allocator);
    skin.Fill(mesh, 2, 12);
    TableCase made(allocator);
    REQUIRE(made.Make(allocator, skin.InputOf(mesh)));
    CHECK(made.counts.bones == 12);
    REQUIRE(made.counts.nodeBoneWords != 0);
    REQUIRE(PolyteTablesView::Open(made.words.View(), made.counts));

    const TableStarts starts(made.counts);
    const usize info = starts.nodes + PolyteNodeChildInfo + 2;
    const uint32 list = made.words[info];
    const uint32 count = list >> PolyteNodeBoneCountShift;
    REQUIRE(count >= 2);
    const usize bones = starts.nodes + usize{made.counts.nodes} * PolyteNodeWords +
                        (list & PolyteNodeBonePlaceMask);
    const uint32 pair = made.words[bones];

    struct Change {
        usize word;
        uint32 value;
    };
    const uint32 place = list & PolyteNodeBonePlaceMask;
    const Change changes[] = {
        // 열여섯보다 많다. 배열을 벗어난다. 목록이 없는데 자리가 있다.
        {info, place | ((PolyteLayoutMaxBones + 1) << PolyteNodeBoneCountShift)},
        {info, made.counts.nodeBoneWords | (count << PolyteNodeBoneCountShift)},
        {info, place + 1},
        // 차례가 뒤바뀌었다. 같은 본이 두 번이다. 없는 본이다.
        {bones, (pair << PolyteBoneListShift) | (pair >> PolyteBoneListShift)},
        {bones, (pair & PolyteBoneListMask) * ((1u << PolyteBoneListShift) + 1u)},
        {bones, (pair & PolyteBoneListMask) | (made.counts.bones << PolyteBoneListShift)},
        // 쓰지 않는 word다.
        {info + 1, 1},
    };
    for (const Change& change : changes) {
        const uint32 before = made.words[change.word];
        REQUIRE(before != change.value);
        made.words[change.word] = change.value;
        CHECK(!PolyteTablesView::Open(made.words.View(), made.counts));
        made.words[change.word] = before;
    }

    PolyteTableCounts counts = made.counts;
    counts.bones = 1;
    CHECK(!PolyteTablesView::Open(made.words.View(), counts));
    counts.bones = 0;
    CHECK(!PolyteTablesView::Open(made.words.View(), counts));
    CHECK(PolyteTablesView::Open(made.words.View(), made.counts));
}

// 아무 word나 망가져도 열기가 거부하거나, 열린 표의 읽기가 범위를 벗어나지 않는다.
TEST(PolyteTables_SurvivesCorruptWords) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    MakeSphere(mesh, 60, 120);
    TestSkin skin(allocator);
    skin.Fill(mesh, 4, 30);
    TableCase made(allocator);
    REQUIRE(made.Make(allocator, skin.InputOf(mesh)));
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
            for (usize slot = 0;
                 slot < usize{made.counts.nodes} * polyte_layout::PolyteNodeChildren; ++slot) {
                const uint32 list =
                    tables.HierarchyWords()[slot / polyte_layout::PolyteNodeChildren *
                                                polyte_layout::PolyteNodeWords +
                                            polyte_layout::PolyteNodeChildInfo +
                                            slot % polyte_layout::PolyteNodeChildren *
                                                polyte_layout::PolyteNodeChildInfoWords +
                                            2];
                const uint32 count = list >> polyte_layout::PolyteNodeBoneCountShift;
                REQUIRE((list & polyte_layout::PolyteNodeBonePlaceMask) + (count + 1) / 2 <=
                        tables.NodeBoneWords().Size());
            }
        }

        made.words[word] = before;
    }
}

} // namespace polyte_tables_tests_file
