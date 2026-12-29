#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <PolyteBuild/PolyteCut.h>
#include <PolyteBuild/PolyteEncode.h>
#include <PolyteBuild/PolyteFallback.h>
#include <PolyteData/PolytePageView.h>
#include <PolyteData/PolyteVertexCodec.h>
#include <RenderBase/LcgFractionStream.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "../../../../Shaders/Shared/PolyteLayout.h"
#include "../Private/PolyteVoxelCode.h"
#include "PolyteTestMeshes.h"

// voxel cluster를 page에 적고 다시 읽는 시험이다(Docs/Design/Polyte 10.4절).
using namespace rocks;
using namespace rocks::polyte_test;

namespace polyte_voxel_encode_tests_file {
namespace {

namespace layout = polyte_layout;

constexpr float CrownRadius = 200.0f;
constexpr float LeafSize = 12.0f;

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

// 칸 하나의 hash다. brick의 섹션과 본은 칸마다 넣는다.
uint64 CellHash(uint32 group, uint32 level, float size, int32 x, int32 y, int32 z, uint32 section,
                uint32 bone) noexcept {
    uint64 hash = MixFloat(Mix(Mix(1, group), level), size);
    hash =
        Mix(Mix(Mix(hash, static_cast<uint32>(x)), static_cast<uint32>(y)), static_cast<uint32>(z));
    return Mix(Mix(hash, section), bone);
}

// 원본 voxel을 인코딩 정밀도로 깎은 값의 hash를 더한다.
void AddSource(const PolyteDag& dag, const PolyteEncodedMesh& mesh, Array<uint64>& out) {
    const PolyteVertexFormat& format = dag.set.format;
    for (const PolyteCluster& cluster : dag.set.clusters) {
        const float* const attributes = dag.set.Attributes(cluster).Data();
        for (const PolyteBrick& brick : dag.set.Bricks(cluster)) {
            uint32 voxel = brick.firstVoxel;
            for (int32 cell = 0; cell < 64; ++cell) {
                if ((brick.mask >> cell & 1) == 0) {
                    continue;
                }

                uint64 hash = CellHash(cluster.group, cluster.level, cluster.voxelSize,
                                       brick.x + cell % 4, brick.y + cell / 4 % 4,
                                       brick.z + cell / 16, brick.section, brick.bone);
                const float* const values = attributes + usize{voxel} * format.Stride();
                const uint32 code =
                    EncodePolyteNormal(Vec3(values[0], values[1], values[2]), mesh.normalBits);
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

                const PolyteVoxelShape shape = dag.set.VoxelShapes(cluster)[voxel];
                hash = Mix(hash, dag.set.voxelRoughness ? shape.roughness : 128u);
                hash = Mix(hash, dag.set.voxelCoverage ? shape.coverage : 255u);
                REQUIRE(out.TryPushBack(hash));
                ++voxel;
            }
        }
    }
}

// voxel cluster 하나를 풀어 칸마다 hash를 더하고, 상자가 칸을 모두 감싸는지 본다.
void AddDecoded(const PolytePageView& view, uint32 index, Array<uint64>& out) {
    const PolytePageCluster cluster = view.Cluster(index);
    CHECK(!cluster.tangents && cluster.tangentBits == 0 && cluster.triangleCount == 0);
    // 상자는 원본 상자를 float으로 적은 것이다.
    const float slack = cluster.voxelSize * 1.0e-3f;
    for (uint32 range = 0; range < cluster.sectionRangeCount; ++range) {
        const PolyteSectionRange section = view.SectionRange(index, range);
        for (uint32 step = 0; step < section.triangleCount; ++step) {
            const uint32 number = section.firstTriangle + step;
            const PolytePageBrick brick = view.Brick(cluster, number);
            const uint32 bone =
                cluster.influences != 0 ? view.Influence(cluster, number, 0).bone : 0;
            uint32 voxel = brick.firstVoxel;
            for (int32 cell = 0; cell < 64; ++cell) {
                if ((brick.mask >> cell & 1) == 0) {
                    continue;
                }

                const int32 place[] = {brick.min[0] + cell % 4, brick.min[1] + cell / 4 % 4,
                                       brick.min[2] + cell / 16};
                uint64 hash = CellHash(cluster.group, cluster.level, cluster.voxelSize, place[0],
                                       place[1], place[2], section.section, bone);
                const PolytePageVertex values = view.Attributes(cluster, voxel);
                hash = MixVector(hash, values.normal);
                const float colors[] = {values.color.x, values.color.y, values.color.z,
                                        values.color.w};
                for (const float color : colors) {
                    hash = Mix(hash, static_cast<uint32>(color * 255.0f + 0.5f));
                }

                for (uint32 channel = 0; channel < cluster.uvChannels; ++channel) {
                    hash = MixFloat(MixFloat(hash, values.uv[channel].x), values.uv[channel].y);
                }

                hash = Mix(Mix(hash, values.voxelRoughness), values.voxelCoverage);
                REQUIRE(out.TryPushBack(hash));
                ++voxel;

                const float centers[] = {cluster.boxCenter.x, cluster.boxCenter.y,
                                         cluster.boxCenter.z};
                const float extents[] = {cluster.boxExtent.x, cluster.boxExtent.y,
                                         cluster.boxExtent.z};
                for (uint32 axis = 0; axis < 3; ++axis) {
                    const float low = static_cast<float>(place[axis]) * cluster.voxelSize;
                    const float high = low + cluster.voxelSize;
                    CHECK(low >= centers[axis] - extents[axis] - slack);
                    CHECK(high <= centers[axis] + extents[axis] + slack);
                }
            }
        }
    }
}

struct RoundTrip {
    uint32 voxelClusters = 0;
    uint32 triangleClusters = 0;
    uint32 sectionTables = 0;
    uint32 mostVoxels = 0;
};

// 모든 page를 풀어 voxel을 칸 단위로 견준다.
RoundTrip CheckRoundTrip(const PolyteDag& dag, const PolyteEncodedMesh& mesh, uint32 sectionCount,
                         Allocator& allocator) {
    RoundTrip found;
    Array<uint64> source(allocator);
    Array<uint64> decoded(allocator);
    AddSource(dag, mesh, source);
    for (const PolyteEncodedPage& page : mesh.pages) {
        auto opened = PolytePageView::Open(mesh.PageWords(page), sectionCount, mesh.boneCount);
        CHECK(opened);
        if (!opened) {
            return found;
        }

        for (uint32 index = 0; index < page.clusterCount; ++index) {
            const PolytePageCluster cluster = opened.Value().Cluster(index);
            if (cluster.brickCount == 0) {
                ++found.triangleClusters;
                continue;
            }

            ++found.voxelClusters;
            found.sectionTables += cluster.sectionRangeCount > layout::PolyteInlineSections ? 1 : 0;
            found.mostVoxels = math::Max(found.mostVoxels, cluster.vertexCount);
            CHECK(cluster.voxelRoughness == dag.set.voxelRoughness);
            CHECK(cluster.voxelCoverage == dag.set.voxelCoverage);
            AddDecoded(opened.Value(), index, decoded);
        }
    }

    CHECK(found.voxelClusters + found.triangleClusters == dag.set.clusters.Size());
    CHECK(source.Size() == decoded.Size());
    if (source.Size() == decoded.Size()) {
        algo::Sort(source.View());
        algo::Sort(decoded.View());
        CHECK(
            platform::MemoryEquals(source.Data(), decoded.Data(), source.Size() * sizeof(uint64)));
    }

    return found;
}

PolyteDagInput VoxelInput(PolyteDagInput input) noexcept {
    input.voxels.enabled = true;
    input.voxels.level = 1;
    input.voxels.rayCount = 4;
    return input;
}

bool SamePages(const PolyteEncodedMesh& a, const PolyteEncodedMesh& b) noexcept {
    const auto same = [](const auto& left, const auto& right) noexcept {
        return left.Size() == right.Size() &&
               platform::MemoryEquals(left.Data(), right.Data(),
                                      left.Size() * sizeof(*left.Data()));
    };
    return same(a.pageWords, b.pageWords) && same(a.pages, b.pages) && same(a.parts, b.parts) &&
           same(a.groups, b.groups) && same(a.hierarchyWords, b.hierarchyWords);
}

// 절단면이 원본을 정확히 한 번 덮는지 본다. 부모는 늘 자식보다 뒤에 있다.
void CheckCovers(const PolyteDag& dag, const PolyteCut& cut, Allocator& allocator) {
    const usize count = dag.set.clusters.Size();
    Array<uint8> chosen(allocator);
    // 자기나 자기를 대신하는 cluster가 절단면에 있는지다.
    Array<uint8> covered(allocator);
    REQUIRE(chosen.TryResize(count) && covered.TryResize(count));
    for (const uint32 cluster : cut.clusters) {
        CHECK(chosen[cluster] == 0);
        CHECK(!dag.set.clusters[cluster].IsVoxels());
        chosen[cluster] = 1;
    }

    for (usize index = count; index-- > 0;) {
        const PolyteCluster& cluster = dag.set.clusters[index];
        const PolyteClusterGroup& group = dag.groups[cluster.group];
        const uint32 above = group.parentCount != 0 ? covered[group.firstParent] : 0;
        for (uint32 parent = 0; parent < group.parentCount; ++parent) {
            CHECK(covered[group.firstParent + parent] == above);
        }

        CHECK(above + chosen[index] <= 1);
        covered[index] = static_cast<uint8>(above | chosen[index]);
        CHECK(cluster.generatingGroup != PolyteNoGroup || covered[index] == 1);
    }
}

} // namespace

TEST(PolyteVoxelEncode_RestoresEveryVoxel) {
    SystemAllocator allocator;
    for (uint32 shape = 0; shape < 4; ++shape) {
        TestMesh leaves(allocator);
        MakeLeaves(leaves, 1200, CrownRadius, LeafSize);
        // 앞의 둘은 UV와 색이 없고, 뒤의 둘은 있다.
        if (shape >= 2) {
            leaves.texCoords.Clear();
            leaves.colors.Clear();
            for (const Vec3& position : leaves.positions) {
                REQUIRE(leaves.texCoords.TryPushBack(
                    Vec2(position.x * 0.031f, position.y * -0.017f + 3.0f)));
                REQUIRE(leaves.colors.TryPushBack(
                    Vec4(position.x / 400.0f + 0.5f, 0.25f, position.z / 400.0f + 0.5f, 1.0f)));
            }
        }

        PolyteDagInput input = VoxelInput(leaves.Input());
        // 마지막은 tangent가 있는 메시다. 삼각형 cluster만 tangent를 적는다.
        Array<Vec3> tangents(allocator);
        Array<float> signs(allocator);
        if (shape == 3) {
            for (usize index = 0; index < leaves.positions.Size(); ++index) {
                REQUIRE(tangents.TryPushBack(Vec3(1.0f, 0.0f, 0.0f)));
                REQUIRE(signs.TryPushBack(1.0f));
            }

            input.vertices.tangents = tangents.View();
            input.vertices.binormalSigns = signs.View();
            input.explicitTangents = true;
        }

        input.voxels.normalDistribution = shape % 2 == 0;
        input.voxels.opacity = shape == 1 || shape == 2;
        PolyteDag dag(allocator);
        REQUIRE(BuildPolyteDag(input, dag));
        CHECK(dag.set.voxelRoughness == input.voxels.normalDistribution);
        CHECK(dag.set.voxelCoverage == input.voxels.opacity);
        PolyteEncodedMesh encoded(allocator);
        REQUIRE(EncodePolyteDag(dag, PolyteEncodeSettings{}, encoded));
        const RoundTrip found = CheckRoundTrip(dag, encoded, 2, allocator);
        CHECK(found.voxelClusters > 0 && found.triangleClusters > 0);
        CHECK(found.mostVoxels > 128);
    }
}

TEST(PolyteVoxelEncode_UsesTheSectionTable) {
    SystemAllocator allocator;
    TestMesh leaves(allocator);
    MakeLeaves(leaves, 900, CrownRadius, LeafSize);
    // 섹션을 높이로 다섯 나누고 번호를 10 bit보다 크게 한다.
    for (usize triangle = 0; triangle < leaves.sections.Size(); ++triangle) {
        const float z = leaves.positions[leaves.indices[triangle * 3]].z;
        const float part = math::Min(math::Max((z + CrownRadius) / CrownRadius * 2.5f, 0.0f), 4.0f);
        leaves.sections[triangle] = static_cast<uint16>(1500 + static_cast<uint32>(part));
    }

    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteDag(VoxelInput(leaves.Input()), dag));
    PolyteEncodedMesh encoded(allocator);
    REQUIRE(EncodePolyteDag(dag, PolyteEncodeSettings{}, encoded));
    const RoundTrip found = CheckRoundTrip(dag, encoded, 1505, allocator);
    CHECK(found.voxelClusters > 0 && found.sectionTables > 0);
    // 섹션 수가 모자라면 거절한다.
    auto refused = PolytePageView::Open(encoded.PageWords(encoded.pages[0]), 1504);
    CHECK(!refused && refused.Error() == ErrorCode::CorruptData);
}

