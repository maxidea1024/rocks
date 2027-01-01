#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <PolyteBuild/PolyteAssembly.h>
#include <PolyteBuild/PolyteCut.h>
#include <PolyteBuild/PolyteEncode.h>
#include <PolyteData/PolytePageView.h>
#include <PolyteData/PolyteTables.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "../../../../Shaders/Shared/PolyteLayout.h"
#include "../Private/PolytePlacement.h"
#include "PolyteAssemblyTestData.h"
#include "PolyteTestMeshes.h"

// 조립 메시를 page와 표로 바꾸고 다시 읽는 시험이다(Docs/Design/Polyte 11.4절).
using namespace rocks;
using namespace rocks::polyte_test;

namespace polyte_assembly_encode_tests_file {
namespace {

namespace layout = polyte_layout;
using polyte_build::Placement;

float WordFloat(uint32 word) noexcept {
    return platform::BitCast<float>(word);
}

float HalfFloat(uint32 half) noexcept {
    return half == layout::PolyteInfiniteError
               ? platform::PlatformMath::Infinity<float>()
               : platform::PlatformMath::HalfToFloat(static_cast<uint16>(half));
}

uint32 HighestSection(const PolyteDag& dag) noexcept {
    uint32 highest = 0;
    for (const uint16 section : dag.set.triangleSections) {
        highest = math::Max(highest, static_cast<uint32>(section));
    }

    return highest;
}

// 노드 칸 하나를 푼 것이다.
struct Slot {
    Slot(const PolyteEncodedMesh& mesh, uint32 node, uint32 slot) noexcept
        : words(mesh.hierarchyWords.Data() + usize{node} * layout::PolyteNodeWords),
          info(words + layout::PolyteNodeChildInfo + slot * layout::PolyteNodeChildInfoWords),
          sphere(words + layout::PolyteNodeLodSphere + slot * 4),
          center(words + layout::PolyteNodeBoxCenter + slot * 4),
          extent(words + layout::PolyteNodeBoxExtent + slot * 4) {
    }

    bool IsEmpty() const noexcept {
        return info[1] == 0;
    }

    bool IsLeaf() const noexcept {
        return (info[1] & layout::PolyteNodeLeaf) != 0;
    }

    bool IsGate() const noexcept {
        return (info[1] & layout::PolyteNodeGate) != 0;
    }

    uint32 Reference() const noexcept {
        return extent[3];
    }

    float ParentError() const noexcept {
        return HalfFloat(center[3] >> 16);
    }

    // slack은 상자를 가운데와 반지름으로 적으며 생기는 오차다.
    bool Holds(const Vec3d& point, double slack) const noexcept {
        const double places[] = {point.x, point.y, point.z};
        for (uint32 axis = 0; axis < 3; ++axis) {
            if (math::Abs(places[axis] - WordFloat(center[axis])) >
                WordFloat(extent[axis]) + slack) {
                return false;
            }
        }

        return true;
    }

