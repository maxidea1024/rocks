#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <PolyteData/PolyteTables.h>
#include <PolyteBuild/PolyteEncode.h>
#include <RenderBase/LcgFractionStream.h>
#include <TestSupport/Test.h>

#include "../../../../Shaders/Shared/PolyteLayout.h"
#include "PolyteAssemblyTestData.h"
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
        return BuildPolyteDag(input, dag) && Encode(dag);
    }

    bool Make(Allocator& allocator, const PolyteAssemblyInput& input) noexcept {
        PolyteDag dag(allocator);
        return BuildPolyteAssembly(input, dag) && Encode(dag);
    }

    bool Encode(const PolyteDag& dag) noexcept {
        if (!EncodePolyteDag(dag, {}, encoded) || !AppendPolyteTables(encoded, words)) {
            return false;
        }

        counts = PolyteTableCountsOf(encoded);
        return true;
    }

    bool Opens() const noexcept {
        return PolyteTablesView::Open(words.View(), counts).IsOk();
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
          parents(dependencies + counts.dependencies), nodes(parents + counts.parents),
          nodeBones(nodes + usize{counts.nodes} * PolyteHierarchyNodeWords),
          subtrees(nodeBones + counts.nodeBoneWords),
          attachments(subtrees + usize{counts.subtrees} * PolyteSubtreeRecordWords) {
    }

    usize parts;
    usize groups;
    usize dependencies;
    usize parents;
    usize nodes;
    usize nodeBones;
    usize subtrees;
    usize attachments;

    // 노드 칸(노드 × 4 + 칸)의 정보와 가리키는 번호의 word다.
    usize InfoOf(uint32 slot) const noexcept {
        return nodes + usize{slot / 4} * PolyteHierarchyNodeWords +
               polyte_layout::PolyteNodeChildInfo +
               usize{slot % 4} * polyte_layout::PolyteNodeChildInfoWords;
    }

    usize ReferenceOf(uint32 slot) const noexcept {
        return nodes + usize{slot / 4} * PolyteHierarchyNodeWords +
               polyte_layout::PolyteNodeBoxExtent + usize{slot % 4} * 4 + 3;
    }
};

struct WordChange {
    usize word;
    uint32 value;
};

// 하나씩 바꿔 보며 모두 거부하는지 본다. 끝나면 처음 그대로다.
void CheckRejects(TableCase& made, Span<const WordChange> changes) {
    REQUIRE(made.Opens());
    for (const WordChange& change : changes) {
        REQUIRE(change.word < made.words.Size());
        const uint32 before = made.words[change.word];
        CHECK(before != change.value);
        made.words[change.word] = change.value;
        CHECK(!made.Opens());
        made.words[change.word] = before;
    }

    CHECK(made.Opens());
}

uint32 FloatWord(float value) noexcept {
    return platform::BitCast<uint32>(value);
}

