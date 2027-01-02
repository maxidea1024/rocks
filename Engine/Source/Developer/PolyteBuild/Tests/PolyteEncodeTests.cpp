#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <PolyteData/PolytePageView.h>
#include <PolyteData/PolyteVertexCodec.h>
#include <MeshReduction/MeshVertexOrder.h>
#include <Platform/PlatformMath.h>
#include <Platform/Memory.h>
#include <PolyteBuild/PolyteCut.h>
#include <PolyteBuild/PolyteEncode.h>
#include <RenderBase/LcgFractionStream.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

#include "../../../../Shaders/Shared/PolyteLayout.h"
#include "../Private/PolyteWindowOrder.h"
#include "PolyteTestMeshes.h"

// cluster 계층을 page로 바꾸고 다시 읽는 시험이다(Docs/Design/Polyte 3장).
using namespace rocks;
using namespace rocks::polyte_test;

namespace polyte_encode_tests_file {
namespace {

namespace layout = polyte_layout;

uint64 Mix(uint64 hash, uint64 value) noexcept {
    hash ^= value + 0x9e3779b97f4a7c15ull + (hash << 6) + (hash >> 2);
    hash *= 0xff51afd7ed558ccdull;
    return hash ^ (hash >> 33);
}

uint64 MixFloat(uint64 hash, float value) noexcept {
    // +0과 −0은 같은 값이다.
    return Mix(hash, platform::BitCast<uint32>(value == 0.0f ? 0.0f : value));
}

uint64 MixVector(uint64 hash, const Vec3& value) noexcept {
    return MixFloat(MixFloat(MixFloat(hash, value.x), value.y), value.z);
}

// 꼭짓점 셋의 hash를 도는 방향은 지키고 시작점에는 관계없이 섞는다.
uint64 MixTriangle(uint64 hash, const uint64 (&corners)[3]) noexcept {
    uint32 first = corners[1] < corners[0] ? 1 : 0;
    first = corners[2] < corners[first] ? 2 : first;
    for (uint32 step = 0; step < 3; ++step) {
        hash = Mix(hash, corners[(first + step) % 3]);
    }

    return hash;
}

// 원본 정점을 인코딩 정밀도로 깎은 값의 hash다.
uint64 SourceVertex(const PolyteDag& dag, const PolyteEncodedMesh& mesh,
                    const PolyteCluster& cluster, uint32 vertex) noexcept {
    const PolyteVertexFormat& format = dag.set.format;
    const Vec3 position = dag.set.Positions(cluster)[vertex];
    const double scale = platform::PlatformMath::Pow(2.0, mesh.positionPrecision);
    const double places[] = {position.x, position.y, position.z};
    uint64 hash = 1;
    for (const double place : places) {
        const double cell = platform::PlatformMath::Floor(place * scale + 0.5);
        hash = MixFloat(hash, static_cast<float>(cell / scale));
    }

    const float* values =
        dag.set.Attributes(cluster).Data() + static_cast<usize>(vertex) * format.Stride();
    const uint32 code = EncodePolyteNormal(Vec3(values[0], values[1], values[2]), mesh.normalBits);
    hash = MixVector(hash, DecodePolyteNormal(code, mesh.normalBits));
    for (uint32 channel = 0; channel < 4; ++channel) {
        const float color = format.colors ? values[format.ColorAt() + channel] : 1.0f;
        const float clamped = math::Min(math::Max(color, 0.0f), 1.0f);
        hash = Mix(hash, static_cast<uint32>(clamped * 255.0f + 0.5f));
    }

    for (uint32 channel = 0; channel < format.texCoordChannels; ++channel) {
        for (uint32 part = 0; part < 2; ++part) {
            const float value = values[format.UvAt(channel) + part];
            hash = MixFloat(hash, DecodePolyteUv(EncodePolyteUv(value)));
        }
    }

    return hash;
}

uint64 DecodedVertex(const PolytePageView& page, const PolytePageCluster& cluster,
                     uint32 vertex) noexcept {
    uint64 hash = MixVector(1, page.Position(cluster, vertex));
    const PolytePageVertex values = page.Attributes(cluster, vertex);
    hash = MixVector(hash, values.normal);
    const float colors[] = {values.color.x, values.color.y, values.color.z, values.color.w};
    for (const float color : colors) {
        hash = Mix(hash, static_cast<uint32>(color * 255.0f + 0.5f));
    }

    for (uint32 channel = 0; channel < cluster.uvChannels; ++channel) {
        hash = MixFloat(MixFloat(hash, values.uv[channel].x), values.uv[channel].y);
    }

    return hash;
}

uint32 HighestSection(const PolyteDag& dag) noexcept {
    uint32 highest = 0;
    for (const uint16 section : dag.set.triangleSections) {
        highest = math::Max(highest, static_cast<uint32>(section));
    }

    return highest;
}

// 삼각형 묶음이 섹션 구간을 빠짐없이 차례대로 덮고, 정점이 32개를 넘지 않고, 더 담을 수 있는데
// 끊긴 묶음이 없는지 본다.
void CheckBatches(const PolytePageView& view, uint32 index) {
    const PolytePageCluster cluster = view.Cluster(index);
    for (uint32 range = 0; range < cluster.sectionRangeCount; ++range) {
        const PolyteSectionRange section = view.SectionRange(index, range);
        const uint32 end = section.firstTriangle + section.triangleCount;
        uint32 next = section.firstTriangle;
        const uint32 count = view.BatchCount(index, range);
        for (uint32 number = 0; number < count; ++number) {
            const PolyteTriangleBatch batch = view.Batch(index, range, number);
            REQUIRE(batch.firstTriangle == next && batch.triangleCount != 0);
            REQUIRE(batch.triangleCount <= layout::PolyteBatchMaxTriangles);
            next += batch.triangleCount;
            REQUIRE(next <= end);
            bool used[layout::PolyteLayoutMaxVertices] = {};
            uint32 distinct = 0;
            const auto add = [&](uint32 triangle) noexcept {
                uint32 vertices[3] = {};
                view.Triangle(cluster, triangle, vertices);
                for (const uint32 vertex : vertices) {
                    distinct += used[vertex] ? 0 : 1;
                    used[vertex] = true;
                }
            };
            for (uint32 step = 0; step < batch.triangleCount; ++step) {
                add(batch.firstTriangle + step);
            }

            CHECK(distinct <= layout::PolyteBatchMaxVertices);
            if (next < end && batch.triangleCount < layout::PolyteBatchMaxTriangles) {
                add(next);
                CHECK(distinct > layout::PolyteBatchMaxVertices);
            }
        }

        CHECK(next == end);
    }
}

// 모든 page를 풀어 원본과 삼각형 단위로 견준다. 묶음, 단계, 섹션, 정점 값이 모두 같아야 한다.
void CheckRoundTrip(const PolyteDag& dag, const PolyteEncodedMesh& mesh, Allocator& allocator) {
    Array<uint64> source(allocator);
    Array<uint64> decoded(allocator);
    for (const PolyteCluster& cluster : dag.set.clusters) {
        const Span<const uint8> triangles = dag.set.Triangles(cluster);
        const Span<const uint16> sections = dag.set.TriangleSections(cluster);
        for (uint32 triangle = 0; triangle < cluster.triangleCount; ++triangle) {
            uint64 corners[3] = {};
            for (uint32 corner = 0; corner < 3; ++corner) {
                corners[corner] =
                    SourceVertex(dag, mesh, cluster, triangles[triangle * 3 + corner]);
            }

            const uint64 hash = Mix(Mix(cluster.group, cluster.level), sections[triangle]);
            REQUIRE(source.TryPushBack(MixTriangle(hash, corners)));
        }
    }

    const uint32 sectionCount = HighestSection(dag) + 1;
    uint32 clusters = 0;
    for (const PolyteEncodedPage& page : mesh.pages) {
        auto opened = PolytePageView::Open(mesh.PageWords(page), sectionCount);
        REQUIRE(opened);
        const PolytePageView& view = opened.Value();
        CHECK(view.ClusterCount() == page.clusterCount);
        clusters += page.clusterCount;
        for (uint32 index = 0; index < page.clusterCount; ++index) {
            const PolytePageCluster cluster = view.Cluster(index);
            CheckBatches(view, index);
            for (uint32 range = 0; range < cluster.sectionRangeCount; ++range) {
                const PolyteSectionRange section = view.SectionRange(index, range);
                for (uint32 step = 0; step < section.triangleCount; ++step) {
                    uint32 vertices[3] = {};
                    view.Triangle(cluster, section.firstTriangle + step, vertices);
                    uint64 corners[3] = {};
                    for (uint32 corner = 0; corner < 3; ++corner) {
                        corners[corner] = DecodedVertex(view, cluster, vertices[corner]);
                    }

                    const uint64 hash = Mix(Mix(cluster.group, cluster.level), section.section);
                    REQUIRE(decoded.TryPushBack(MixTriangle(hash, corners)));
                }
            }

            for (uint32 vertex = 0; vertex < cluster.vertexCount; ++vertex) {
                const Vec3 offset = view.Position(cluster, vertex) - cluster.boxCenter;
                CHECK(math::Abs(offset.x) <= cluster.boxExtent.x);
                CHECK(math::Abs(offset.y) <= cluster.boxExtent.y);
                CHECK(math::Abs(offset.z) <= cluster.boxExtent.z);
            }
        }
    }

    CHECK(clusters == mesh.clusterCount);
    REQUIRE(source.Size() == decoded.Size());
    algo::Sort(source.View());
    algo::Sort(decoded.View());
    CHECK(platform::MemoryEquals(source.Data(), decoded.Data(), source.Size() * sizeof(uint64)));
}

float WordFloat(uint32 word) noexcept {
    return platform::BitCast<float>(word);
}

float HalfFloat(uint32 half) noexcept {
    return half == layout::PolyteInfiniteError
               ? platform::PlatformMath::Infinity<float>()
               : platform::PlatformMath::HalfToFloat(static_cast<uint16>(half));
}

// page 하나가 루트이거나 자기이거나 종속인지 본다.
bool ArrivesBefore(const PolyteEncodedMesh& mesh, uint32 needed, uint32 number) noexcept {
    const PolyteEncodedPage& page = mesh.pages[number];
    bool found = needed == number || needed < mesh.rootPageCount;
    for (uint32 index = 0; index < page.dependencyCount; ++index) {
        found = found || mesh.pageDependencies[page.firstDependency + index] == needed;
    }

    return found;
}

// 묶음의 page가 올라왔으면 부모가 든 묶음이 통째로 올라와 있어야 한다. 부모의 page만 있으면 부모의
// 묶음을 아직 그리지 못해, 그 위의 거친 cluster와 이 묶음이 겹쳐 그려진다.
void CheckParentGroups(const PolyteEncodedMesh& mesh) {
    for (const PolyteGroupRecord& group : mesh.groups) {
        for (uint32 parent = 0; parent < group.parentCount; ++parent) {
            const uint32 place = mesh.groupParents[group.firstParent + parent];
            const PolyteEncodedPage& page = mesh.pages[place >> PolytePlacePageShift];
            uint32 part = page.firstPart;
            while (mesh.parts[part].firstCluster + mesh.parts[part].clusterCount <=
                   (place & PolytePlaceClusterMask)) {
                ++part;
            }

            const PolyteGroupRecord& above = mesh.groups[mesh.parts[part].group];
            for (uint32 index = 0; index < group.partCount; ++index) {
                for (uint32 step = 0; step < above.partCount; ++step) {
                    CHECK(ArrivesBefore(mesh, mesh.parts[above.firstPart + step].page,
                                        mesh.parts[group.firstPart + index].page));
                }
            }
        }
    }
}

// page 표와 계층 노드가 서로 맞는지 본다.
void CheckTables(const PolyteDag& dag, const PolyteEncodedMesh& mesh, Allocator& allocator) {
    CHECK(mesh.rootPageCount >= 1 && mesh.rootPageCount <= mesh.pages.Size());
    for (uint32 number = 0; number < mesh.pages.Size(); ++number) {
        const PolyteEncodedPage& page = mesh.pages[number];
        CHECK(page.wordCount <= (number < mesh.rootPageCount ? layout::PolyteRootPageWords
                                                             : layout::PolyteStreamingPageWords));
        for (uint32 index = 0; index < page.dependencyCount; ++index) {
            const uint32 needed = mesh.pageDependencies[page.firstDependency + index];
            CHECK(needed < number && needed >= mesh.rootPageCount);
        }

        uint32 clusters = 0;
        for (uint32 index = 0; index < page.partCount; ++index) {
            const PolytePartRecord& part = mesh.parts[page.firstPart + index];
            CHECK(part.page == number && part.firstCluster == clusters);
            clusters += part.clusterCount;
        }

        CHECK(clusters == page.clusterCount);
    }

    for (const PolyteGroupRecord& group : mesh.groups) {
        for (uint32 index = 0; index < group.partCount; ++index) {
            const PolytePartRecord& part = mesh.parts[group.firstPart + index];
            CHECK(part.page == mesh.parts[group.firstPart].page + index);
        }
    }

    CheckParentGroups(mesh);

    // 뿌리에서 내려가며 칸의 값이 아래 것을 덮는지 본다.
    const uint32 nodes = static_cast<uint32>(mesh.hierarchyWords.Size() / layout::PolyteNodeWords);
    Array<uint32> seen(allocator);
    REQUIRE(seen.TryResize(mesh.parts.Size()));
    uint32 reached = 0;
    uint32 next = 1;
    for (uint32 node = 0; node < nodes; ++node) {
        const uint32* words = mesh.hierarchyWords.Data() + node * layout::PolyteNodeWords;
        for (uint32 slot = 0; slot < layout::PolyteNodeChildren; ++slot) {
            const uint32* info =
                words + layout::PolyteNodeChildInfo + slot * layout::PolyteNodeChildInfoWords;
            const uint32* box = words + layout::PolyteNodeBoxCenter + slot * 4;
            const uint32* reach = words + layout::PolyteNodeBoxExtent + slot * 4;
            if ((info[1] & layout::PolyteNodeInterior) != 0) {
                CHECK(reach[3] == next);
                ++next;
                const uint32* child =
                    mesh.hierarchyWords.Data() + reach[3] * layout::PolyteNodeWords;
                float lowest = platform::PlatformMath::Infinity<float>();
                float highest = 0.0f;
                for (uint32 inner = 0; inner < layout::PolyteNodeChildren; ++inner) {
                    if (child[layout::PolyteNodeChildInfo +
                              inner * layout::PolyteNodeChildInfoWords + 1] == 0) {
                        continue;
                    }

                    const uint32* innerBox = child + layout::PolyteNodeBoxCenter + inner * 4;
                    const uint32* innerReach = child + layout::PolyteNodeBoxExtent + inner * 4;
                    const uint32* innerSphere = child + layout::PolyteNodeLodSphere + inner * 4;
                    const uint32* sphere = words + layout::PolyteNodeLodSphere + slot * 4;
                    double distance = 0.0;
                    for (uint32 axis = 0; axis < 3; ++axis) {
                        const double apart =
                            static_cast<double>(WordFloat(innerBox[axis])) - WordFloat(box[axis]);
                        // 상자를 두 번 올렸으므로 몇 ulp는 넘을 수 있다.
                        CHECK(math::Abs(apart) + WordFloat(innerReach[axis]) <=
                              WordFloat(reach[axis]) * 1.000001 + 1.0e-4);
                        const double offset = static_cast<double>(WordFloat(innerSphere[axis])) -
                                              WordFloat(sphere[axis]);
                        distance += offset * offset;
                    }

                    CHECK(platform::PlatformMath::Sqrt(distance) + WordFloat(innerSphere[3]) <=
                          WordFloat(sphere[3]));
                    lowest = math::Min(lowest, HalfFloat(innerBox[3] & 0xffffu));
                    highest = math::Max(highest, HalfFloat(innerBox[3] >> 16));
                }

                CHECK(HalfFloat(box[3] & 0xffffu) == lowest);
                CHECK(HalfFloat(box[3] >> 16) == highest);
            } else if ((info[1] & layout::PolyteNodeLeaf) != 0) {
                CHECK(reach[3] == layout::PolyteNodeNotLoaded);
                uint32 found = ~0u;
                for (uint32 part = 0; part < mesh.parts.Size(); ++part) {
                    found = mesh.parts[part].hierarchySlot == node * 4 + slot ? part : found;
                }

                REQUIRE(found != ~0u);
                const PolytePartRecord& part = mesh.parts[found];
                const PolyteGroupRecord& group = mesh.groups[part.group];
                CHECK(seen[found]++ == 0);
                ++reached;
                CHECK((info[1] & layout::PolyteNodeClusterCountMask) == part.clusterCount);
                CHECK((info[0] & layout::PolyteNodePageMask) == mesh.parts[group.firstPart].page);
                CHECK(info[0] >> layout::PolyteNodePageCountShift == group.partCount);
                const PolyteClusterGroup& source = dag.groups[part.group];
                CHECK(HalfFloat(box[3] >> 16) >= source.parentLodError || !source.root);
                CHECK((HalfFloat(box[3] >> 16) == platform::PlatformMath::Infinity<float>()) ==
                      source.root);
                // 대신 그릴 부모가 없는 묶음은 늘 올라와 있다.
                CHECK(!source.root || part.page < mesh.rootPageCount);
                bool finest = false;
                for (const uint32 child : dag.Children(source)) {
                    finest = finest || dag.set.clusters[child].generatingGroup == PolyteNoGroup;
                }

                // 더 자세한 것이 없는 cluster는 오차로 거르지 않는다.
                CHECK((group.partCount == 1 && finest) == ((box[3] & 0xffffu) == 0) ||
                      group.partCount != 1);
            } else {
                CHECK(info[1] == 0);
            }
        }
    }

    CHECK(next == nodes);
    CHECK(reached == mesh.parts.Size());
}

// 앞의 page 몇 개만 올라온 상태에서 셰이더와 같은 규칙으로 고른 삼각형이다.
struct Walk {
    explicit Walk(Allocator& allocator) noexcept : corners(allocator) {
    }