    const uint32* words;
    const uint32* info;
    const uint32* sphere;
    const uint32* center;
    const uint32* extent;
};

PolyteAttachmentRecord RecordOf(const PolyteEncodedMesh& mesh, uint32 attachment) noexcept {
    return ReadPolyteAttachment(mesh.attachmentWords.View().Slice(
        usize{attachment} * PolyteAttachmentWords, PolyteAttachmentWords));
}

bool SameVector(const Vec3& a, const Vec3& b) noexcept {
    return platform::MemoryEquals(&a, &b, sizeof(Vec3));
}

// 붙임 표와 문이 계층의 것과 같은지 본다.
void CheckAttachments(const PolyteDag& dag, const PolyteEncodedMesh& mesh, Allocator& allocator) {
    const auto count = static_cast<uint32>(dag.attachments.Size());
    REQUIRE(mesh.attachments.Size() == count && mesh.subtrees.Size() == dag.parts.Size());
    REQUIRE(mesh.attachmentWords.Size() >= usize{count} * PolyteAttachmentWords);
    Array<uint8> seen(allocator);
    REQUIRE(seen.TryResize(count));
    for (uint32 number = 0; number < count; ++number) {
        const uint32 source = mesh.attachments[number];
        REQUIRE(source < count);
        CHECK(seen[source]++ == 0);
        const PolyteAttachment& wanted = dag.attachments[source];
        const PolyteAttachmentRecord record = RecordOf(mesh, number);
        CHECK(SameVector(record.transform.axisX, wanted.transform.axisX) &&
              SameVector(record.transform.axisY, wanted.transform.axisY) &&
              SameVector(record.transform.axisZ, wanted.transform.axisZ) &&
              SameVector(record.transform.origin, wanted.transform.origin));
        const Placement placement(wanted.transform);
        CHECK(record.part == wanted.part && record.stretch == placement.Stretch() &&
              record.mirrored == placement.IsMirrored());
    }

    uint32 next = 0;
    for (uint32 number = 0; number < dag.groups.Size(); ++number) {
        const PolyteClusterGroup& source = dag.groups[number];
        const PolyteGroupRecord& group = mesh.groups[number];
        REQUIRE((group.gateSlot != PolyteNoGate) == (source.attachmentCount != 0));
        if (group.gateSlot == PolyteNoGate) {
            continue;
        }

        const Slot gate(mesh, group.gateSlot / 4, group.gateSlot % 4);
        CHECK(gate.IsGate() && !gate.IsLeaf() && gate.info[3] == 0);
        CHECK(gate.Reference() == layout::PolyteNodeNotLoaded);
        CHECK((gate.info[0] & layout::PolyteNodePageMask) == mesh.parts[group.firstPart].page &&
              gate.info[0] >> layout::PolyteNodePageCountShift == group.partCount);
        // 부모 cluster가 보는 값과 같아야 판정이 정확히 반대가 된다.
        CHECK(WordFloat(gate.sphere[0]) == source.lodSphere.center.x &&
              WordFloat(gate.sphere[1]) == source.lodSphere.center.y &&
              WordFloat(gate.sphere[2]) == source.lodSphere.center.z &&
              WordFloat(gate.sphere[3]) == source.lodSphere.radius);
        CHECK(source.root ? gate.ParentError() == platform::PlatformMath::Infinity<float>()
                          : gate.ParentError() >= source.parentLodError);
        CHECK((gate.center[3] & 0xffffu) == 0);

        // cluster가 없는 묶음의 조각은 문을 가리킨다.
        const PolytePartRecord& part = mesh.parts[group.firstPart];
        CHECK((part.clusterCount == 0) == (source.childCount == 0));
        CHECK((part.hierarchySlot == group.gateSlot) == (part.clusterCount == 0));

        // 문 아래에는 이 묶음의 붙임이 모두 있고 다른 것은 없다.
        uint32 end = group.gateChild + 1;
        const uint32 before = next;
        for (uint32 node = group.gateChild; node < end; ++node) {
            for (uint32 index = 0; index < layout::PolyteNodeChildren; ++index) {
                const Slot slot(mesh, node, index);
                if (slot.IsEmpty()) {
                    continue;
                }

                CHECK(slot.info[1] == layout::PolyteNodeInterior);
                CHECK(slot.center[3] == gate.center[3]);
                if (slot.info[3] == 0) {
                    CHECK(slot.Reference() == end);
                    ++end;
                    continue;
                }

                CHECK(slot.info[3] == ++next);
                const uint32 attachment = slot.info[3] - 1;
                CHECK(dag.attachments[mesh.attachments[attachment]].group == number);
                CHECK(slot.Reference() == mesh.subtrees[RecordOf(mesh, attachment).part].firstNode);
            }
        }

        CHECK(next - before == source.attachmentCount);
    }

    CHECK(next == count);
}

// 풀어 놓은 cluster와, 그것을 찾는 표다.
struct DecodedMesh {
    explicit DecodedMesh(Allocator& allocator) noexcept : partOfSlot(allocator) {
    }

    void Build(const PolyteEncodedMesh& encoded) {
        mesh = &encoded;
        REQUIRE(partOfSlot.TryResize(encoded.hierarchyWords.Size() / layout::PolyteNodeWords *
                                     layout::PolyteNodeChildren));
        for (uint32 number = 0; number < encoded.parts.Size(); ++number) {
            if (encoded.parts[number].clusterCount != 0) {
                partOfSlot[encoded.parts[number].hierarchySlot] = number + 1;
            }
        }
    }

    PolytePageView Page(uint32 page) const {
        return PolytePageView::Open(mesh->PageWords(mesh->pages[page]), 65536, mesh->boneCount,
                                    true)
            .Value();
    }

    const PolyteEncodedMesh* mesh = nullptr;
    // 칸마다 조각 번호 + 1이다.
    Array<uint32> partOfSlot;
};

// 셰이더와 같은 규칙으로 고른다. loaded는 page마다 올라왔는지다.
struct View {
    Vec3d eye{};
    double pixelsPerUnit = 1000.0;
    double maxPixelError = 1.0;

