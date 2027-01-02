#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <PolyteBuild/PolyteCut.h>
#include <PolyteBuild/PolyteEncode.h>
#include <PolyteData/PolytePageView.h>
#include <PolyteData/PolyteTables.h>
#include <RenderBase/LcgFractionStream.h>
#include <TestSupport/Test.h>

#include "../../../../Shaders/Shared/PolyteLayout.h"
#include "../Private/PolyteBoneSet.h"
#include "../Private/PolyteInfluenceCode.h"
#include "PolyteTestMeshes.h"

// 본의 영향을 가진 메시의 빌드와 인코딩 시험이다(Docs/Design/Polyte 8.2, 8.3절).
using namespace rocks;
using namespace rocks::polyte_test;

namespace polyte_skin_tests_file {
namespace {

namespace layout = polyte_layout;

constexpr uint32 SphereRings = 60;
constexpr uint32 SphereSlices = 120;

uint64 Mix(uint64 hash, uint64 value) noexcept {
    hash ^= value + 0x9e3779b97f4a7c15ull + (hash << 6) + (hash >> 2);
    hash *= 0xff51afd7ed558ccdull;
    return hash ^ (hash >> 33);
}

uint64 PositionHash(const Vec3& position) noexcept {
    uint64 hash = 1;
    const float places[] = {position.x, position.y, position.z};
    for (const float place : places) {
        // +0과 −0은 같은 자리다.
        hash = Mix(hash, platform::BitCast<uint32>(place == 0.0f ? 0.0f : place));
    }

    return hash;
}

uint64 InfluenceHash(const polyte_build::VertexInfluences& influences) noexcept {
    uint64 hash = 1;
    for (uint32 index = 0; index < influences.count; ++index) {
        hash = Mix(Mix(hash, influences.items[index].bone), influences.items[index].weight);
    }

    return hash;
}

const float* VertexValues(const PolyteClusterSet& set, const PolyteCluster& cluster,
                          uint32 vertex) noexcept {
    return set.Attributes(cluster).Data() + static_cast<usize>(vertex) * set.format.Stride();
}

struct Place {
    uint64 position = 0;
    uint64 influences = 0;
};

void SortPlaces(Array<Place>& places) {
    algo::Sort(places.View(), [](const Place& a, const Place& b) noexcept {
        return a.position != b.position ? a.position < b.position : a.influences < b.influences;
    });
}

bool Holds(Span<const uint64> sorted, uint64 value) noexcept {
    usize low = 0;
    for (usize count = sorted.Size(); count != 0;) {
        const usize half = count / 2;
        if (sorted[low + half] < value) {
            low += half + 1;
            count -= half + 1;
        } else {
            count = half;
        }
    }

    return low < sorted.Size() && sorted[low] == value;
}

// page의 cluster가 적은 영향을 풀어 정수로 되돌린다.
polyte_build::VertexInfluences Decoded(const PolytePageView& page, const PolytePageCluster& cluster,
                                       uint32 vertex, uint32 weightBits) noexcept {
    polyte_build::VertexInfluences result;
    const float total = static_cast<float>((1u << weightBits) - 1u);
    for (uint32 index = 0; index < cluster.influences; ++index) {
        const PolytePageInfluence influence = page.Influence(cluster, vertex, index);
        if (influence.weight == 0.0f) {
            continue;
        }

        result.items[result.count++] = {static_cast<uint16>(influence.bone),
                                        static_cast<uint16>(influence.weight * total + 0.5f)};
    }

    return result;
}

} // namespace

TEST(PolyteBoneSet_KeepsSortedBonesUntilItOverflows) {
    using polyte_build::BoneSet;
    BoneSet set;
    const uint16 bones[] = {7, 2, 65535, 2, 0, 7};
    for (const uint16 bone : bones) {
        set.Add(bone);
    }

    REQUIRE(set.Count() == 4);
    CHECK(set[0] == 0 && set[1] == 2 && set[2] == 7 && set[3] == 65535);

    BoneSet many;
    for (uint32 bone = 0; bone < polyte_build::PolyteBoneSetSize; ++bone) {
        many.Add(static_cast<uint16>(100 - bone));
    }

    CHECK(many.Count() == polyte_build::PolyteBoneSetSize);
    many.Add(100);
    CHECK(many.Count() == polyte_build::PolyteBoneSetSize);
    many.Add(5);
    CHECK(many.Count() == 0);

    // 넘친 것과 합치면 순서와 관계없이 넘친다.
    BoneSet merged = set;
    merged.Merge(many);
    CHECK(merged.Count() == 0);
    many.Merge(set);
    CHECK(many.Count() == 0);
}

TEST(PolyteInfluences_QuantizedWeightsAlwaysAddUp) {
    PolyteVertexFormat format;
    render::LcgFractionStream random(11);
    for (uint32 round = 0; round < 4000; ++round) {
        format.influences = 1 + round % PolyteMaxInfluences;
        const uint32 bits = layout::PolyteLayoutMinBoneWeightBits +
                            round % (layout::PolyteLayoutMaxBoneWeightBits -
                                     layout::PolyteLayoutMinBoneWeightBits + 1);
        float values[PolyteVertexFormat{}.AttributeCount() + PolyteMaxInfluences * 2] = {};
        uint32 total = 0;
        for (uint32 index = 0; index < format.influences; ++index) {
            const auto weight = static_cast<uint32>(random.NextFraction() * 65535.0f);
            // 가끔은 가중치가 없는 칸이다.
            const uint32 kept = random.NextFraction() < 0.25f ? 0u : weight;
            values[format.InfluenceAt(index)] =
                kept != 0 ? static_cast<float>(3 * index + round % 5) : 0.0f;
            values[format.InfluenceAt(index) + 1] = static_cast<float>(kept);
            total += kept;
        }

        if (total == 0) {
            values[format.InfluenceAt(0) + 1] = 1.0f;
        }

        const polyte_build::VertexInfluences made =
            polyte_build::QuantizeInfluences(values, format, bits);
        uint32 sum = 0;
        REQUIRE(made.count != 0 && made.count <= format.influences);
        for (uint32 index = 0; index < made.count; ++index) {
            sum += made.items[index].weight;
            CHECK(made.items[index].weight != 0);
            CHECK(index == 0 || made.items[index - 1].weight > made.items[index].weight ||
                  (made.items[index - 1].weight == made.items[index].weight &&
                   made.items[index - 1].bone < made.items[index].bone));
        }

        CHECK(sum == (1u << bits) - 1u);
    }
}

// 줄인 정점의 영향은 원본 정점 하나의 것 그대로이고, 같은 자리의 정점은 어느 cluster에서든 같다.
// 뒤가 어긋나면 움직였을 때 cluster 사이가 벌어진다.
TEST(PolyteDag_KeepsWholeInfluences) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    MakeSphere(mesh, SphereRings, SphereSlices, 3);
    TestSkin skin(allocator);
    skin.Fill(mesh, 4, 40);
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteDag(skin.InputOf(mesh), dag));
    REQUIRE(dag.boneCount == 40 && dag.set.format.influences == 4 && dag.groups.Size() > 1);

    const PolyteVertexFormat& format = dag.set.format;
    Array<uint64> sources(allocator);
    for (usize vertex = 0; vertex < mesh.positions.Size(); ++vertex) {
        uint64 hash = 1;
        for (uint32 index = 0; index < 4; ++index) {
            const uint16 weight = skin.weights[vertex * 4 + index];
            hash = Mix(Mix(hash, weight != 0 ? skin.bones[vertex * 4 + index] : 0u), weight);
        }

        REQUIRE(sources.TryPushBack(hash));
    }

    algo::Sort(sources.View());
    Array<Place> places(allocator);
    uint32 unknown = 0;
    for (const PolyteCluster& cluster : dag.set.clusters) {
        for (uint32 vertex = 0; vertex < cluster.vertexCount; ++vertex) {
            const float* const values = VertexValues(dag.set, cluster, vertex);
            uint64 hash = 1;
            for (uint32 index = 0; index < 4; ++index) {
                const uint32 at = format.InfluenceAt(index);
                hash = Mix(Mix(hash, static_cast<uint32>(values[at])),
                           static_cast<uint32>(values[at + 1]));
            }

            unknown += Holds(sources.View(), hash) ? 0 : 1;
            REQUIRE(
                places.TryPushBack(Place{PositionHash(dag.set.Positions(cluster)[vertex]), hash}));
        }
    }

    CHECK(unknown == 0);
    SortPlaces(places);
    uint32 torn = 0;
    for (usize index = 1; index < places.Size(); ++index) {
        torn += places[index].position == places[index - 1].position &&
                        places[index].influences != places[index - 1].influences
                    ? 1
                    : 0;
    }

    CHECK(torn == 0);
}