    Array<Vec3> corners;
    float worstError = 0.0f;
};

double PixelError(const Vec3d& eye, double pixelsPerUnit, const uint32* sphere,
                  float error) noexcept {
    if (error == platform::PlatformMath::Infinity<float>()) {
        return platform::PlatformMath::Infinity<double>();
    }

    const Vec3d center(WordFloat(sphere[0]), WordFloat(sphere[1]), WordFloat(sphere[2]));
    const double distance = (center - eye).Length() - WordFloat(sphere[3]);
    return error * pixelsPerUnit / math::Max(distance, 1.0);
}

void WalkHierarchy(const PolyteEncodedMesh& mesh, uint32 loadedPages, const Vec3d& eye,
                   double pixelsPerUnit, Allocator& allocator, Walk& out) {
    // 조각이 모두 올라온 묶음의 부모는 잎이 아니다.
    Array<uint32> refined(allocator);
    Array<uint32> groupLoaded(allocator);
    REQUIRE(groupLoaded.TryResize(mesh.groups.Size()));
    for (usize number = 0; number < mesh.groups.Size(); ++number) {
        const PolyteGroupRecord& group = mesh.groups[number];
        bool loaded = true;
        for (uint32 part = 0; part < group.partCount; ++part) {
            loaded = loaded && mesh.parts[group.firstPart + part].page < loadedPages;
        }

        groupLoaded[number] = loaded ? 1 : 0;
        for (uint32 parent = 0; loaded && parent < group.parentCount; ++parent) {
            REQUIRE(refined.TryPushBack(mesh.groupParents[group.firstParent + parent]));
        }
    }

    algo::Sort(refined.View());
    const auto isRefined = [&](uint32 place) noexcept {
        usize low = 0;
        usize high = refined.Size();
        while (low < high) {
            const usize middle = (low + high) / 2;
            if (refined[middle] < place) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }

        return low < refined.Size() && refined[low] == place;
    };

    Array<uint32> stack(allocator);
    REQUIRE(stack.TryPushBack(0u));
    while (!stack.IsEmpty()) {
        const uint32 node = stack.Last();
        REQUIRE(stack.TryPopBack());
        const uint32* words = mesh.hierarchyWords.Data() + node * layout::PolyteNodeWords;
        for (uint32 slot = 0; slot < layout::PolyteNodeChildren; ++slot) {
            const uint32* info =
                words + layout::PolyteNodeChildInfo + slot * layout::PolyteNodeChildInfoWords;
            const uint32* sphere = words + layout::PolyteNodeLodSphere + slot * 4;
            const float parentError =
                HalfFloat(words[layout::PolyteNodeBoxCenter + slot * 4 + 3] >> 16);
            if (info[1] == 0 || PixelError(eye, pixelsPerUnit, sphere, parentError) <= 1.0) {
                continue;
            }

            if ((info[1] & layout::PolyteNodeInterior) != 0) {
                REQUIRE(stack.TryPushBack(words[layout::PolyteNodeBoxExtent + slot * 4 + 3]));
                continue;
            }

            const PolytePartRecord* found = nullptr;
            for (const PolytePartRecord& part : mesh.parts) {
                found = part.hierarchySlot == node * 4 + slot ? &part : found;
            }

            REQUIRE(found != nullptr);
            if (groupLoaded[found->group] == 0) {
                continue;
            }

            const PolyteEncodedPage& page = mesh.pages[found->page];
            const Span<const uint32> pageWords = mesh.PageWords(page);
            auto opened = PolytePageView::Open(pageWords, 65536);
            REQUIRE(opened);
            for (uint32 step = 0; step < found->clusterCount; ++step) {
                const uint32 index = found->firstCluster + step;
                const PolytePageCluster cluster = opened.Value().Cluster(index);
                const uint32* header = pageWords.Data() + layout::PolytePageHeaderWords +
                                       index * layout::PolyteClusterWords;
                const bool leaf =
                    cluster.finest || !isRefined((found->page << PolytePlacePageShift) | index);
                if (!leaf && PixelError(eye, pixelsPerUnit, header + layout::PolyteClusterLodSphere,
                                        cluster.lodError) > 1.0) {
                    continue;
                }

                out.worstError = math::Max(out.worstError, cluster.lodError);
                for (uint32 triangle = 0; triangle < cluster.triangleCount; ++triangle) {
                    uint32 vertices[3] = {};
                    opened.Value().Triangle(cluster, triangle, vertices);
                    for (const uint32 vertex : vertices) {
                        REQUIRE(out.corners.TryPushBack(opened.Value().Position(cluster, vertex)));
                    }
                }
            }
        }
    }
}

// 이웃이 없는 모서리 수다. 격자에서 길이가 0이 된 모서리는 세지 않는다.
uint32 OpenEdges(const Array<Vec3>& corners, Allocator& allocator) {
    Array<uint32> places(allocator);
    CHECK(places.TryResize(corners.Size()));
    CHECK(FindSharedPositions(corners.View(), places.View()));
    // 방향을 뺀 모서리마다 +1과 −1을 더해 0이면 짝이 맞는다.
    struct Edge {
        uint64 key = 0;
        int32 direction = 0;
    };

    Array<Edge> edges(allocator);
    for (usize first = 0; first < places.Size(); first += 3) {
        for (usize corner = 0; corner < 3; ++corner) {
            const uint64 from = places[first + corner];
            const uint64 to = places[first + (corner + 1) % 3];
            if (from != to) {
                CHECK(edges.TryPushBack(from < to ? Edge{from << 32 | to, 1}
                                                  : Edge{to << 32 | from, -1}));
            }
        }
    }

    algo::Sort(edges.View(), [](const Edge& a, const Edge& b) noexcept { return a.key < b.key; });
    uint32 open = 0;
    for (usize begin = 0; begin < edges.Size();) {
        int32 total = 0;
        usize end = begin;
        for (; end < edges.Size() && edges[end].key == edges[begin].key; ++end) {
            total += edges[end].direction;
        }

        open += total != 0 ? 1 : 0;
        begin = end;
    }

    return open;
}

bool SameMesh(const PolyteEncodedMesh& a, const PolyteEncodedMesh& b) noexcept {
    const auto same = [](const auto& left, const auto& right) noexcept {
        return left.Size() == right.Size() &&
               platform::MemoryEquals(left.Data(), right.Data(),
                                      left.Size() * sizeof(*left.Data()));
    };
    return same(a.pageWords, b.pageWords) && same(a.pages, b.pages) &&
           same(a.pageDependencies, b.pageDependencies) && same(a.parts, b.parts) &&
           same(a.groups, b.groups) && same(a.groupParents, b.groupParents) &&
           same(a.hierarchyWords, b.hierarchyWords) && a.hierarchyDepth == b.hierarchyDepth;
}

} // namespace

TEST(PolyteEncode_RestoresEveryTriangle) {
    SystemAllocator allocator;
    for (uint32 shape = 0; shape < 4; ++shape) {
        TestMesh mesh(allocator);
        if (shape == 0) {
            MakeSphere(mesh, 80, 160, 5);
        } else if (shape == 1) {
            MakeTorus(mesh, 60, 90);
        } else if (shape == 2) {
            MakeSectionBox(mesh, 24);
        } else {
            MakeCards(mesh, 1500);
        }

        if (shape == 0) {
            REQUIRE(mesh.colors.TryResize(mesh.positions.Size()));
            for (usize index = 0; index < mesh.positions.Size(); ++index) {
                const Vec3 unit = mesh.positions[index] * 0.01f;
                mesh.colors[index] = Vec4(unit.x * 0.5f + 0.5f, unit.y * 2.0f, 0.25f, unit.z);
            }
        }

        PolyteDag dag(allocator);
        REQUIRE(BuildPolyteDag(mesh.Input(), dag));
        PolyteEncodedMesh encoded(allocator);
        REQUIRE(EncodePolyteDag(dag, PolyteEncodeSettings{}, encoded));
        CHECK(encoded.format == dag.set.format);
        CHECK(encoded.normalBits == 8 && encoded.tangentBits == 0);
        CheckRoundTrip(dag, encoded, allocator);
        CheckTables(dag, encoded, allocator);
    }
}

TEST(PolyteEncode_StoresTangents) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    MakeSphere(mesh, 24, 48);
    Array<Vec3> tangents(allocator);
    Array<float> signs(allocator);
    for (const Vec3& normal : mesh.normals) {
        const Vec3 across(-normal.y, normal.x, 0.0f);
        const float length = across.Length();
        REQUIRE(tangents.TryPushBack(length > 1.0e-4f ? across * (1.0f / length)
                                                      : Vec3(1.0f, 0.0f, 0.0f)));
        REQUIRE(signs.TryPushBack(normal.x < 0.0f ? -1.0f : 1.0f));
    }