    bool IsFine(const PolyteSphere& sphere, float error, const Placement& placement,
                bool placed) const noexcept {
        if (error == platform::PlatformMath::Infinity<float>()) {
            return false;
        }

        const PolyteSphere moved = placed ? placement.Sphere(sphere) : sphere;
        const double size = placed ? static_cast<double>(placement.Length(error)) : error;
        const double distance = (Vec3d(moved.center) - eye).Length() - moved.radius;
        return size * pixelsPerUnit / math::Max(distance, 1.0) <= maxPixelError;
    }
};

struct WalkResult {
    uint64 triangles = 0;
    uint32 clusters = 0;
    uint32 attached = 0;
    uint32 voxels = 0;
};

WalkResult Walk(const DecodedMesh& decoded, const Array<uint8>& loaded, const View& view,
                EncodedCover& cover, Allocator& allocator) {
    const PolyteEncodedMesh& mesh = *decoded.mesh;
    WalkResult result;
    Array<uint8> open(allocator);
    Array<uint32> refined(allocator);
    CHECK(open.TryResize(mesh.groups.Size()));
    for (usize number = 0; number < mesh.groups.Size(); ++number) {
        const PolyteGroupRecord& group = mesh.groups[number];
        open[number] = 1;
        for (uint32 part = 0; part < group.partCount; ++part) {
            open[number] =
                open[number] != 0 && loaded[mesh.parts[group.firstPart + part].page] != 0 ? 1 : 0;
        }

        for (uint32 parent = 0; open[number] != 0 && parent < group.parentCount; ++parent) {
            CHECK(refined.TryPushBack(mesh.groupParents[group.firstParent + parent]));
        }
    }

    algo::Sort(refined.View());
    const auto isRefined = [&](uint32 place) noexcept {
        usize low = 0;
        usize high = refined.Size();
        while (low < high) {
            const usize middle = (low + high) / 2;
            low = refined[middle] < place ? middle + 1 : low;
            high = refined[middle] < place ? high : middle;
        }

        return low < refined.Size() && refined[low] == place;
    };
    // 문은 그 묶음의 page가 모두 올라왔을 때만 연다.
    Array<uint32> gateChild(allocator);
    CHECK(gateChild.TryResize(decoded.partOfSlot.Size()));
    for (usize number = 0; number < mesh.groups.Size(); ++number) {
        if (mesh.groups[number].gateSlot != PolyteNoGate && open[number] != 0) {
            gateChild[mesh.groups[number].gateSlot] = mesh.groups[number].gateChild;
        }
    }

    struct Visit {
        uint32 node = 0;
        uint32 attachment = PolyteNoAttachment;
        uint32 depth = 1;
    };

    Array<Visit> stack(allocator);
    CHECK(stack.TryPushBack(Visit{}));
    while (!stack.IsEmpty()) {
        const Visit visit = stack.Last();
        CHECK(stack.TryPopBack());
        CHECK(visit.depth <= mesh.hierarchyDepth);
        const bool placed = visit.attachment != PolyteNoAttachment;
        const Placement placement(placed ? RecordOf(mesh, visit.attachment).transform
                                         : PolyteAttachmentTransform{});
        for (uint32 index = 0; index < layout::PolyteNodeChildren; ++index) {
            const Slot slot(mesh, visit.node, index);
            PolyteSphere sphere;
            sphere.center = Vec3(WordFloat(slot.sphere[0]), WordFloat(slot.sphere[1]),
                                 WordFloat(slot.sphere[2]));
            sphere.radius = WordFloat(slot.sphere[3]);
            if (slot.IsEmpty() || view.IsFine(sphere, slot.ParentError(), placement, placed)) {
                continue;
            }

            const uint32 place = visit.node * layout::PolyteNodeChildren + index;
            if (slot.IsGate()) {
                if (gateChild[place] != 0) {
                    CHECK(stack.TryPushBack(
                        Visit{gateChild[place], visit.attachment, visit.depth + 1}));
                }

                continue;
            }

            if (!slot.IsLeaf()) {
                CHECK(stack.TryPushBack(
                    Visit{slot.Reference(), slot.info[3] != 0 ? slot.info[3] - 1 : visit.attachment,
                          visit.depth + 1}));
                continue;
            }

            const PolytePartRecord& part = mesh.parts[decoded.partOfSlot[place] - 1];
            if (open[part.group] == 0) {
                continue;
            }

            const PolytePageView page = decoded.Page(part.page);
            for (uint32 step = 0; step < part.clusterCount; ++step) {
                const uint32 number = part.firstCluster + step;
                const PolytePageCluster cluster = page.Cluster(number);
                PolyteSphere own;
                own.center = cluster.lodCenter;
                own.radius = cluster.lodRadius;
                const bool leaf =
                    cluster.finest || !isRefined((part.page << PolytePlacePageShift) | number);
                if (!leaf && !view.IsFine(own, cluster.lodError, placement, placed)) {
                    continue;
                }

                cover.Draw(part.page, number, visit.attachment);
                result.triangles += cluster.triangleCount;
                result.voxels += cluster.brickCount != 0 ? 1 : 0;
                result.attached += placed ? 1 : 0;
            }
        }
    }

    result.clusters = cover.CheckAndClear();
    return result;
}

// 모든 page를 올린 것이다.
Array<uint8> AllLoaded(const PolyteEncodedMesh& mesh, Allocator& allocator) {
    Array<uint8> loaded(allocator);
    CHECK(loaded.TryResize(mesh.pages.Size()));
    for (uint8& page : loaded) {
        page = 1;
    }

    return loaded;
}

uint64 Mix(uint64 hash, uint64 value) noexcept {
    hash ^= value + 0x9e3779b97f4a7c15ull + (hash << 6) + (hash >> 2);
    hash *= 0xff51afd7ed558ccdull;
    return hash ^ (hash >> 33);
}

// 꼭짓점 셋의 자리를 도는 방향은 지키고 시작점에는 관계없이 섞는다.
uint64 MixTriangle(uint64 hash, const Vec3 (&corners)[3]) noexcept {
    uint64 places[3] = {};
    for (uint32 corner = 0; corner < 3; ++corner) {
        const float values[] = {corners[corner].x, corners[corner].y, corners[corner].z};
        for (const float value : values) {
            places[corner] =
                Mix(places[corner], platform::BitCast<uint32>(value == 0.0f ? 0.0f : value));
        }
    }

    uint32 first = places[1] < places[0] ? 1 : 0;
    first = places[2] < places[first] ? 2 : first;
    for (uint32 step = 0; step < 3; ++step) {
        hash = Mix(hash, places[(first + step) % 3]);
    }

    return hash;
}

// page를 풀어 원본의 삼각형과 견준다. 부품은 precisions에 적힌 자기 격자에 놓여 있어야 한다.
void CheckTriangles(const PolyteDag& dag, const PolyteEncodedMesh& mesh,
                    Span<const int32> precisions, Allocator& allocator) {
    Array<uint64> source(allocator);
    Array<uint64> decoded(allocator);
    for (uint32 number = 0; number < dag.set.clusters.Size(); ++number) {
        const PolyteCluster& cluster = dag.set.clusters[number];
        const uint32 part = dag.PartOfCluster(number);
        const double scale = platform::PlatformMath::Pow(
            2.0, part < precisions.Size() ? precisions[part] : mesh.positionPrecision);
        const Span<const uint8> triangles = dag.set.Triangles(cluster);
        const Span<const uint16> sections = dag.set.TriangleSections(cluster);
        for (uint32 triangle = 0; triangle < cluster.triangleCount; ++triangle) {
            Vec3 corners[3];
            for (uint32 corner = 0; corner < 3; ++corner) {
                const Vec3d place(
                    dag.set.Positions(cluster)[triangles[usize{triangle} * 3 + corner]]);
                const auto snap = [scale](double value) noexcept {
                    return static_cast<float>(platform::PlatformMath::Floor(value * scale + 0.5) /
                                              scale);
                };
                corners[corner] = Vec3(snap(place.x), snap(place.y), snap(place.z));
            }

            CHECK(source.TryPushBack(
                MixTriangle(Mix(Mix(cluster.group, cluster.level), sections[triangle]), corners)));
        }
    }

    const uint32 sectionCount = HighestSection(dag) + 1;
    for (const PolyteEncodedPage& page : mesh.pages) {
        auto opened =
            PolytePageView::Open(mesh.PageWords(page), sectionCount, mesh.boneCount, true);
        REQUIRE(opened);
        for (uint32 index = 0; index < page.clusterCount; ++index) {
            const PolytePageCluster cluster = opened.Value().Cluster(index);
            const uint32 part = dag.PartOfGroup(cluster.group);
            CHECK(cluster.brickCount != 0 ||
                  cluster.positionPrecision ==
                      (part < precisions.Size() ? precisions[part] : mesh.positionPrecision));
            for (uint32 range = 0; range < cluster.sectionRangeCount; ++range) {
                const PolyteSectionRange section = opened.Value().SectionRange(index, range);
                for (uint32 step = 0; cluster.brickCount == 0 && step < section.triangleCount;
                     ++step) {
                    uint32 vertices[3] = {};
                    opened.Value().Triangle(cluster, section.firstTriangle + step, vertices);
                    const Vec3 corners[3] = {opened.Value().Position(cluster, vertices[0]),
                                             opened.Value().Position(cluster, vertices[1]),
                                             opened.Value().Position(cluster, vertices[2])};
                    CHECK(decoded.TryPushBack(MixTriangle(
                        Mix(Mix(cluster.group, cluster.level), section.section), corners)));
                }
            }
        }
    }

    REQUIRE(source.Size() == decoded.Size());
    algo::Sort(source.View());
    algo::Sort(decoded.View());
    CHECK(platform::MemoryEquals(source.Data(), decoded.Data(), source.Size() * sizeof(uint64)));
}

// 칸의 상자는 그 아래에서 그리는 정점을 모두 담는다. 뿌리에서 붙임을 지나 내려가며 메시 공간의
// 상자와 부품 공간의 상자를 함께 본다.
void CheckBoxes(const DecodedMesh& decoded, Allocator& allocator) {
    const PolyteEncodedMesh& mesh = *decoded.mesh;
    struct Visit {
        uint32 node = 0;
        uint32 attachment = PolyteNoAttachment;
        // 지나온 칸이다(노드 × 4 + 칸). 붙임 칸까지는 메시 공간이다.
        uint32 path[PolyteMaxHierarchyDepth] = {};
        uint32 length = 0;
        uint32 inMesh = 0;
    };

    uint32 outside = 0;
    uint64 checked = 0;
    Array<Visit> stack(allocator);
    CHECK(stack.TryPushBack(Visit{}));
    while (!stack.IsEmpty()) {
        const Visit visit = stack.Last();
        CHECK(stack.TryPopBack());
        for (uint32 index = 0; index < layout::PolyteNodeChildren; ++index) {
            const Slot slot(mesh, visit.node, index);
            if (slot.IsEmpty()) {
                continue;
            }

            const uint32 place = visit.node * layout::PolyteNodeChildren + index;
            Visit next = visit;
            REQUIRE(next.length < PolyteMaxHierarchyDepth);
            next.path[next.length++] = place;
            next.inMesh += visit.attachment == PolyteNoAttachment ? 1 : 0;
            if (!slot.IsLeaf()) {
                next.node = slot.Reference();
                for (const PolyteGroupRecord& group : mesh.groups) {
                    next.node = group.gateSlot == place ? group.gateChild : next.node;
                }

                next.attachment = slot.info[3] != 0 ? slot.info[3] - 1 : visit.attachment;
                CHECK(stack.TryPushBack(next));
                continue;
            }

            const Placement placement(visit.attachment != PolyteNoAttachment
                                          ? RecordOf(mesh, visit.attachment).transform
                                          : PolyteAttachmentTransform{});
            const PolytePartRecord& part = mesh.parts[decoded.partOfSlot[place] - 1];
            const PolytePageView page = decoded.Page(part.page);
            for (uint32 step = 0; step < part.clusterCount; ++step) {
                const PolytePageCluster cluster = page.Cluster(part.firstCluster + step);
                for (uint32 vertex = 0; cluster.brickCount == 0 && vertex < cluster.vertexCount;
                     vertex += 7) {
                    const Vec3d local(page.Position(cluster, vertex));
                    const Vec3d world = placement.Point(local);
                    for (uint32 level = 0; level < next.length; ++level) {
                        const Slot above(mesh, next.path[level] / 4, next.path[level] % 4);
                        outside += above.Holds(level < next.inMesh ? world : local, 1.0e-3) ? 0 : 1;
                    }

                    ++checked;
                }
            }
        }
    }

    CHECK(outside == 0 && checked > 1000);
}

bool SameEncoding(const PolyteEncodedMesh& a, const PolyteEncodedMesh& b) noexcept {
    const auto same = [](const auto& left, const auto& right) noexcept {
        return left.Size() == right.Size() &&
               platform::MemoryEquals(left.Data(), right.Data(),
                                      left.Size() * sizeof(*left.Data()));
    };
    return same(a.pageWords, b.pageWords) && same(a.pages, b.pages) &&
           same(a.pageDependencies, b.pageDependencies) && same(a.parts, b.parts) &&
           same(a.groups, b.groups) && same(a.groupParents, b.groupParents) &&
           same(a.hierarchyWords, b.hierarchyWords) && same(a.nodeBones, b.nodeBones) &&
           same(a.subtrees, b.subtrees) && same(a.attachments, b.attachments) &&
           same(a.attachmentWords, b.attachmentWords) && a.hierarchyDepth == b.hierarchyDepth;
}

void CheckOpens(const PolyteEncodedMesh& mesh, Allocator& allocator) {
    Array<uint32> words(allocator);
    REQUIRE(AppendPolyteTables(mesh, words));
    const PolyteTableCounts counts = PolyteTableCountsOf(mesh);
    CHECK(words.Size() == counts.Words());
    auto opened = PolyteTablesView::Open(words.View(), counts);
    REQUIRE(opened);
    const PolyteTablesView& tables = opened.Value();
    CHECK(tables.HierarchyDepth() == mesh.hierarchyDepth);
    CHECK(tables.AttachmentWords().Size() == mesh.attachmentWords.Size());
    CHECK(counts.attachments == mesh.attachments.Size() && counts.subtrees == mesh.subtrees.Size());
    for (uint32 part = 0; part < counts.subtrees; ++part) {
        CHECK(tables.Subtree(part).firstNode == mesh.subtrees[part].firstNode &&
              tables.Subtree(part).depth == mesh.subtrees[part].depth);
    }

    for (uint32 number = 0; number < counts.groups; ++number) {
        CHECK(tables.Group(number).gateSlot == mesh.groups[number].gateSlot &&
              tables.Group(number).gateChild == mesh.groups[number].gateChild);
    }
}

} // namespace

TEST(PolyteAssemblyEncode_RestoresThePartsAndAttachments) {
    SystemAllocator allocator;
    TestTree tree(allocator);
    tree.Fill(60, PlacementShape::Any);
    // 부품 하나만 크게 놓는다. 그 부품의 격자만 촘촘해진다.
    PolyteAttachmentTransform& large = tree.attachments[1].transform;
    large.axisX = Vec3(6.5f, 0.0f, 0.0f);
    large.axisY = Vec3(0.0f, 5.0f, 0.0f);
    large.axisZ = Vec3(0.0f, 0.0f, -4.0f);
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteAssembly(tree.Input(), dag));
    PolyteEncodeSettings settings;
    settings.positionPrecision = 5;
    PolyteEncodedMesh encoded(allocator);
    REQUIRE(EncodePolyteDag(dag, settings, encoded));
    CheckAttachments(dag, encoded, allocator);
    CheckOpens(encoded, allocator);