// 한 줄로 이어진 노드만 있는 표다: 메시의 노드 mesh개 끝에 잎과 (gate가 0이 아니면) 문이 있고, 문
// 아래 노드 gate개 끝에 붙임이, 부품의 노드 part개 끝에 잎이 있다.
struct ChainTable {
    ChainTable(Allocator& allocator, uint32 mesh, uint32 gate, uint32 part) : words(allocator) {
        using namespace polyte_layout;
        const bool assembly = gate != 0;
        counts.pages = 1;
        counts.rootPages = 1;
        counts.parts = assembly ? 2 : 1;
        counts.groups = counts.parts;
        counts.nodes = mesh + gate + part;
        counts.subtrees = assembly ? 1 : 0;
        counts.attachments = counts.subtrees;
        CHECK(words.TryResize(static_cast<usize>(counts.Words())));
        const TableStarts starts(counts);
        const auto put = [&](usize at, uint32 value) noexcept { words[at] = value; };
        // page 하나에 cluster 하나인 조각이 그 수만큼 있다. 부품의 묶음이 먼저다.
        put(0, counts.parts);
        put(2, counts.parts);
        const auto leaf = [&](uint32 number, uint32 node) noexcept {
            const usize record = starts.parts + usize{number} * PolytePartRecordWords;
            put(record, number);
            put(record + 2, number);
            put(record + 3, 1);
            put(record + 4, node * 4);
            const usize group = starts.groups + usize{number} * PolyteGroupRecordWords;
            put(group, number);
            put(group + 1, 1);
            put(group + 4, PolyteNoGate);
            put(group + 5, PolyteNoGate);
            put(starts.InfoOf(node * 4), 1u << PolyteNodePageCountShift);
            put(starts.InfoOf(node * 4) + 1, PolyteNodeLeaf | 1u);
            put(starts.ReferenceOf(node * 4), PolyteNodeNotLoaded);
        };
        const auto chain = [&](uint32 first, uint32 count) noexcept {
            for (uint32 node = first; node + 1 < first + count; ++node) {
                put(starts.InfoOf(node * 4) + 1, PolyteNodeInterior);
                put(starts.ReferenceOf(node * 4), node + 1);
            }
        };
        chain(0, mesh);
        leaf(counts.parts - 1, mesh - 1);
        if (!assembly) {
            return;
        }

        chain(mesh, gate);
        chain(mesh + gate, part);
        leaf(0, mesh + gate + part - 1);
        const uint32 gateSlot = (mesh - 1) * 4 + 1;
        put(starts.groups + PolyteGroupRecordWords + 4, gateSlot);
        put(starts.groups + PolyteGroupRecordWords + 5, mesh);
        put(starts.InfoOf(gateSlot), 1u << PolyteNodePageCountShift);
        put(starts.InfoOf(gateSlot) + 1, PolyteNodeInterior | PolyteNodeGate);
        put(starts.ReferenceOf(gateSlot), PolyteNodeNotLoaded);
        const uint32 attached = (mesh + gate - 1) * 4;
        put(starts.InfoOf(attached) + 1, PolyteNodeInterior);
        put(starts.InfoOf(attached) + 3, 1);
        put(starts.ReferenceOf(attached), mesh + gate);
        put(starts.subtrees, mesh + gate);
        put(starts.subtrees + 1, part);
        WritePolyteAttachment({}, words.View().Slice(starts.attachments, PolyteAttachmentWords));
    }

    // 열리지 않으면 0이다.
    uint32 Depth() const noexcept {
        auto opened = PolyteTablesView::Open(words.View(), counts);
        return opened ? opened.Value().HierarchyDepth() : 0;
    }