    PolyteDagInput input = mesh.Input();
    input.vertices.tangents = tangents.View();
    input.vertices.binormalSigns = signs.View();
    input.explicitTangents = true;
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteDag(input, dag));
    PolyteEncodeSettings settings;
    settings.normalPrecision = 12;
    settings.tangentPrecision = 10;
    PolyteEncodedMesh encoded(allocator);
    REQUIRE(EncodePolyteDag(dag, settings, encoded));
    CHECK(encoded.normalBits == 12 && encoded.tangentBits == 10);
    uint32 checked = 0;
    for (const PolyteEncodedPage& page : encoded.pages) {
        auto view = PolytePageView::Open(encoded.PageWords(page), 1);
        REQUIRE(view);
        for (uint32 index = 0; index < page.clusterCount; ++index) {
            const PolytePageCluster cluster = view.Value().Cluster(index);
            CHECK(cluster.tangents);
            for (uint32 vertex = 0; cluster.finest && vertex < cluster.vertexCount; ++vertex) {
                const PolytePageVertex values = view.Value().Attributes(cluster, vertex);
                const Vec3 flat(-values.normal.y, values.normal.x, 0.0f);
                if (flat.Length() < 0.1f || math::Abs(values.normal.x) < 0.01f) {
                    continue;
                }

                CHECK((flat * (1.0f / flat.Length()) - values.tangent).Length() < 0.01f);
                CHECK(values.binormalSign == (values.normal.x < 0.0f ? -1.0f : 1.0f));
                ++checked;
            }
        }
    }

    CHECK(checked > 500);
}