    // 가장 크게 놓은 것의 격자 간격이 바탕 메시의 것보다 넓지 않은 가장 거친 격자다.
    REQUIRE(encoded.positionPrecision == 5 && dag.parts.Size() == 2);
    int32 precisions[2] = {};
    for (uint32 part = 0; part < 2; ++part) {
        double longest = 0.0;
        for (const PolyteAttachment& attachment : dag.attachments) {
            longest = attachment.part == part
                          ? math::Max(longest, static_cast<double>(attachment.stretch))
                          : longest;
        }

        precisions[part] = 5;
        while (platform::PlatformMath::Pow(2.0, 5 - precisions[part]) * longest > 1.0) {
            ++precisions[part];
        }
    }

    CHECK(precisions[0] == 6 || precisions[0] == 5);
    CHECK(precisions[1] == 8);
    CheckTriangles(dag, encoded, Span<const int32>(precisions, 2), allocator);
    DecodedMesh decoded(allocator);
    decoded.Build(encoded);
    CheckBoxes(decoded, allocator);

    // 붙임만 가진 묶음과, cluster와 붙임을 함께 가진 묶음이 둘 다 있어야 시험이 두 길을 본다.
    uint32 empty = 0;
    uint32 mixed = 0;
    for (const PolyteClusterGroup& group : dag.groups) {
        empty += group.attachmentCount != 0 && group.childCount == 0 ? 1 : 0;
        mixed += group.attachmentCount != 0 && group.childCount != 0 ? 1 : 0;
    }