    PolyteTableCounts counts;
    Array<uint32> words;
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

// 문과 붙임 칸, 부품의 트리는 저마다 하나씩 맞물려 있다. 하나라도 어긋나면 붙임이 빠지거나 두 번
// 그려지거나 끝없이 돈다.
TEST(PolyteTables_RejectsBrokenAssemblies) {
    using namespace polyte_layout;
    SystemAllocator allocator;
    TestTree tree(allocator);
    tree.Fill(40, PlacementShape::Any);
    TableCase made(allocator);
    REQUIRE(made.Make(allocator, tree.Input()));
    const TableStarts starts(made.counts);
    REQUIRE(made.counts.subtrees == 2 && made.counts.attachments == 80);
    REQUIRE(starts.attachments + 80 * PolyteAttachmentWords == made.words.Size());

    // 붙임만 가진 묶음과 문을 가진 다른 묶음, 문이 없는 묶음, 붙임 칸을 찾는다.
    uint32 only = ~0u;
    uint32 other = ~0u;
    uint32 plain = ~0u;
    for (uint32 number = 0; number < made.counts.groups; ++number) {
        const PolyteGroupRecord& group = made.encoded.groups[number];
        const bool gated = group.gateSlot != PolyteNoGate;
        const bool empty = made.encoded.parts[group.firstPart].clusterCount == 0;
        only = empty ? number : only;
        other = gated && number != only ? number : other;
        plain = gated ? plain : number;
    }

    REQUIRE(only != ~0u && other != ~0u && plain != ~0u);
    const PolyteGroupRecord& gated = made.encoded.groups[other];
    uint32 attached[2] = {};
    uint32 found = 0;
    for (uint32 slot = 0; slot < made.counts.nodes * 4 && found < 2; ++slot) {
        // 두 부품이 번갈아 나오지 않을 수 있으므로 부품이 다른 둘을 찾는다.
        const uint32 number = made.words[starts.InfoOf(slot) + 3];
        if (number != 0 && (found == 0 || made.words[starts.ReferenceOf(slot)] !=
                                              made.words[starts.ReferenceOf(attached[0])])) {
            attached[found++] = slot;
        }
    }

    REQUIRE(found == 2);
    const usize gateInfo = starts.InfoOf(gated.gateSlot);
    const usize slotInfo = starts.InfoOf(attached[0]);
    const usize record = starts.groups + usize{other} * PolyteGroupRecordWords;
    const usize plainRecord = starts.groups + usize{plain} * PolyteGroupRecordWords;
    const usize onlyPart =
        starts.parts + usize{made.encoded.groups[only].firstPart} * PolytePartRecordWords;
    const usize second = starts.subtrees + PolyteSubtreeRecordWords;
    const WordChange changes[] = {
        // 묶음의 문: 없앰, 노드 밖, 다른 트리의 칸이다. page 범위가 같은 다른 묶음의 문을 가리키는
        // 것은 가려내지 않는다(CheckSlots).
        {record + 4, PolyteNoGate},
        {record + 5, PolyteNoGate},
        {record + 4, made.counts.nodes * 4},
        {record + 4, attached[0]},
        {record + 5, made.encoded.groups[only].gateChild},
        {record + 5, 0},
        {record + 5, made.counts.nodes},
        {plainRecord + 4, gated.gateSlot},
        {plainRecord + 5, gated.gateChild},
        // 문 칸: 처음부터 열려 있음, 그냥 안쪽, 빈 칸, page 범위가 다름, 붙임 번호다.
        {starts.ReferenceOf(gated.gateSlot), gated.gateChild},
        {gateInfo + 1, PolyteNodeInterior},
        {gateInfo + 1, PolyteNodeInterior | PolyteNodeGate | 1u},
        {gateInfo + 1, 0},
        {gateInfo, made.words[gateInfo] + (1u << PolyteNodePageCountShift)},
        {gateInfo + 3, 1},
        // 붙임 칸: 번호가 없음, 건너뜀, 범위 밖, 다른 부품, 문이나 잎, 올라오지 않은 부품이다.
        {slotInfo + 3, 0},
        {slotInfo + 3, made.words[slotInfo + 3] + 1},
        {slotInfo + 3, made.counts.attachments + 1},
        {starts.ReferenceOf(attached[0]), made.words[starts.ReferenceOf(attached[1])]},
        {starts.ReferenceOf(attached[0]), 0},
        {starts.ReferenceOf(attached[0]), PolyteNodeNotLoaded},
        {slotInfo + 1, PolyteNodeInterior | PolyteNodeGate},
        {slotInfo + 1, PolyteNodeLeaf | 1u},
        {slotInfo, 1},
        // 부품의 트리다.
        {starts.subtrees, made.words[starts.subtrees] + 1},
        {starts.subtrees + 1, made.words[starts.subtrees + 1] + 1},
        {second, made.words[starts.subtrees]},
        {second + 1, 0},
        // 빈 조각은 자기 묶음의 문만 가리킨다. 다른 조각은 비어 있을 수 없다.
        {onlyPart + 4, gated.gateSlot},
        {onlyPart + 4, attached[0]},
        // 부품 번호: 다른 부품, 범위 밖, 정수가 아님이다.
        {starts.attachments + 15, FloatWord(2.0f)},
        {starts.attachments + 15, FloatWord(0.5f)},
        {starts.attachments + 15, FloatWord(-0.0f)},
        {starts.attachments + 15, FloatWord(1.0e20f)},
        {starts.attachments + 15, FloatWord(platform::PlatformMath::QuietNaN<float>())},
        // 변환과 거기서 나온 값이다.
        {starts.attachments, FloatWord(platform::PlatformMath::Infinity<float>())},
        {starts.attachments + 3, FloatWord(platform::PlatformMath::QuietNaN<float>())},
        {starts.attachments + 12, made.words[starts.attachments + 12] + 1},
        {starts.attachments + 12, made.words[starts.attachments + 12] ^ 0x80000000u},
        // 본이 없는 메시에는 영향이 없다.
        {starts.attachments + 13, FloatWord(1.0f)},
        {starts.attachments + 14, FloatWord(1.0f)},
    };
    CheckRejects(made, Span<const WordChange>(changes));
    const uint32 part = static_cast<uint32>(
        ReadPolyteAttachment(made.words.View().Slice(starts.attachments, PolyteAttachmentWords))
            .part);
    const WordChange swapped[] = {
        {starts.attachments + 15, FloatWord(static_cast<float>(1 - part))}};
    CheckRejects(made, Span<const WordChange>(swapped));

    // 수가 다르면 크기부터 맞지 않는다. 크기가 우연히 맞아도 거부한다.
    PolyteTableCounts counts = made.counts;
    --counts.attachments;
    counts.influenceRows = PolyteAttachmentRows;
    REQUIRE(counts.Words() == made.words.Size());
    CHECK(!PolyteTablesView::Open(made.words.View(), counts));
    counts = made.counts;
    counts.subtrees = 0;
    counts.nodeBoneWords = made.counts.subtrees * PolyteSubtreeRecordWords;
    counts.bones = 1;
    REQUIRE(counts.Words() == made.words.Size());
    CHECK(!PolyteTablesView::Open(made.words.View(), counts));
}

TEST(PolyteTables_RejectsBrokenAttachmentBones) {
    SystemAllocator allocator;
    TestTree tree(allocator);
    tree.Fill(20, PlacementShape::Any);
    tree.FollowBones(4, 2);
    TableCase made(allocator);
    REQUIRE(made.Make(allocator, tree.Input()));
    const TableStarts starts(made.counts);
    REQUIRE(made.counts.influenceRows > 2);
    const usize rows = starts.attachments + usize{made.counts.attachments} * PolyteAttachmentWords;
    const uint32 firstRow = made.counts.attachments * PolyteAttachmentRows;
    const uint32 endRow = firstRow + made.counts.influenceRows;
    const auto number = [](uint32 value) noexcept { return FloatWord(static_cast<float>(value)); };
    const WordChange changes[] = {
        // 영향의 자리와 수다. 자리는 붙임의 행 뒤에 있고 표를 벗어나지 않는다.
        {starts.attachments + 13, number(0)},
        {starts.attachments + 13, number(firstRow - 1)},
        {starts.attachments + 13, number(endRow)},
        {starts.attachments + 13, FloatWord(1.0e30f)},
        {starts.attachments + 14, number(0)},
        {starts.attachments + 14, number(1)},
        {starts.attachments + 14, number(9)},
        // 본의 번호와 가중치다. 큰 것부터이고 합이 1이다.
        {rows, number(made.counts.bones)},
        {rows, FloatWord(1.5f)},
        {rows, FloatWord(-1.0f)},
        {rows + 1, FloatWord(0.0f)},
        {rows + 1, FloatWord(0.9f)},
        {rows + 1, FloatWord(0.2f)},
        {rows + 1, FloatWord(platform::PlatformMath::QuietNaN<float>())},
        {rows + 3, FloatWord(-0.25f)},
        {rows + 3, FloatWord(0.0f)},
    };
    CheckRejects(made, Span<const WordChange>(changes));
}

// culling이 도는 단계 수에는 상한이 있다. 붙임을 지난 깊이가 거기에 들어야 한다.
TEST(PolyteTables_LimitsTheDepth) {
    SystemAllocator allocator;
    CHECK(ChainTable(allocator, 1, 0, 0).Depth() == 1);
    CHECK(ChainTable(allocator, 32, 0, 0).Depth() == 32);
    CHECK(ChainTable(allocator, 33, 0, 0).Depth() == 0);
    CHECK(ChainTable(allocator, 1, 1, 1).Depth() == 3);
    CHECK(ChainTable(allocator, 10, 12, 10).Depth() == 32);
    CHECK(ChainTable(allocator, 11, 12, 10).Depth() == 0);
    CHECK(ChainTable(allocator, 10, 13, 10).Depth() == 0);
    CHECK(ChainTable(allocator, 10, 12, 11).Depth() == 0);
    CHECK(ChainTable(allocator, 1, 40, 1).Depth() == 0);
    CHECK(ChainTable(allocator, 1, 1, 40).Depth() == 0);
}

// 조립 메시의 표도 아무 word나 망가져도 읽기가 범위를 벗어나지 않는다.
TEST(PolyteTables_SurvivesCorruptAssemblies) {
    using namespace polyte_layout;
    SystemAllocator allocator;
    TestTree tree(allocator);
    tree.Fill(20, PlacementShape::Any);
    tree.FollowBones(4, 2);
    TableCase made(allocator);
    REQUIRE(made.Make(allocator, tree.Input()));
    const TableStarts starts(made.counts);
    render::LcgFractionStream random(11);
    uint32 opens = 0;
    for (uint32 round = 0; round < 6000; ++round) {
        // 노드의 상자와 구는 검사하지 않으므로 나머지에 몰아서 망가뜨린다.
        const bool info = round % 3 == 0;
        const usize first = round % 3 == 1 ? starts.subtrees : 0;
        const auto pick = static_cast<usize>(random.NextFraction() *
                                             static_cast<float>(made.words.Size() - first - 1));
        const usize word =
            info ? starts.InfoOf(static_cast<uint32>(
                       random.NextFraction() * static_cast<float>(made.counts.nodes * 4 - 1))) +
                       round % 4
                 : first + pick;
        const uint32 before = made.words[word];
        const auto bit = static_cast<uint32>(random.NextFraction() * 31.0f);
        made.words[word] = round % 2 == 0 ? before ^ (1u << bit) : ~before;
        auto opened = PolyteTablesView::Open(made.words.View(), made.counts);
        if (opened) {
            ++opens;
            const PolyteTablesView& tables = opened.Value();
            CHECK(tables.HierarchyDepth() <= PolyteMaxHierarchyDepth);
            for (uint32 number = 0; number < made.counts.groups; ++number) {
                const PolyteGroupRecord group = tables.Group(number);
                REQUIRE(group.gateSlot == PolyteNoGate || (group.gateSlot < made.counts.nodes * 4 &&
                                                           group.gateChild < made.counts.nodes));
            }

            for (uint32 number = 0; number < made.counts.attachments; ++number) {
                const PolyteAttachmentRecord record = tables.Attachment(number);
                REQUIRE(record.part < made.counts.subtrees);
                REQUIRE(tables.Subtree(record.part).firstNode < made.counts.nodes);
                for (uint32 index = 0; index < record.influenceCount; ++index) {
                    REQUIRE(ReadPolyteAttachmentInfluence(tables.AttachmentWords(), record, index)
                                .bone < made.counts.bones);
                }
            }

            for (uint32 slot = 0; slot < made.counts.nodes * 4; ++slot) {
                const uint32 kind = made.words[starts.InfoOf(slot) + 1];
                const uint32 reference = made.words[starts.ReferenceOf(slot)];
                REQUIRE((kind & PolyteNodeInterior) == 0 || (kind & PolyteNodeGate) != 0 ||
                        reference < made.counts.nodes);
                REQUIRE(made.words[starts.InfoOf(slot) + 3] <= made.counts.attachments);
            }
        }

        made.words[word] = before;
    }

    CHECK(opens != 0 && opens < 5000);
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