TEST(PolyteEncode_StaysWatertightWhileLoading) {
    SystemAllocator allocator;
    TestMesh sphere(allocator);
    MakeSphere(sphere, 120, 240, 2);
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteDag(sphere.Input(), dag));
    PolyteEncodedMesh encoded(allocator);
    REQUIRE(EncodePolyteDag(dag, PolyteEncodeSettings{}, encoded));
    REQUIRE(encoded.pages.Size() >= 4);
    CheckTables(dag, encoded, allocator);

    constexpr double Distances[] = {130.0, 400.0, 5000.0};
    usize fewest = ~usize{0};
    usize most = 0;
    for (uint32 loaded = encoded.rootPageCount; loaded <= encoded.pages.Size(); ++loaded) {
        for (const double distance : Distances) {
            Walk walk(allocator);
            WalkHierarchy(encoded, loaded, Vec3d(distance, distance * 0.3, -distance * 0.2), 1000.0,
                          allocator, walk);
            CHECK(!walk.corners.IsEmpty());
            CHECK(OpenEdges(walk.corners, allocator) == 0);
            fewest = math::Min(fewest, walk.corners.Size());
            most = math::Max(most, walk.corners.Size());
        }
    }

    CHECK(most > fewest * 20);
}

TEST(PolyteEncode_WalkMatchesTheReferenceCut) {
    SystemAllocator allocator;
    TestMesh torus(allocator);
    MakeTorus(torus, 80, 120);
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteDag(torus.Input(), dag));
    PolyteEncodedMesh encoded(allocator);
    REQUIRE(EncodePolyteDag(dag, PolyteEncodeSettings{}, encoded));
    constexpr double Distances[] = {200.0, 700.0, 3000.0, 30000.0};
    for (const double distance : Distances) {
        PolyteCutView view;
        view.eye = Vec3d(distance, 0.0, distance * 0.5);
        view.pixelsPerUnit = 1000.0;
        PolyteCut cut(allocator);
        REQUIRE(SelectPolyteCut(dag, view, cut));
        Walk walk(allocator);
        WalkHierarchy(encoded, static_cast<uint32>(encoded.pages.Size()), view.eye,
                      view.pixelsPerUnit, allocator, walk);
        // 오차를 half로 올려 적으므로 경계에 있는 묶음은 다를 수 있다.
        const double wanted = cut.triangleCount;
        const double found = static_cast<double>(walk.corners.Size() / 3);
        CHECK(found >= wanted * 0.95 && found <= wanted * 1.05);
    }
}