    CHECK(empty > 0 && mixed > 0);
}

// 부품의 뿌리는 어느 붙임이 보여도 필요하므로 늘 올라와 있다.
TEST(PolyteAssemblyEncode_KeepsThePartRootsResident) {
    SystemAllocator allocator;
    TestTree tree(allocator);
    tree.Fill(60, PlacementShape::Any, 29);
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteAssembly(tree.Input(), dag));
    PolyteEncodedMesh encoded(allocator);
    REQUIRE(EncodePolyteDag(dag, {}, encoded));
    CHECK(encoded.rootPageCount < encoded.pages.Size());
    for (const PolytePartRecord& part : encoded.parts) {
        CHECK(!dag.groups[part.group].root || part.page < encoded.rootPageCount);
    }

    // 늘 올려 두는 page만으로도 어디서 보나 메시를 덮는다.
    DecodedMesh decoded(allocator);
    decoded.Build(encoded);
    EncodedCover cover(allocator);
    cover.Build(encoded, HighestSection(dag) + 1);
    Array<uint8> loaded(allocator);
    REQUIRE(loaded.TryResize(encoded.pages.Size()));
    for (uint32 page = 0; page < encoded.rootPageCount; ++page) {
        loaded[page] = 1;
    }

    constexpr double Distances[] = {150.0, 3000.0, 1.0e6};
    for (const double distance : Distances) {
        View view;
        view.eye = Vec3d(distance, distance * 0.3, -distance * 0.2);
        CHECK(Walk(decoded, loaded, view, cover, allocator).clusters != 0);
    }
}