TEST(PolyteVoxelEncode_RestoresTheBoneOfEveryBrick) {
    SystemAllocator allocator;
    // 본이 아주 많으면 cluster의 목록이 넘친다.
    constexpr uint32 BoneCounts[] = {1, 9, 3000};
    uint32 listed = 0;
    uint32 overflowed = 0;
    for (const uint32 bones : BoneCounts) {
        TestMesh leaves(allocator);
        MakeLeaves(leaves, 1200, CrownRadius, LeafSize);
        TestSkin skin(allocator);
        skin.Fill(leaves, 2, bones);
        PolyteDag dag(allocator);
        REQUIRE(BuildPolyteDag(VoxelInput(skin.InputOf(leaves)), dag));
        PolyteEncodedMesh encoded(allocator);
        REQUIRE(EncodePolyteDag(dag, PolyteEncodeSettings{}, encoded));
        CHECK(CheckRoundTrip(dag, encoded, 2, allocator).voxelClusters > 0);
        for (const PolyteEncodedPage& page : encoded.pages) {
            auto opened = PolytePageView::Open(encoded.PageWords(page), 2, bones);
            REQUIRE(opened);
            for (uint32 index = 0; index < page.clusterCount; ++index) {
                const PolytePageCluster cluster = opened.Value().Cluster(index);
                if (cluster.brickCount == 0) {
                    continue;
                }

                CHECK(cluster.influences == 1 && cluster.boneWeightBits == 0);
                listed += cluster.boneCount != 0 ? 1 : 0;
                overflowed += cluster.boneCount == 0 ? 1 : 0;
                for (uint32 bone = 1; bone < cluster.boneCount; ++bone) {
                    CHECK(opened.Value().Bone(cluster, bone - 1) <
                          opened.Value().Bone(cluster, bone));
                }
            }
        }
    }

    CHECK(listed != 0 && overflowed != 0);
}