// 위치와 속성이 같아도 영향이 다르면 다른 정점이다.
TEST(PolyteDag_SeparatesVerticesByInfluence) {
    SystemAllocator allocator;
    const Vec3 positions[] = {Vec3(0.0f, 0.0f, 0.0f),  Vec3(10.0f, 0.0f, 0.0f),
                              Vec3(0.0f, 10.0f, 0.0f), Vec3(10.0f, 0.0f, 0.0f),
                              Vec3(0.0f, 10.0f, 0.0f), Vec3(10.0f, 10.0f, 0.0f)};
    const Vec3 up(0.0f, 0.0f, 1.0f);
    const Vec3 normals[] = {up, up, up, up, up, up};
    const uint32 indices[] = {0, 1, 2, 3, 5, 4};
    const uint16 sections[] = {0, 0};
    const uint16 weights[] = {255, 255, 255, 255, 255, 255};
    const uint16 same[] = {1, 1, 1, 1, 1, 1};
    const uint16 different[] = {1, 1, 1, 2, 1, 1};
    PolyteDagInput input;
    input.vertices.positions = positions;
    input.vertices.normals = normals;
    input.vertices.influencesPerVertex = 1;
    input.vertices.boneCount = 3;
    input.vertices.boneWeights = weights;
    input.indices = indices;
    input.triangleSections = sections;
    input.vertices.bones = same;
    PolyteDag merged(allocator);
    REQUIRE(BuildPolyteDag(input, merged));
    REQUIRE(merged.set.clusters.Size() == 1);
    CHECK(merged.set.clusters[0].vertexCount == 4);
    input.vertices.bones = different;
    PolyteDag separate(allocator);
    REQUIRE(BuildPolyteDag(input, separate));
    REQUIRE(separate.set.clusters.Size() == 1);
    CHECK(separate.set.clusters[0].vertexCount == 5);

    // 없는 본, 가중치가 없는 정점, 크기가 다른 배열은 거부한다.
    input.vertices.boneCount = 2;
    CHECK(!BuildPolyteDag(input, separate));
    input.vertices.boneCount = 0;
    CHECK(!BuildPolyteDag(input, separate));
    input.vertices.boneCount = 3;
    const uint16 missing[] = {255, 255, 0, 255, 255, 255};
    input.vertices.boneWeights = missing;
    CHECK(!BuildPolyteDag(input, separate));
    input.vertices.boneWeights = Span<const uint16>(weights, 5);
    CHECK(!BuildPolyteDag(input, separate));
}