TEST(PolyteEncode_ChoosesThePositionGrid) {
    SystemAllocator allocator;
    int32 chosen = 0;
    const auto encode = [&](int32 requested, float scale) {
        PolyteDag scaled(allocator);
        TestMesh copy(allocator);
        MakeSphere(copy, 40, 80);
        for (Vec3& position : copy.positions) {
            position *= scale;
        }

        REQUIRE(BuildPolyteDag(copy.Input(), scaled));
        PolyteEncodeSettings settings;
        settings.positionPrecision = requested;
        PolyteEncodedMesh encoded(allocator);
        REQUIRE(EncodePolyteDag(scaled, settings, encoded));
        CheckRoundTrip(scaled, encoded, allocator);
        chosen = encoded.positionPrecision;
    };
    const auto precision = [&](int32 requested, float scale) {
        encode(requested, scale);
        return chosen;
    };

    // 메시가 여덟 배 작아지면 격자도 여덟 배 촘촘해진다.
    const int32 automatic = precision(PolyteAutoPositionPrecision, 0.125f);
    CHECK(automatic > 4);
    CHECK(precision(PolyteAutoPositionPrecision, 0.015625f) == automatic + 3);
    // 큰 메시도 자동은 1/16 cm보다 거칠지 않다.
    CHECK(precision(PolyteAutoPositionPrecision, 64.0f) == 4);
    CHECK(precision(-2, 1.0f) == -2);
    CHECK(precision(-100, 1.0f) == -20);
    // 축마다 21 bit를 넘으므로 낮춘다.
    const int32 lowered = precision(43, 1.0f);
    CHECK(lowered < 20 && lowered > 10);
}