// 속성이 많으면 cluster에 넣는 voxel을 줄여 루트 page에 들게 한다.
TEST(PolyteVoxelEncode_ManyChannelsStillFitTheRootPage) {
    SystemAllocator allocator;
    PolyteVertexFormat format;
    CHECK(polyte_build::ClusterVoxelLimit(format) == PolyteClusterMaxVoxels);
    format.colors = true;
    uint32 last = PolyteClusterMaxVoxels;
    for (uint32 channels = 1; channels <= PolytePageMaxUvChannels; ++channels) {
        format.texCoordChannels = channels;
        const uint32 limit = polyte_build::ClusterVoxelLimit(format);
        CHECK(limit <= last && limit >= 64);
        last = limit;
    }

    CHECK(last < PolyteClusterMaxVoxels);

    TestMesh leaves(allocator);
    MakeLeaves(leaves, 1600, CrownRadius, LeafSize);
    Array<Vec2> channels(allocator);
    render::LcgFractionStream random(3);
    // 값이 넓게 흩어져 bit를 거의 다 쓴다.
    for (usize index = 0; index < leaves.positions.Size() * PolytePageMaxUvChannels; ++index) {
        const float u = (random.NextFraction() - 0.5f) * 60000.0f;
        const float v = (random.NextFraction() - 0.5f) * 60000.0f;
        REQUIRE(channels.TryPushBack(Vec2(u, v)));
    }

    leaves.colors.Clear();
    for (usize index = 0; index < leaves.positions.Size(); ++index) {
        const float red = random.NextFraction();
        const float green = random.NextFraction();
        REQUIRE(leaves.colors.TryPushBack(Vec4(red, green, 1.0f - red, 1.0f - green)));
    }

    TestSkin skin(allocator);
    skin.Fill(leaves, 1, 3000);
    PolyteDagInput input = VoxelInput(skin.InputOf(leaves));
    input.vertices.texCoordChannels = PolytePageMaxUvChannels;
    input.vertices.texCoords = channels.View();
    input.voxels.opacity = true;
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteDag(input, dag));
    CheckHierarchy(dag);
    PolyteEncodeSettings settings;
    settings.normalPrecision = layout::PolyteLayoutMaxNormalBits;
    PolyteEncodedMesh encoded(allocator);
    REQUIRE(EncodePolyteDag(dag, settings, encoded));
    const RoundTrip found = CheckRoundTrip(dag, encoded, 2, allocator);
    // 상한 가까이까지 쓴다.
    CHECK(found.mostVoxels <= last && found.mostVoxels > last / 2);
}