TEST(PolyteAssemblyEncode_WalkMatchesTheReferenceCut) {
    SystemAllocator allocator;
    TestTree tree(allocator);
    tree.Fill(60, PlacementShape::Any, 11);
    for (uint32 round = 0; round < 2; ++round) {
        PolyteAssemblyInput input = tree.Input();
        input.mesh.voxels.enabled = round == 1;
        input.mesh.voxels.rayCount = 8;
        PolyteDag dag(allocator);
        REQUIRE(BuildPolyteAssembly(input, dag));
        PolyteEncodedMesh encoded(allocator);
        REQUIRE(EncodePolyteDag(dag, {}, encoded));
        CheckAttachments(dag, encoded, allocator);
        CheckOpens(encoded, allocator);
        DecodedMesh decoded(allocator);
        decoded.Build(encoded);
        EncodedCover cover(allocator);
        cover.Build(encoded, HighestSection(dag) + 1);
        const Array<uint8> loaded = AllLoaded(encoded, allocator);
        uint32 voxels = 0;
        uint32 attached = 0;
        uint32 joined = 0;
        constexpr double Distances[] = {150.0, 700.0, 4000.0, 15000.0, 60000.0, 1.0e7};
        for (const double distance : Distances) {
            PolyteCutView cutView;
            cutView.eye = Vec3d(distance, distance * 0.3, -distance * 0.2);
            cutView.pixelsPerUnit = 1000.0;
            PolyteCut cut(allocator);
            REQUIRE(SelectPolyteCut(dag, cutView, cut));
            View view;
            view.eye = cutView.eye;
            const WalkResult walk = Walk(decoded, loaded, view, cover, allocator);
            // 오차를 half로 올려 적으므로 경계에 있는 묶음은 다를 수 있다.
            const auto wanted = static_cast<double>(cut.triangleCount);
            const auto found = static_cast<double>(walk.triangles);
            CHECK(found >= wanted * 0.95 && found <= wanted * 1.05 + 1.0);
            voxels += walk.voxels;
            attached += walk.attached;
            joined += walk.attached == 0 ? 1 : 0;
        }

        CHECK((voxels != 0) == (round == 1));
        CHECK(attached != 0 && joined != 0);
    }
}

// page를 어떤 차례로 올려도(기대는 page가 먼저인 한) 메시를 한 번씩만 덮는다.
TEST(PolyteAssemblyEncode_CoversTheMeshWhileLoading) {
    SystemAllocator allocator;
    TestTree tree(allocator);
    tree.Fill(50, PlacementShape::Any, 19);
    // 부품도 여러 page에 걸치게 한다.
    TestMesh large(allocator);
    MakeSphere(large, 90, 180);
    tree.parts[0] = PartInputOf(large);
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteAssembly(tree.Input(), dag));
    PolyteEncodedMesh encoded(allocator);
    REQUIRE(EncodePolyteDag(dag, {}, encoded));
    REQUIRE(encoded.pages.Size() > encoded.rootPageCount + 4);
    DecodedMesh decoded(allocator);
    decoded.Build(encoded);
    EncodedCover cover(allocator);
    cover.Build(encoded, HighestSection(dag) + 1);
    RandomStream random(101);
    for (uint32 round = 0; round < 4; ++round) {
        Array<uint8> loaded(allocator);
        REQUIRE(loaded.TryResize(encoded.pages.Size()));
        for (uint32 page = 0; page < encoded.rootPageCount; ++page) {
            loaded[page] = 1;
        }

        uint64 finest = 0;
        for (usize left = encoded.pages.Size() - encoded.rootPageCount; left != 0; --left) {
            // 올릴 수 있는 page 가운데 아무것이나 고른다.
            Array<uint32> ready(allocator);
            for (uint32 number = encoded.rootPageCount; number < encoded.pages.Size(); ++number) {
                const PolyteEncodedPage& page = encoded.pages[number];
                bool can = loaded[number] == 0;
                for (uint32 index = 0; index < page.dependencyCount; ++index) {
                    can =
                        can && loaded[encoded.pageDependencies[page.firstDependency + index]] != 0;
                }

                CHECK(!can || ready.TryPushBack(number));
            }

            REQUIRE(!ready.IsEmpty());
            const float pick =
                random.NextFloatInRange(0.0f, static_cast<float>(ready.Size()) - 0.01f);
            loaded[ready[static_cast<usize>(pick)]] = 1;
            constexpr double Distances[] = {150.0, 4000.0, 40000.0};
            for (const double distance : Distances) {
                View view;
                view.eye = Vec3d(distance, distance * 0.3, -distance * 0.2);
                view.maxPixelError = distance < 200.0 ? 0.0 : 1.0;
                const WalkResult walk = Walk(decoded, loaded, view, cover, allocator);
                CHECK(distance > 200.0 || walk.triangles >= finest);
                finest = distance > 200.0 ? finest : walk.triangles;
            }
        }

        CHECK(finest == dag.leafTriangles);
    }
}