TEST(PolyteEncode_UsesTheSectionTable) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    MakeSectionBox(mesh, 2);
    // 면 여섯이 한 cluster에 들고 섹션 번호가 10 bit를 넘는다.
    for (uint16& section : mesh.sections) {
        section = static_cast<uint16>(section * 500 + 900);
    }

    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteDag(mesh.Input(), dag));
    REQUIRE(dag.set.clusters.Size() == 1);
    PolyteEncodedMesh encoded(allocator);
    REQUIRE(EncodePolyteDag(dag, PolyteEncodeSettings{}, encoded));
    CheckRoundTrip(dag, encoded, allocator);
    CheckTables(dag, encoded, allocator);
    CHECK(encoded.hierarchyDepth == 1);
    CHECK(encoded.hierarchyWords.Size() == layout::PolyteNodeWords);
    auto view = PolytePageView::Open(encoded.PageWords(encoded.pages[0]), 900 + 500 * 5 + 1);
    REQUIRE(view);
    CHECK(view.Value().Cluster(0).sectionRangeCount == 6);
    CHECK(view.Value().SectionRange(0, 5).section == 900 + 500 * 5);
    // 섹션 수가 모자라면 거절한다.
    auto refused = PolytePageView::Open(encoded.PageWords(encoded.pages[0]), 900 + 500 * 5);
    CHECK(!refused && refused.Error() == ErrorCode::CorruptData);
}