TEST(PolyteVoxelEncode_BytesDoNotDependOnThreads) {
    SystemAllocator allocator;
    TestMesh leaves(allocator);
    MakeLeaves(leaves, 900, CrownRadius, LeafSize);
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteDag(VoxelInput(leaves.Input()), dag));
    PolyteEncodedMesh alone(allocator);
    REQUIRE(EncodePolyteDag(dag, PolyteEncodeSettings{}, alone));
    WorkerScheduler scheduler(allocator);
    WorkerSchedulerConfig config;
    config.workerCount = 5;
    REQUIRE(scheduler.Start(config));
    PolyteEncodeSettings settings;
    settings.scheduler = &scheduler;
    settings.scratch = &allocator;
    PolyteEncodedMesh shared(allocator);
    REQUIRE(EncodePolyteDag(dag, settings, shared));
    REQUIRE(scheduler.Shutdown());
    CHECK(SamePages(alone, shared));
}

// 메시를 만들 때의 절단면에는 voxel이 없고, 원본을 정확히 한 번 덮는다.
TEST(PolyteVoxelCut_HoldsOnlyTriangles) {
    SystemAllocator allocator;
    TestMesh leaves(allocator);
    MakeLeaves(leaves, 1500, CrownRadius, LeafSize);
    // 구는 정한 단계까지 삼각형으로 남는다. 잎은 첫 단계부터 voxel이 낫다.
    TestMesh sphere(allocator);
    MakeSphere(sphere, 60, 120);
    bool wasCoarser = false;
    for (uint32 shape = 0; shape < 5; ++shape) {
        const uint32 level = shape < 2 ? shape : shape - 1;
        PolyteDagInput input = VoxelInput(shape < 2 ? leaves.Input() : sphere.Input());
        input.voxels.level = level;
        PolyteDag dag(allocator);
        REQUIRE(BuildPolyteDag(input, dag));
        PolyteCutTarget targets[4];
        targets[1].triangles = 64;
        targets[2].error = 1.0e9f;
        targets[3].error = 4.0f;
        targets[3].extraTriangles = 300;
        for (const PolyteCutTarget& target : targets) {
            PolyteCut cut(allocator);
            REQUIRE(FindPolyteCut(dag, target, cut));
            CheckCovers(dag, cut, allocator);
            uint32 triangles = 0;
            for (const uint32 cluster : cut.clusters) {
                triangles += dag.set.clusters[cluster].triangleCount;
            }

            CHECK(triangles == cut.triangleCount);
            // voxel 단계가 1이면 삼각형은 잎뿐이다.
            CHECK(level != 1 || cut.triangleCount == dag.leafTriangles);
            wasCoarser = wasCoarser || cut.triangleCount < dag.leafTriangles;
        }

        // 화면에서 고르는 절단면에는 voxel이 있다.
        PolyteCutView far;
        far.eye = Vec3d(1.0e7, 0.0, 0.0);
        PolyteCut seen(allocator);
        REQUIRE(SelectPolyteCut(dag, far, seen));
        REQUIRE(seen.clusters.Size() == 1);
        CHECK(dag.set.clusters[seen.clusters[0]].IsVoxels());
    }

    CHECK(wasCoarser);
}