// 모든 정점의 영향, cluster의 본 목록, 노드 칸의 본 목록을 되읽는다.
TEST(PolyteEncode_RestoresInfluences) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    MakeSphere(mesh, SphereRings, SphereSlices);
    struct Case {
        uint32 influences;
        uint32 bones;
        int32 precision;
    };
    // 본이 넷이면 모든 목록이 들고, 2000개면 cluster의 목록도 넘친다.
    const Case cases[] = {{1, 1, -1},  {1, 40, 4},    {2, 4, -1},
                          {4, 60, 16}, {8, 2000, 12}, {8, 9, 4}};
    uint32 listed = 0;
    uint32 overflowed = 0;
    for (const Case& made : cases) {
        TestSkin skin(allocator);
        skin.Fill(mesh, made.influences, made.bones);
        PolyteDag dag(allocator);
        REQUIRE(BuildPolyteDag(skin.InputOf(mesh), dag));
        PolyteEncodeSettings settings;
        settings.boneWeightPrecision = made.precision;
        PolyteEncodedMesh encoded(allocator);
        REQUIRE(EncodePolyteDag(dag, settings, encoded));
        REQUIRE(encoded.boneCount == made.bones);
        CHECK(encoded.boneWeightBits ==
              (made.precision < 0 ? 8u : static_cast<uint32>(made.precision)));

        Array<uint64> sources(allocator);
        for (const PolyteCluster& cluster : dag.set.clusters) {
            for (uint32 vertex = 0; vertex < cluster.vertexCount; ++vertex) {
                const polyte_build::VertexInfluences influences = polyte_build::QuantizeInfluences(
                    VertexValues(dag.set, cluster, vertex), dag.set.format, encoded.boneWeightBits);
                REQUIRE(sources.TryPushBack(Mix(cluster.group, InfluenceHash(influences))));
            }
        }

        algo::Sort(sources.View());
        Array<uint32> words(allocator);
        REQUIRE(AppendPolyteTables(encoded, words));
        const PolyteTableCounts counts = PolyteTableCountsOf(encoded);
        CHECK(counts.bones == made.bones);
        auto tables = PolyteTablesView::Open(words.View(), counts);
        REQUIRE(tables);
        const uint32* const nodes = tables.Value().HierarchyWords().Data();
        for (uint32 number = 0; number < counts.pages; ++number) {
            const Span<const uint32> pageWords = encoded.PageWords(encoded.pages[number]);
            auto opened = PolytePageView::Open(pageWords, 1, made.bones);
            REQUIRE(opened);
            CHECK(!PolytePageView::Open(pageWords, 1));
            const PolytePageRecord page = tables.Value().Page(number);
            for (uint32 at = 0; at < page.partCount; ++at) {
                const PolytePartRecord part = tables.Value().Part(page.firstPart + at);
                polyte_build::BoneSet partBones;
                uint32 unknown = 0;
                for (uint32 index = 0; index < part.clusterCount; ++index) {
                    const PolytePageCluster cluster =
                        opened.Value().Cluster(part.firstCluster + index);
                    polyte_build::BoneSet bones;
                    for (uint32 vertex = 0; vertex < cluster.vertexCount; ++vertex) {
                        const polyte_build::VertexInfluences influences =
                            Decoded(opened.Value(), cluster, vertex, encoded.boneWeightBits);
                        unknown +=
                            Holds(sources.View(), Mix(cluster.group, InfluenceHash(influences)))
                                ? 0
                                : 1;
                        for (uint32 influence = 0; influence < influences.count; ++influence) {
                            bones.Add(influences.items[influence].bone);
                        }
                    }

                    REQUIRE(cluster.boneCount == bones.Count());
                    for (uint32 bone = 0; bone < bones.Count(); ++bone) {
                        CHECK(opened.Value().Bone(cluster, bone) == bones[bone]);
                    }

                    listed += bones.Count() != 0 ? 1 : 0;
                    overflowed += bones.Count() == 0 ? 1 : 0;
                    partBones.Merge(bones);
                }

                CHECK(unknown == 0);
                const uint32* const info = nodes +
                                           usize{part.hierarchySlot / layout::PolyteNodeChildren} *
                                               layout::PolyteNodeWords +
                                           layout::PolyteNodeChildInfo +
                                           usize{part.hierarchySlot % layout::PolyteNodeChildren} *
                                               layout::PolyteNodeChildInfoWords;
                REQUIRE(info[2] >> layout::PolyteNodeBoneCountShift == partBones.Count());
                const uint32 place = info[2] & layout::PolyteNodeBonePlaceMask;
                for (uint32 bone = 0; bone < partBones.Count(); ++bone) {
                    const uint32 word = tables.Value().NodeBoneWords()[place + bone / 2];
                    CHECK((bone % 2 == 0 ? word & 0xffffu : word >> 16) == partBones[bone]);
                }
            }
        }
    }

    CHECK(listed != 0 && overflowed != 0);
}