// 삼각형 묶음은 섹션 구간의 수만 보고 머리나 표에 적는다. 섹션 번호가 커서 섹션 표를 쓰는
// cluster도 구간이 적으면 머리에 적는다.
TEST(PolyteEncode_StoresTriangleBatches) {
    SystemAllocator allocator;
    for (uint32 shape = 0; shape < 3; ++shape) {
        TestMesh mesh(allocator);
        if (shape == 2) {
            MakeSectionBox(mesh, 2);
        } else {
            MakeCards(mesh, 64);
            REQUIRE(mesh.sections.TryResize(mesh.indices.Size() / 3));
            for (uint16& section : mesh.sections) {
                section = shape == 0 ? uint16{0} : uint16{2000};
            }
        }

        PolyteDag dag(allocator);
        REQUIRE(BuildPolyteDag(mesh.Input(), dag));
        PolyteEncodedMesh encoded(allocator);
        REQUIRE(EncodePolyteDag(dag, PolyteEncodeSettings{}, encoded));
        CheckRoundTrip(dag, encoded, allocator);
        const PolyteEncodedPage& page = encoded.pages[0];
        Array<uint32> words(allocator);
        REQUIRE(words.TryAppend(encoded.PageWords(page)));
        auto opened = PolytePageView::Open(words.View(), 2001);
        REQUIRE(opened);
        const uint32 ranges = opened.Value().Cluster(0).sectionRangeCount;
        const uint32 header = layout::PolytePageHeaderWords;
        const bool table =
            (words[header + layout::PolyteClusterSectionWord] & layout::PolyteSectionTable) != 0;
        CHECK(ranges == (shape == 2 ? 6u : 1u) && table == (shape != 0));
        // 카드는 정점 넷에 삼각형 둘이라 묶음 하나에 여덟 장이 든다.
        CHECK(shape == 2 || opened.Value().Batch(0, 0, 0).triangleCount == 16);

        // 첫 묶음의 삼각형 수를 하나 바꾸면 구간을 다 덮지 못하거나 넘친다.
        const uint32 place = shape == 2 ? words[header + layout::PolyteClusterBatchWord]
                                        : header + layout::PolyteClusterBatchWord;
        const uint32 bit =
            math::Max(ranges, layout::PolyteInlineSections) * layout::PolyteBatchCountBits;
        words[place + bit / 32] ^= 1u << (bit % 32);
        CHECK(!PolytePageView::Open(words.View(), 2001));
        words[place + bit / 32] ^= 1u << (bit % 32);
        CHECK(PolytePageView::Open(words.View(), 2001));
        // 묶음이 없는 구간도 거절한다.
        words[place] &= ~((1u << layout::PolyteBatchCountBits) - 1u);
        CHECK(!PolytePageView::Open(words.View(), 2001));
    }
}

TEST(PolyteEncode_KeepsMoreRootPages) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    MakeSphere(mesh, 120, 240);
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteDag(mesh.Input(), dag));
    constexpr uint32 Sizes[] = {0, 1, 33, 100000};
    uint32 roots[4] = {};
    for (uint32 index = 0; index < 4; ++index) {
        PolyteEncodeSettings settings;
        settings.minimumResidencyKb = Sizes[index];
        PolyteEncodedMesh encoded(allocator);
        REQUIRE(EncodePolyteDag(dag, settings, encoded));
        CheckTables(dag, encoded, allocator);
        roots[index] = encoded.rootPageCount;
        CHECK(index != 3 || encoded.rootPageCount == encoded.pages.Size());
    }

    CHECK(roots[0] == 1 && roots[1] == 1 && roots[2] == 2 && roots[3] > 4);
}

// 줄지 않은 메시는 뿌리 cluster가 한 page를 넘는다. 그래도 모두 루트 page에 든다.
TEST(PolyteEncode_KeepsEveryRootResident) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    MakeSphere(mesh, 60, 120);
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteDag(mesh.Input(), dag));
    // 가장 자세한 단계만 남기고 모두 뿌리로 만든다.
    while (dag.groups.Last().level != 0) {
        REQUIRE(dag.groups.TryPopBack());
    }

    while (dag.set.clusters.Last().generatingGroup != PolyteNoGroup) {
        REQUIRE(dag.set.clusters.TryPopBack());
    }

    for (PolyteClusterGroup& group : dag.groups) {
        group.root = true;
        group.parentCount = 0;
    }

    PolyteEncodedMesh encoded(allocator);
    REQUIRE(EncodePolyteDag(dag, PolyteEncodeSettings{}, encoded));
    CheckTables(dag, encoded, allocator);
    uint32 roots = 0;
    for (const PolyteClusterGroup& group : dag.groups) {
        roots += group.root ? group.childCount : 0;
    }

    CHECK(roots > 14);
    CHECK(encoded.rootPageCount > 1);
    // 루트만 올라와도 그릴 것이 있다.
    Walk walk(allocator);
    WalkHierarchy(encoded, encoded.rootPageCount, Vec3d(200.0, 0.0, 0.0), 1000.0, allocator, walk);
    CHECK(!walk.corners.IsEmpty());
}