// 삼각형의 오차가 voxel보다 커서 목표가 먼저 차도 voxel을 남기지 않는다.
TEST(PolyteVoxelCut_ExpandsVoxelsBeforeCoarserTriangles) {
    SystemAllocator allocator;
    // 큰 구 옆에 아주 작은 잎이 흩어져 있다.
    TestMesh mesh(allocator);
    MakeSphere(mesh, 60, 120);
    for (Vec3& position : mesh.positions) {
        position = position * 40.0f;
    }

    TestMesh leaves(allocator);
    MakeLeaves(leaves, 1500, CrownRadius * 0.05f, LeafSize * 0.05f);
    const uint32 first = static_cast<uint32>(mesh.positions.Size());
    for (const Vec3& position : leaves.positions) {
        REQUIRE(mesh.positions.TryPushBack(position + Vec3(9000.0f, 0.0f, 0.0f)));
    }

    REQUIRE(mesh.normals.TryAppend(leaves.normals.View()));
    for (const uint32 index : leaves.indices) {
        REQUIRE(mesh.indices.TryPushBack(index + first));
    }

    REQUIRE(mesh.sections.TryAppend(leaves.sections.View()));
    mesh.texCoords.Clear();
    mesh.colors.Clear();
    PolyteDagInput input = VoxelInput(mesh.Input());
    input.voxels.level = 6;
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteDag(input, dag));
    float finestVoxel = 1.0e30f;
    float coarsestTriangle = 0.0f;
    for (const PolyteCluster& cluster : dag.set.clusters) {
        if (cluster.IsVoxels()) {
            finestVoxel = math::Min(finestVoxel, cluster.lodError);
        } else {
            coarsestTriangle = math::Max(coarsestTriangle, cluster.lodError);
        }
    }

    CHECK(finestVoxel < coarsestTriangle);
    PolyteCutTarget target;
    target.error = 1.0e9f;
    PolyteCut cut(allocator);
    REQUIRE(FindPolyteCut(dag, target, cut));
    CheckCovers(dag, cut, allocator);
}