// 안쪽 칸의 목록은 가리키는 노드의 칸을 모두 합친 것이다.
TEST(PolyteEncode_NodeBonesCoverTheChildren) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    MakeSphere(mesh, 120, 240);
    // 본이 여덟이면 모든 목록이 들고, 20개면 위쪽 칸은 넘치지만 아래쪽 칸 몇은 든다. 더 많으면 드는
    // 칸이 하나뿐이라 page를 나누는 자리가 조금만 바뀌어도 없어진다.
    const uint32 cases[] = {8, 20};
    for (const uint32 boneCount : cases) {
        TestSkin skin(allocator);
        skin.Fill(mesh, 2, boneCount);
        PolyteDag dag(allocator);
        REQUIRE(BuildPolyteDag(skin.InputOf(mesh), dag));
        PolyteEncodedMesh encoded(allocator);
        REQUIRE(EncodePolyteDag(dag, PolyteEncodeSettings{}, encoded));
        const auto listOf = [&](uint32 node, uint32 slot) noexcept {
            const uint32 info = encoded.hierarchyWords[usize{node} * layout::PolyteNodeWords +
                                                       layout::PolyteNodeChildInfo +
                                                       slot * layout::PolyteNodeChildInfoWords + 2];
            polyte_build::BoneSet bones;
            for (uint32 index = 0; index < info >> layout::PolyteNodeBoneCountShift; ++index) {
                const uint32 word =
                    encoded.nodeBones[(info & layout::PolyteNodeBonePlaceMask) + index / 2];
                bones.Add(static_cast<uint16>(index % 2 == 0 ? word & 0xffffu : word >> 16));
            }

            return bones;
        };
        uint32 interior = 0;
        uint32 listed = 0;
        const auto nodes =
            static_cast<uint32>(encoded.hierarchyWords.Size() / layout::PolyteNodeWords);
        for (uint32 node = 0; node < nodes; ++node) {
            const uint32* const words =
                encoded.hierarchyWords.Data() + usize{node} * layout::PolyteNodeWords;
            for (uint32 slot = 0; slot < layout::PolyteNodeChildren; ++slot) {
                const uint32* const info =
                    words + layout::PolyteNodeChildInfo + slot * layout::PolyteNodeChildInfoWords;
                if ((info[1] & layout::PolyteNodeInterior) == 0) {
                    continue;
                }

                const uint32 child = words[layout::PolyteNodeBoxExtent + slot * 4 + 3];
                polyte_build::BoneSet expected;
                bool lost = false;
                for (uint32 inner = 0; inner < layout::PolyteNodeChildren; ++inner) {
                    const uint32 kind =
                        encoded.hierarchyWords[usize{child} * layout::PolyteNodeWords +
                                               layout::PolyteNodeChildInfo +
                                               inner * layout::PolyteNodeChildInfoWords + 1];
                    if (kind == 0) {
                        continue;
                    }

                    const polyte_build::BoneSet part = listOf(child, inner);
                    lost = lost || part.Count() == 0;
                    expected.Merge(part);
                }

                const polyte_build::BoneSet found = listOf(node, slot);
                const uint32 count = lost ? 0 : expected.Count();
                REQUIRE(found.Count() == count);
                for (uint32 index = 0; index < count; ++index) {
                    CHECK(found[index] == expected[index]);
                }

                ++interior;
                listed += count != 0 ? 1 : 0;
            }
        }

        CHECK(interior != 0 && listed != 0);
        CHECK((listed == interior) == (boneCount <= polyte_build::PolyteBoneSetSize));
    }
}