TEST(PolyteEncode_BytesDoNotDependOnThreads) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    MakeSphere(mesh, 80, 160, 3);
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteDag(mesh.Input(), dag));
    PolyteEncodedMesh alone(allocator);
    REQUIRE(EncodePolyteDag(dag, PolyteEncodeSettings{}, alone));
    constexpr uint32 WorkerCounts[] = {1, 7};
    for (const uint32 workers : WorkerCounts) {
        WorkerScheduler scheduler(allocator);
        WorkerSchedulerConfig config;
        config.workerCount = workers;
        REQUIRE(scheduler.Start(config));
        PolyteEncodeSettings settings;
        settings.scheduler = &scheduler;
        settings.scratch = &allocator;
        PolyteEncodedMesh shared(allocator);
        REQUIRE(EncodePolyteDag(dag, settings, shared));
        REQUIRE(scheduler.Shutdown());
        CHECK(SameMesh(alone, shared));
    }
}

TEST(PolyteEncode_RejectsBadInput) {
    SystemAllocator allocator;
    PolyteDag empty(allocator);
    PolyteEncodedMesh encoded(allocator);
    auto refused = EncodePolyteDag(empty, PolyteEncodeSettings{}, encoded);
    CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
}

// 어떤 word를 어떻게 바꿔도 읽기가 page를 벗어나지 않는다.
TEST(PolytePageView_SurvivesCorruptWords) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    MakeSectionBox(mesh, 6);
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteDag(mesh.Input(), dag));
    PolyteEncodedMesh encoded(allocator);
    REQUIRE(EncodePolyteDag(dag, PolyteEncodeSettings{}, encoded));
    const Span<const uint32> source = encoded.PageWords(encoded.pages[0]);
    REQUIRE(PolytePageView::Open(source, 6));
    CHECK(!PolytePageView::Open(source.Slice(0, 3), 6));
    CHECK(!PolytePageView::Open(source.Slice(0, source.Size() - 1), 6));
    CHECK(!PolytePageView::Open(source, 5));

    Array<uint32> words(allocator);
    REQUIRE(words.TryAppend(source));
    render::LcgFractionStream random(7);
    uint32 rejected = 0;
    double total = 0.0;
    const uint32 headerWords =
        layout::PolytePageHeaderWords + encoded.pages[0].clusterCount * layout::PolyteClusterWords;
    for (uint32 round = 0; round < 4000; ++round) {
        const uint32 limit = round % 4 == 0 ? static_cast<uint32>(words.Size()) : headerWords;
        const uint32 at = math::Min(static_cast<uint32>(random.NextFraction() * limit), limit - 1);
        const uint32 bit = math::Min(static_cast<uint32>(random.NextFraction() * 32.0f), 31u);
        words[at] ^= 1u << bit;
        auto opened = PolytePageView::Open(words.View(), 6);
        rejected += opened ? 0 : 1;
        for (uint32 index = 0; opened && index < opened.Value().ClusterCount(); ++index) {
            const PolytePageCluster cluster = opened.Value().Cluster(index);
            for (uint32 vertex = 0; vertex < cluster.vertexCount; ++vertex) {
                total += opened.Value().Position(cluster, vertex).x;
                total += opened.Value().Attributes(cluster, vertex).normal.x;
            }
        }

        words[at] = source[at];
    }

    // 실수의 아래 bit나 표시용 값은 바뀌어도 받아들인다.
    CHECK(rejected > 300 && rejected < 4000);
    CHECK(total == total);
}

TEST(PolyteWindowOrder_RepeatsVerticesOutsideTheWindow) {
    // 멀리 떨어진 정점끼리 이은 삼각형이라 순서만 바꿔서는 창에 들지 않는다.
    constexpr uint32 Triangles = 128;
    uint8 corners[Triangles * 3] = {};
    uint16 sections[Triangles] = {};
    uint8 chosen[Triangles] = {};
    render::LcgFractionStream random(11);
    for (uint32 index = 0; index < Triangles; ++index) {
        chosen[index] = static_cast<uint8>(index);
        sections[index] = index < 50 ? 0 : 1;
        for (uint32 corner = 0; corner < 3; ++corner) {
            // 꼭짓점 셋이 서로 다르게 구간을 나눈다.
            const uint32 place = math::Min(static_cast<uint32>(random.NextFraction() * 80.0f), 79u);
            corners[index * 3 + corner] = static_cast<uint8>(corner * 80 + place);
        }
    }

    polyte_build::WindowOrder order;
    polyte_build::OrderForWindow(Span<const uint8>(corners, Triangles * 3),
                                 Span<const uint16>(sections, Triangles),
                                 Span<const uint8>(chosen, Triangles), order);
    CHECK(order.triangleCount == Triangles);
    CHECK(order.vertexCount > 256 && order.vertexCount <= Triangles * 3);
    bool placed[Triangles] = {};
    uint32 newest = 0;
    for (uint32 index = 0; index < Triangles; ++index) {
        const uint32 source = order.sources[index];
        CHECK(!placed[source]);
        placed[source] = true;
        CHECK(sections[source] == (index < 50 ? 0 : 1));
        for (uint32 corner = 0; corner < 3; ++corner) {
            const uint32 vertex = order.corners[index][corner];
            CHECK(vertex <= newest + 1);
            newest = math::Max(newest, vertex);
        }

        for (uint32 corner = 0; corner < 3; ++corner) {
            const uint32 vertex = order.corners[index][corner];
            CHECK(newest - vertex < layout::PolyteVertexWindow);
            CHECK(order.vertices[vertex] == corners[source * 3 + corner]);
        }
    }
}
} // namespace polyte_encode_tests_file