// 자른 계층도 잎은 삼각형이고, 대체 메시와 page를 만들 수 있다.
TEST(PolyteVoxelCut_TrimKeepsTriangleLeaves) {
    SystemAllocator allocator;
    TestMesh sphere(allocator);
    MakeSphere(sphere, 60, 120);
    PolyteDagInput input = VoxelInput(sphere.Input());
    input.voxels.level = 3;
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteDag(input, dag));
    const uint32 before = dag.leafTriangles;
    PolyteCutTarget target;
    target.triangles = 200;
    REQUIRE(TrimPolyteDag(dag, target));
    CHECK(dag.leafTriangles > 0 && dag.leafTriangles < before);
    uint32 voxels = 0;
    for (const PolyteCluster& cluster : dag.set.clusters) {
        CHECK(cluster.generatingGroup != PolyteNoGroup || !cluster.IsVoxels());
        voxels += cluster.IsVoxels() ? 1 : 0;
    }

    CHECK(voxels > 0);
    CHECK(dag.set.voxelRoughness);
    PolyteEncodedMesh encoded(allocator);
    REQUIRE(EncodePolyteDag(dag, PolyteEncodeSettings{}, encoded));
    CHECK(CheckRoundTrip(dag, encoded, 2, allocator).voxelClusters == voxels);

    PolyteFallbackSettings settings;
    settings.targetTriangles = 300;
    settings.preserveArea = true;
    PolyteFallbackMesh fallback(allocator);
    REQUIRE(BuildPolyteFallback(dag, settings, fallback));
    CheckShape(fallback);
    CHECK(!fallback.indices.IsEmpty() && fallback.indices.Size() / 3 < dag.leafTriangles);
}