// 부품의 정점은 붙임의 본을 따르므로 page에 본의 자료가 없고, 붙임 표에 영향이 있다.
TEST(PolyteAssemblyEncode_AttachmentsCarryTheBones) {
    SystemAllocator allocator;
    TestTree tree(allocator);
    tree.Fill(30, PlacementShape::Any, 13);
    constexpr uint32 TrunkBones = 4;
    tree.FollowBones(TrunkBones, 9);
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteAssembly(tree.Input(), dag));
    PolyteEncodedMesh encoded(allocator);
    REQUIRE(EncodePolyteDag(dag, {}, encoded));
    CHECK(encoded.boneCount == TrunkBones + 10 && encoded.boneWeightBits == 8);
    CheckAttachments(dag, encoded, allocator);
    CheckOpens(encoded, allocator);
    for (const PolyteEncodedPage& page : encoded.pages) {
        auto opened = PolytePageView::Open(encoded.PageWords(page), 65536, encoded.boneCount, true);
        REQUIRE(opened);
        bool parts = false;
        for (uint32 index = 0; index < page.clusterCount; ++index) {
            const PolytePageCluster cluster = opened.Value().Cluster(index);
            const bool part = dag.PartOfGroup(cluster.group) < dag.parts.Size();
            CHECK((cluster.influences == 0) == part && (!part || cluster.boneCount == 0));
            parts = parts || part;
        }

        // 조립 메시가 아니면 영향이 없는 cluster는 틀린 것이다.
        CHECK(PolytePageView::Open(encoded.PageWords(page), 65536, encoded.boneCount).IsOk() ==
              !parts);
    }

    // 본이 열 가지이므로 영향도 열 벌이다. 둘씩 float4 하나에 든다.
    const PolyteTableCounts counts = PolyteTableCountsOf(encoded);
    CHECK(counts.influenceRows == 10);
    for (uint32 number = 0; number < encoded.attachments.Size(); ++number) {
        const PolyteAttachment& source = dag.attachments[encoded.attachments[number]];
        const PolyteAttachmentRecord record = RecordOf(encoded, number);
        REQUIRE(record.influenceCount == 2);
        const Span<const uint32> table = encoded.attachmentWords.View();
        const PolyteAttachmentInfluence first = ReadPolyteAttachmentInfluence(table, record, 0);
        const PolyteAttachmentInfluence second = ReadPolyteAttachmentInfluence(table, record, 1);
        CHECK(first.bone == source.bones[0] && second.bone == 1);
        CHECK(math::Abs(first.weight - 0.75f) < 0.003f &&
              math::Abs(second.weight - 0.25f) < 0.003f);
        CHECK(math::Abs(first.weight + second.weight - 1.0f) < 1.0e-6f);
    }

    // 붙임 칸은 붙임의 본을, 문은 아래 붙임의 본을 모두 적는다.
    const auto holds = [&](const Slot& slot, uint32 bone) noexcept {
        const uint32 place = slot.info[2] & layout::PolyteNodeBonePlaceMask;
        const uint32 count = slot.info[2] >> layout::PolyteNodeBoneCountShift;
        for (uint32 index = 0; index < count; ++index) {
            if (((encoded.nodeBones[place + index / 2] >> (index % 2 * 16)) & 0xffffu) == bone) {
                return true;
            }
        }

        // 본이 많으면 적지 않는다.
        return count == 0;
    };
    uint32 listed = 0;
    for (const PolyteGroupRecord& group : encoded.groups) {
        if (group.gateSlot == PolyteNoGate) {
            continue;
        }

        const Slot gate(encoded, group.gateSlot / 4, group.gateSlot % 4);
        uint32 end = group.gateChild + 1;
        for (uint32 node = group.gateChild; node < end; ++node) {
            for (uint32 index = 0; index < layout::PolyteNodeChildren; ++index) {
                const Slot slot(encoded, node, index);
                end += !slot.IsEmpty() && slot.info[3] == 0 ? 1 : 0;
                if (slot.info[3] == 0) {
                    continue;
                }

                const PolyteAttachmentRecord record = RecordOf(encoded, slot.info[3] - 1);
                const uint32 bone =
                    ReadPolyteAttachmentInfluence(encoded.attachmentWords.View(), record, 0).bone;
                CHECK(slot.info[2] >> layout::PolyteNodeBoneCountShift == 2);
                CHECK(holds(slot, bone) && holds(slot, 1) && holds(gate, bone));
                ++listed;
            }
        }
    }

    CHECK(listed == encoded.attachments.Size());
}