// 어떤 word를 어떻게 바꿔도 읽기가 page와 본의 수를 벗어나지 않는다.
TEST(PolytePageView_SurvivesCorruptInfluences) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    MakeSectionBox(mesh, 6);
    TestSkin skin(allocator);
    constexpr uint32 Bones = 12;
    skin.Fill(mesh, 4, Bones);
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteDag(skin.InputOf(mesh), dag));
    PolyteEncodedMesh encoded(allocator);
    REQUIRE(EncodePolyteDag(dag, PolyteEncodeSettings{}, encoded));
    const Span<const uint32> source = encoded.PageWords(encoded.pages[0]);
    REQUIRE(PolytePageView::Open(source, 6, Bones));
    CHECK(!PolytePageView::Open(source, 6, 1));
    CHECK(!PolytePageView::Open(source, 6));

    Array<uint32> words(allocator);
    REQUIRE(words.TryAppend(source));
    render::LcgFractionStream random(19);
    uint32 rejected = 0;
    for (uint32 round = 0; round < 6000; ++round) {
        const auto size = static_cast<uint32>(words.Size());
        const uint32 at = math::Min(
            static_cast<uint32>(random.NextFraction() * static_cast<float>(size)), size - 1);
        const uint32 bit = math::Min(static_cast<uint32>(random.NextFraction() * 32.0f), 31u);
        words[at] ^= 1u << bit;
        auto opened = PolytePageView::Open(words.View(), 6, Bones);
        rejected += opened ? 0 : 1;
        for (uint32 index = 0; opened && index < opened.Value().ClusterCount(); ++index) {
            const PolytePageCluster cluster = opened.Value().Cluster(index);
            for (uint32 vertex = 0; vertex < cluster.vertexCount; ++vertex) {
                float sum = 0.0f;
                for (uint32 influence = 0; influence < cluster.influences; ++influence) {
                    const PolytePageInfluence found =
                        opened.Value().Influence(cluster, vertex, influence);
                    REQUIRE(found.bone < Bones);
                    sum += found.weight;
                }

                REQUIRE(math::Abs(sum - 1.0f) < 1.0e-5f);
            }
        }

        words[at] = source[at];
    }

    CHECK(rejected > 1000);
}

} // namespace polyte_skin_tests_file