// 10.4.5절이 적은 것을 하나씩 어긋나게 한다.
TEST(PolytePageView_RejectsWrongBricks) {
    SystemAllocator allocator;
    TestMesh leaves(allocator);
    MakeLeaves(leaves, 700, CrownRadius, LeafSize);
    TestSkin skin(allocator);
    skin.Fill(leaves, 1, 9);
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteDag(VoxelInput(skin.InputOf(leaves)), dag));
    PolyteEncodedMesh encoded(allocator);
    REQUIRE(EncodePolyteDag(dag, PolyteEncodeSettings{}, encoded));
    const Span<const uint32> source = encoded.PageWords(encoded.pages[0]);
    auto opened = PolytePageView::Open(source, 2, 9);
    REQUIRE(opened);
    uint32 number = 0;
    while (number < opened.Value().ClusterCount() &&
           opened.Value().Cluster(number).brickCount < 2) {
        ++number;
    }

    REQUIRE(number < opened.Value().ClusterCount());
    const PolytePageCluster cluster = opened.Value().Cluster(number);
    Array<uint32> words(allocator);
    REQUIRE(words.TryAppend(source));
    const auto rejects = [&](usize at, uint32 value) noexcept {
        const uint32 kept = words[at];
        CHECK(kept != value);
        words[at] = value;
        auto changed = PolytePageView::Open(words.View(), 2, 9);
        words[at] = kept;
        return !changed && changed.Error() == ErrorCode::CorruptData;
    };
    const auto header = [&](uint32 word) noexcept -> usize {
        return layout::PolytePageHeaderWords + usize{number} * layout::PolyteClusterWords + word;
    };
    // voxel 수, brick 수, tangent, 위치 bit 수, 영향 수다.
    const usize counts = header(layout::PolyteClusterTriangleWord);
    CHECK(rejects(counts, words[counts] + 1));
    CHECK(rejects(counts, words[counts] - 1));
    CHECK(rejects(counts, words[counts] - (1u << layout::PolyteTriangleCountShift)));
    const usize flags = header(layout::PolyteClusterVertexWord);
    CHECK(rejects(flags, words[flags] | layout::PolyteHasTangents));
    CHECK(rejects(flags, words[flags] ^ layout::PolyteVoxelRoughness));
    CHECK(rejects(flags, words[flags] ^ layout::PolyteVoxelCoverage));
    const usize precision = header(layout::PolyteClusterPrecisionWord);
    CHECK(rejects(precision, words[precision] | 1));
    const usize influences = header(layout::PolyteClusterFlagsWord);
    CHECK(rejects(influences, words[influences] + (1u << layout::PolyteInfluenceCountShift)));

    const usize size = cluster.positionPlace;
    CHECK(rejects(size, platform::BitCast<uint32>(0.0f)));
    CHECK(rejects(size, platform::BitCast<uint32>(-1.0f)));
    CHECK(rejects(size, platform::BitCast<uint32>(platform::PlatformMath::QuietNaN<float>())));
    CHECK(rejects(size, 0x7f800000u));

    const usize first = size + layout::PolyteBrickHeaderWords;
    const usize second = first + layout::PolyteBrickWords;
    const PolytePageBrick brick = opened.Value().Brick(cluster, 1);
    // 빈 brick이다. mask의 두 word를 함께 비운다.
    const uint32 high = words[second + 1];
    words[second + 1] = 0;
    CHECK(words[second] == 0 || rejects(second, 0));
    words[second + 1] = high;
    // 채운 칸과 다른 크기다.
    for (uint32 axis = 0; axis < 3; ++axis) {
        const uint32 shift = layout::PolyteBrickSizeShift + axis * layout::PolyteBrickSizeBits;
        const uint32 other = (brick.size[axis] & layout::PolyteBrickSizeMask) << shift;
        const uint32 rest = words[second + 3] & ~(layout::PolyteBrickSizeMask << shift);
        CHECK(rejects(second + 3, rest | other));
    }

    // 이어지지 않는 voxel 번호다.
    CHECK(rejects(second + 3, words[second + 3] ^ (1u << layout::PolyteBrickFirstVoxelShift)));
    CHECK(rejects(first + 3, words[first + 3] ^ (1u << layout::PolyteBrickFirstVoxelShift)));

    // 나머지는 자료를 page 뒤에 새로 적어 다른 곳은 바르게 둔다. 섹션 표가 brick을 하나 남긴다.
    const uint32 end = static_cast<uint32>(words.Size());
    REQUIRE(words.TryPushBack(cluster.brickCount << layout::PolyteSectionLengthShift));
    words[header(layout::PolyteClusterSectionWord)] =
        layout::PolyteSectionTable | 1u << layout::PolyteSectionCountShift | end;
    CHECK(PolytePageView::Open(words.View(), 2, 9));
    CHECK(rejects(end, (cluster.brickCount - 1) << layout::PolyteSectionLengthShift));

    // 가중치가 바른 영향 둘이다. brick에는 하나만 둔다.
    REQUIRE(words.TryResize(end + 1 + cluster.brickCount));
    for (uint32 index = 0; index < cluster.brickCount; ++index) {
        words[end + 1 + index] = 0x0F0F0F0Fu;
    }

    words[counts] &= (1u << layout::PolyteBoneCountShift) - 1u;
    words[influences] = (words[influences] & layout::PolyteClusterFinest) |
                        (end + 1) << layout::PolyteSkinPlaceShift |
                        1u << layout::PolyteInfluenceCountShift;
    CHECK(PolytePageView::Open(words.View(), 2, 9));
    CHECK(rejects(influences, words[influences] + (1u << layout::PolyteInfluenceCountShift) +
                                  (4u << layout::PolyteBoneWeightBitsShift)));
}