TEST(PolyteAssemblyEncode_BytesDoNotDependOnThreads) {
    SystemAllocator allocator;
    TestTree tree(allocator);
    tree.Fill(40, PlacementShape::Any, 17);
    tree.FollowBones(4, 3);
    PolyteAssemblyInput input = tree.Input();
    input.mesh.voxels.enabled = true;
    input.mesh.voxels.rayCount = 4;
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteAssembly(input, dag));
    PolyteEncodedMesh alone(allocator);
    REQUIRE(EncodePolyteDag(dag, {}, alone));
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
        CHECK(SameEncoding(alone, shared));
    }
}

// 바탕 메시가 없어도, 합쳐지지 않은 붙임만 남아도 쓸 수 있다.
TEST(PolyteAssemblyEncode_HandlesMeshesOfPartsOnly) {
    SystemAllocator allocator;
    TestMesh ball(allocator);
    MakeSphere(ball, 24, 48);
    const PolyteAssemblyPartInput part = PartInputOf(ball);
    RandomStream random(3);
    constexpr uint32 Counts[] = {1, 5, 200};
    for (const uint32 count : Counts) {
        Array<PolyteAttachment> attachments(allocator);
        for (uint32 index = 0; index < count; ++index) {
            PolyteAttachment attachment;
            attachment.transform = RandomPlacement(random, 2000.0f, PlacementShape::Any);
            REQUIRE(attachments.TryPushBack(attachment));
        }

        PolyteAssemblyInput input;
        input.parts = Span<const PolyteAssemblyPartInput>(&part, 1);
        input.attachments = attachments.View();
        PolyteDag dag(allocator);
        REQUIRE(BuildPolyteAssembly(input, dag));
        PolyteEncodedMesh encoded(allocator);
        REQUIRE(EncodePolyteDag(dag, {}, encoded));
        CheckAttachments(dag, encoded, allocator);
        CheckOpens(encoded, allocator);
        DecodedMesh decoded(allocator);
        decoded.Build(encoded);
        EncodedCover cover(allocator);
        cover.Build(encoded, 1);
        const Array<uint8> loaded = AllLoaded(encoded, allocator);
        constexpr double Distances[] = {100.0, 5000.0, 1.0e6};
        for (const double distance : Distances) {
            View view;
            view.eye = Vec3d(distance, 0.0, 0.0);
            CHECK(Walk(decoded, loaded, view, cover, allocator).clusters != 0);
        }
    }
}

// 붙임 수의 상한까지 적는다. 목록이 붙임 번호를 16 bit에 담는다.
TEST(PolyteAssemblyEncode_HoldsTheMostAttachments) {
    SystemAllocator allocator;
    TestMesh ball(allocator);
    MakeSphere(ball, 4, 6);
    const PolyteAssemblyPartInput part = PartInputOf(ball);
    REQUIRE(ball.indices.Size() / 3 > PolyteBakedPartTriangles);
    Array<PolyteAttachment> attachments(allocator);
    REQUIRE(attachments.TryResize(PolyteMaxAttachments));
    for (uint32 index = 0; index < PolyteMaxAttachments; ++index) {
        attachments[index].transform.origin =
            Vec3(static_cast<float>(index % 256), static_cast<float>(index / 256), 0.0f) * 300.0f;
    }

    PolyteAssemblyInput input;
    input.parts = Span<const PolyteAssemblyPartInput>(&part, 1);
    input.attachments = attachments.View();
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteAssembly(input, dag));
    PolyteEncodedMesh encoded(allocator);
    REQUIRE(EncodePolyteDag(dag, {}, encoded));
    CHECK(encoded.hierarchyDepth <= PolyteMaxHierarchyDepth);
    CheckAttachments(dag, encoded, allocator);
    CheckOpens(encoded, allocator);
}

TEST(PolyteAssemblyEncode_ReportsFailedAllocations) {
    SystemAllocator system;
    TestTree tree(system);
    tree.FillSmall(47);
    tree.FollowBones(2, 2);
    PolyteDag dag(system);
    REQUIRE(BuildPolyteAssembly(tree.Input(), dag));
    REQUIRE(!dag.attachments.IsEmpty());
    PolyteEncodedMesh expected(system);
    REQUIRE(EncodePolyteDag(dag, {}, expected));
    test::NFailAllocator failing(system);
    failing.DisableFailure();
    {
        PolyteEncodedMesh encoded(failing);
        REQUIRE(EncodePolyteDag(dag, {}, encoded));
    }

    const uint64 attempts = failing.Attempts();
    REQUIRE(attempts > 50);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        PolyteEncodedMesh encoded(failing);
        failing.FailOnAttempt(attempt);
        PolyteEncodeIssue issue = PolyteEncodeIssue::None;
        auto done = EncodePolyteDag(dag, {}, encoded, &issue);
        failing.DisableFailure();
        CHECK(!done && done.Error() == ErrorCode::OutOfMemory);
        CHECK(issue == PolyteEncodeIssue::None);
        // 실패한 뒤에도 같은 것에 다시 적을 수 있다.
        if (attempt % 16 == 0) {
            REQUIRE(EncodePolyteDag(dag, {}, encoded));
            CHECK(SameEncoding(expected, encoded));
        }
    }
}

} // namespace polyte_assembly_encode_tests_file