// 어떤 word를 어떻게 바꿔도 읽기가 page를 벗어나지 않는다.
TEST(PolytePageView_SurvivesCorruptVoxels) {
    SystemAllocator allocator;
    TestMesh leaves(allocator);
    MakeLeaves(leaves, 700, CrownRadius, LeafSize);
    TestSkin skin(allocator);
    skin.Fill(leaves, 1, 9);
    PolyteDagInput input = VoxelInput(skin.InputOf(leaves));
    input.voxels.opacity = true;
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteDag(input, dag));
    PolyteEncodedMesh encoded(allocator);
    REQUIRE(EncodePolyteDag(dag, PolyteEncodeSettings{}, encoded));
    const Span<const uint32> source = encoded.PageWords(encoded.pages[0]);
    REQUIRE(PolytePageView::Open(source, 2, 9));
    CHECK(!PolytePageView::Open(source, 2));
    Array<uint32> words(allocator);
    REQUIRE(words.TryAppend(source));
    render::LcgFractionStream random(11);
    const uint32 headerWords =
        layout::PolytePageHeaderWords + encoded.pages[0].clusterCount * layout::PolyteClusterWords;
    uint32 rejected = 0;
    double total = 0.0;
    for (uint32 round = 0; round < 1500; ++round) {
        const uint32 limit = round % 4 == 0 ? static_cast<uint32>(words.Size()) : headerWords;
        const uint32 at = math::Min(static_cast<uint32>(random.NextFraction() * limit), limit - 1);
        const uint32 bit = math::Min(static_cast<uint32>(random.NextFraction() * 32.0f), 31u);
        words[at] ^= 1u << bit;
        auto opened = PolytePageView::Open(words.View(), 2, 9);
        rejected += opened ? 0 : 1;
        for (uint32 index = 0; opened && index < opened.Value().ClusterCount(); ++index) {
            const PolytePageCluster cluster = opened.Value().Cluster(index);
            for (uint32 brick = 0; brick < cluster.brickCount; ++brick) {
                total += opened.Value().Brick(cluster, brick).min[0];
                total += opened.Value().Influence(cluster, brick, 0).bone;
            }

            total += opened.Value().Attributes(cluster, cluster.vertexCount - 1).normal.x;
        }

        words[at] = source[at];
    }

    CHECK(rejected > 100 && rejected < 1500);
    CHECK(total == total);
}

TEST(PolyteVoxelEncode_FailedAllocationsLeaveTheResult) {
    SystemAllocator system;
    TestMesh leaves(system);
    MakeLeaves(leaves, 400, CrownRadius, LeafSize);
    TestSkin skin(system);
    skin.Fill(leaves, 1, 9);
    PolyteDag dag(system);
    REQUIRE(BuildPolyteDag(VoxelInput(skin.InputOf(leaves)), dag));
    PolyteEncodedMesh expected(system);
    REQUIRE(EncodePolyteDag(dag, PolyteEncodeSettings{}, expected));
    test::NFailAllocator failing(system);
    failing.DisableFailure();
    {
        PolyteEncodedMesh counted(failing);
        REQUIRE(EncodePolyteDag(dag, PolyteEncodeSettings{}, counted));
    }

    const uint64 attempts = failing.Attempts();
    REQUIRE(attempts > 10);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        PolyteEncodedMesh out(failing);
        failing.FailOnAttempt(attempt);
        auto made = EncodePolyteDag(dag, PolyteEncodeSettings{}, out);
        failing.DisableFailure();
        CHECK(!made && made.Error() == ErrorCode::OutOfMemory);
        REQUIRE(EncodePolyteDag(dag, PolyteEncodeSettings{}, out));
        CHECK(SamePages(expected, out));
    }
}

} // namespace polyte_voxel_encode_tests_file
