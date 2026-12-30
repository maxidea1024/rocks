#include "SkinGridTestSupport.h"

#include "../Private/SkinnedMeshPolyteAssembly.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Mesh/Common/MeshUvDensity.h>
#include <Platform/PlatformMath.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 스킨 조립 메시의 LOD 0과 계층의 시험이다(Docs/Design/Polyte 11.6.2절): 본 목록 합치기, 부품
// 붙이기, 상한, 잘못된 입력.
using namespace rocks;
using namespace rocks::mesh_cook;

namespace skinned_mesh_polyte_assembly_tests_file {

namespace {

namespace grid = rocks::skin_grid_test;

constexpr uint32 PartCells = 32;
constexpr float PartCell = 2.0f;
constexpr float PartSize = PartCell * static_cast<float>(PartCells);
constexpr uint32 PartTriangles = PartCells * PartCells * 2;
constexpr usize MaxFailedAllocations = 4096;

// 물결진 정사각형 부품이다. U는 가운데 선에서 거울처럼 접혀 tangent가 갈라진다. 섹션은 아래(슬롯
// 0)와 위(슬롯 1)다.
bool MakePart(StaticMeshBuildResult& mesh, uint32 channels, bool colors) noexcept {
    const uint32 side = PartCells + 1;
    mesh.texCoordChannels = channels;
    for (uint32 y = 0; y < side; ++y) {
        for (uint32 x = 0; x < side; ++x) {
            const float px = static_cast<float>(x) * PartCell;
            const float py = static_cast<float>(y) * PartCell;
            const float height = 6.0f * platform::PlatformMath::Sin(px * 0.2f) *
                                 platform::PlatformMath::Cos(py * 0.15f);
            const Vec3 position(px, py, height);
            mesh.bounds.boxMin = Vec3d(math::Min(mesh.bounds.boxMin.x, double{position.x}),
                                       math::Min(mesh.bounds.boxMin.y, double{position.y}),
                                       math::Min(mesh.bounds.boxMin.z, double{position.z}));
            mesh.bounds.boxMax = Vec3d(math::Max(mesh.bounds.boxMax.x, double{position.x}),
                                       math::Max(mesh.bounds.boxMax.y, double{position.y}),
                                       math::Max(mesh.bounds.boxMax.z, double{position.z}));
            if (!mesh.positions.TryPushBack(position) ||
                !mesh.normals.TryPushBack(Vec3(0.0f, 0.0f, 1.0f)) ||
                !mesh.tangents.TryPushBack(Vec3(1.0f, 0.0f, 0.0f)) ||
                !mesh.binormalSigns.TryPushBack(1.0f) ||
                (colors && !mesh.colors.TryPushBack(Vec4(0.0f, 0.0f, 0.0f, 1.0f)))) {
                return false;
            }
        }
    }

    for (uint32 channel = 0; channel < channels; ++channel) {
        for (uint32 y = 0; y < side; ++y) {
            for (uint32 x = 0; x < side; ++x) {
                // 채널 1의 값은 모두 1보다 크다(없는 채널을 채운 0과 가린다).
                const uint32 u = channel == 0 ? math::Min(x, PartCells - x) : x + PartCells * 2;
                if (!mesh.texCoords.TryPushBack(
                        Vec2(static_cast<float>(u) / static_cast<float>(PartCells),
                             static_cast<float>(y) / static_cast<float>(PartCells)))) {
                    return false;
                }
            }
        }
    }

    for (uint32 half = 0; half < 2; ++half) {
        MeshBuildSection section;
        section.materialIndex = half;
        section.firstIndex = static_cast<uint32>(mesh.indices.Size());
        section.triangleCount = PartTriangles / 2;
        for (uint32 y = half * PartCells / 2; y < (half + 1) * PartCells / 2; ++y) {
            for (uint32 x = 0; x < PartCells; ++x) {
                const uint32 corner = y * side + x;
                const uint32 corners[] = {corner, corner + side + 1, corner + 1,
                                          corner, corner + side,     corner + side + 1};
                if (!mesh.indices.TryAppend(Span<const uint32>(corners, 6))) {
                    return false;
                }
            }
        }

        section.minVertex = half * PartCells / 2 * side;
        section.maxVertex = section.minVertex + (PartCells / 2 + 1) * side - 1;
        if (!mesh.sections.TryPushBack(section)) {
            return false;
        }
    }

    return true;
}

// 부품 part를 x만큼 옮겨 놓고 bones를 따라가게 한다.
PolyteAttachment AttachmentAt(uint32 part, float x, Span<const BoneInfluence> bones) noexcept {
    PolyteAttachment attachment;
    attachment.part = part;
    attachment.transform.origin = Vec3(x, 0.0f, 0.0f);
    attachment.influenceCount = static_cast<uint32>(bones.Size());
    for (usize at = 0; at < bones.Size(); ++at) {
        attachment.bones[at] = bones[at].boneIndex;
        attachment.weights[at] = bones[at].weight;
    }

    return attachment;
}

VirtualGeometrySettings Settings(float percent) noexcept {
    VirtualGeometrySettings settings;
    settings.enabled = true;
    settings.fallbackTarget = VirtualGeometryFallbackTarget::PercentTriangles;
    settings.fallbackPercentTriangles = percent;
    return settings;
}

constexpr BoneInfluence First[] = {{1, BoneWeightTotal}};
constexpr BoneInfluence Second[] = {{6, 45535}, {2, 20000}};
constexpr float FirstPlace = 1000.0f;
constexpr float SecondPlace = 2000.0f;

// 바탕 격자(섹션 둘, 프로필 하나, morph 둘) 하나와, 부품 하나를 두 번 놓은 것이다. 두 번째는
// 바탕이 쓰지 않는 본 6을 따라간다.
struct Scene {
    explicit Scene(uint32 channels = 2, bool colors = false, bool high = true) noexcept
        : base(allocator), part(allocator), assembly(allocator) {
        grid::SkinGrid shape;
        shape.sections = 2;
        shape.high = high;
        const PolyteAttachment attachments[] = {AttachmentAt(0, FirstPlace, First),
                                                AttachmentAt(0, SecondPlace, Second)};
        ready = grid::MakeSkinGrid(shape, base) && MakePart(part, channels, colors) &&
                BindSkinnedAssembly(base, attachments, allocator, assembly).IsOk();
        shapes[0] = MeshAssemblyPartShape{&part, Span<const uint32>(slots)};
    }

    Result<void> Build(const VirtualGeometrySettings& settings, SkinnedAssemblyLods& out,
                       uint32 maxTriangles = MeshAssemblyMaxTriangles,
                       WorkerScheduler* scheduler = nullptr) noexcept {
        return BuildSkinnedAssemblyLods(assembly, shapes, settings, maxTriangles, scheduler,
                                        allocator, out);
    }

    SystemAllocator allocator;
    SkinnedMeshBuildResult base;
    StaticMeshBuildResult part;
    SkinnedAssembly assembly;
    // 부품의 0번 슬롯은 바탕의 첫 섹션과 같은 슬롯이다.
    uint32 slots[2] = {3, 9};
    MeshAssemblyPartShape shapes[1];
    bool ready = false;
};

template <class T>
bool StartsWith(const Array<T>& values, const Array<T>& prefix) noexcept {
    return values.Size() >= prefix.Size() &&
           platform::MemoryEquals(values.Data(), prefix.Data(), prefix.Size() * sizeof(T));
}

// 정점 vertex의 영향이 메시 본 번호로 bones와 같은지다.
bool Follows(const SkinnedMeshBuildResult& skin, const Array<BoneInfluence>& all, uint32 vertex,
             Span<const BoneInfluence> bones) noexcept {
    for (uint32 slot = 0; slot < skin.influencesPerVertex; ++slot) {
        const BoneInfluence influence = grid::InfluenceAt(skin, all, vertex, slot);
        const BoneInfluence wanted = slot < bones.Size() ? bones[slot] : BoneInfluence{};
        if (influence.weight != wanted.weight ||
            (wanted.weight != 0 && influence.boneIndex != wanted.boneIndex)) {
            return false;
        }
    }

    return true;
}

// 바탕의 정점, index, 섹션, morph가 skin의 앞부분에 그대로 있는지다.
bool KeepsBase(const SkinnedMeshBuildResult& skin, const SkinnedMeshBuildResult& base) noexcept {
    const StaticMeshBuildResult& mesh = skin.mesh;
    const StaticMeshBuildResult& old = base.mesh;
    if (!StartsWith(mesh.positions, old.positions) || !StartsWith(mesh.normals, old.normals) ||
        !StartsWith(mesh.tangents, old.tangents) ||
        !StartsWith(mesh.binormalSigns, old.binormalSigns) ||
        !StartsWith(mesh.texCoords, old.texCoords) || !StartsWith(mesh.colors, old.colors) ||
        !StartsWith(mesh.indices, old.indices) || mesh.sections.Size() < old.sections.Size() ||
        skin.morphTargets.Size() != base.morphTargets.Size() ||
        skin.profiles.Size() != base.profiles.Size()) {
        return false;
    }

    for (usize number = 0; number < old.sections.Size(); ++number) {
        const MeshBuildSection& left = mesh.sections[number];
        const MeshBuildSection& right = old.sections[number];
        if (left.materialIndex != right.materialIndex || left.firstIndex != right.firstIndex ||
            left.triangleCount != right.triangleCount || left.minVertex != right.minVertex ||
            left.maxVertex != right.maxVertex || left.castShadow != right.castShadow) {
            return false;
        }
    }

    for (usize number = 0; number < base.morphTargets.Size(); ++number) {
        if (!grid::SameArray(skin.morphTargets[number].deltas, base.morphTargets[number].deltas)) {
            return false;
        }
    }

    for (uint32 vertex = 0; vertex < old.VertexCount(); ++vertex) {
        if (!grid::SameVertexSkin(skin, skin.influences, vertex, base, base.influences, vertex) ||
            !grid::SameVertexSkin(skin, skin.profiles[0].influences, vertex, base,
                                  base.profiles[0].influences, vertex)) {
            return false;
        }
    }

    return true;
}

uint32 PartTriangleCount(const SkinnedMeshBuildResult& skin,
                         const SkinnedMeshBuildResult& base) noexcept {
    return grid::Triangles(skin) - grid::Triangles(base);
}

bool HasBones(const Array<uint16>& bones, Span<const uint16> wanted) noexcept {
    return bones.Size() == wanted.Size() &&
           platform::MemoryEquals(bones.Data(), wanted.Data(), wanted.Size() * sizeof(uint16));
}

} // namespace

// 붙임의 본을 목록 가운데에 끼우고 바탕의 영향을 새 자리로 바꾼다.
TEST(SkinnedPolyteAssembly_BindMergesTheBones) {
    SystemAllocator allocator;
    SkinnedMeshBuildResult mesh(allocator);
    REQUIRE(grid::MakeSkinGrid(grid::SkinGrid{}, mesh));
    const uint16 sparse[] = {2, 4, 5, 8, 9};
    REQUIRE(mesh.boneMap.Size() == 5);
    for (usize bone = 0; bone < 5; ++bone) {
        mesh.boneMap[bone] = sparse[bone];
    }

    const BoneInfluence bones[] = {{9, 200 * 257}, {3, 55 * 257}};
    const PolyteAttachment attachment = AttachmentAt(0, 5.0f, bones);
    SkinnedAssembly bound(allocator);
    REQUIRE(
        BindSkinnedAssembly(mesh, Span<const PolyteAttachment>(&attachment, 1), allocator, bound));
    const uint16 merged[] = {2, 3, 4, 5, 8, 9};
    CHECK(HasBones(bound.base.boneMap, merged));
    CHECK(bound.base.influencesPerVertex == mesh.influencesPerVertex);
    CHECK(KeepsBase(bound.base, mesh) && grid::SameShape(bound.base.mesh, mesh.mesh));
    REQUIRE(bound.attachments.Size() == 1);
    const PolyteAttachment& moved = bound.attachments[0];
    CHECK(moved.influenceCount == 2 && moved.bones[0] == 5 && moved.weights[0] == 200 &&
          moved.bones[1] == 1 && moved.weights[1] == 55);
    CHECK(moved.transform.origin == attachment.transform.origin);
}

// 영향이 다섯인 붙임이 있으면 정점마다의 칸이 여덟이 된다.
TEST(SkinnedPolyteAssembly_BindWidensTheInfluences) {
    SystemAllocator allocator;
    SkinnedMeshBuildResult mesh(allocator);
    grid::SkinGrid shape;
    shape.high = true;
    REQUIRE(grid::MakeSkinGrid(shape, mesh));
    REQUIRE(mesh.influencesPerVertex == MeshCookedInfluencesLow);
    const BoneInfluence bones[] = {{0, 20000}, {1, 15000}, {2, 12000}, {3, 10000}, {4, 8535}};
    const PolyteAttachment attachment = AttachmentAt(0, 5.0f, bones);
    SkinnedAssembly bound(allocator);
    REQUIRE(
        BindSkinnedAssembly(mesh, Span<const PolyteAttachment>(&attachment, 1), allocator, bound));
    CHECK(bound.base.influencesPerVertex == MeshCookedInfluencesHigh);
    CHECK(KeepsBase(bound.base, mesh) && grid::IsConsistent(bound.base));
    CHECK(bound.attachments[0].influenceCount == 5 && bound.attachments[0].weights[4] == 8535);
}

// 정점의 가중치가 8 bit면 붙임의 것도 8 bit로 바꾸고 0이 된 영향을 뺀다. 뺀 본은 목록에도 없다.
TEST(SkinnedPolyteAssembly_BindQuantizesTheWeights) {
    SystemAllocator allocator;
    const BoneInfluence bones[] = {{1, BoneWeightTotal - 100}, {7, 100}};
    const PolyteAttachment attachment = AttachmentAt(0, 5.0f, bones);
    for (const bool high : {false, true}) {
        SkinnedMeshBuildResult mesh(allocator);
        grid::SkinGrid shape;
        shape.high = high;
        REQUIRE(grid::MakeSkinGrid(shape, mesh));
        SkinnedAssembly bound(allocator);
        REQUIRE(BindSkinnedAssembly(mesh, Span<const PolyteAttachment>(&attachment, 1), allocator,
                                    bound));
        const PolyteAttachment& made = bound.attachments[0];
        CHECK(made.influenceCount == (high ? 2u : 1u));
        CHECK(made.weights[0] == (high ? bones[0].weight : SkinWeightTotal8) &&
              made.weights[1] == (high ? 100 : 0));
        CHECK(bound.base.boneMap.Size() == (high ? 6u : 5u));
    }
}

TEST(SkinnedPolyteAssembly_BindRejectsWrongInput) {
    SystemAllocator allocator;
    SkinnedMeshBuildResult mesh(allocator);
    REQUIRE(grid::MakeSkinGrid(grid::SkinGrid{}, mesh));
    const auto error = [&](const PolyteAttachment& attachment) noexcept {
        SkinnedAssembly bound(allocator);
        auto done = BindSkinnedAssembly(mesh, Span<const PolyteAttachment>(&attachment, 1),
                                        allocator, bound);
        return done ? ErrorCode::None : done.Error();
    };
    PolyteAttachment attachment = AttachmentAt(0, 5.0f, First);
    CHECK(error(attachment) == ErrorCode::None);
    attachment.influenceCount = 0;
    CHECK(error(attachment) == ErrorCode::InvalidArgument);
    attachment.influenceCount = PolyteMaxInfluences + 1;
    CHECK(error(attachment) == ErrorCode::InvalidArgument);
    attachment.influenceCount = 1;
    (void)mesh.influences.TryPopBack();
    CHECK(error(attachment) == ErrorCode::InvalidArgument);
}

// 바탕은 그대로이고 부품은 새 섹션이다. 같은 슬롯을 쓰는 바탕의 섹션과 합치지 않는다. 붙인 정점은
// 프로필마다도 붙임의 본을 따라간다. 섹션마다 정점이 이어진다.
TEST(SkinnedPolyteAssembly_AppendsPartsAsNewSections) {
    Scene scene;
    REQUIRE(scene.ready);
    SkinnedAssemblyLods lods(scene.allocator);
    REQUIRE(scene.Build(Settings(1.0f), lods));
    CHECK(lods.issue == PolyteCookIssue::None && lods.limitedTriangles == 0);
    CHECK(PartTriangleCount(lods.lod0, scene.base) == PartTriangles * 2);
    CHECK(PartTriangleCount(lods.expanded, scene.base) != 0 &&
          PartTriangleCount(lods.expanded, scene.base) <= PartTriangles * 2);
    const uint32 baseVertices = scene.base.mesh.VertexCount();
    for (const SkinnedMeshBuildResult* skin : {&lods.lod0, &lods.expanded}) {
        const StaticMeshBuildResult& mesh = skin->mesh;
        CHECK(grid::IsConsistent(*skin));
        REQUIRE(mesh.sections.Size() == 4 && mesh.texCoordChannels == 2);
        CHECK(mesh.sections[2].materialIndex == 3 && mesh.sections[3].materialIndex == 9);
        CHECK(mesh.sections[2].castShadow && mesh.sections[3].castShadow);
        CHECK(mesh.sections[2].triangleCount != 0 && mesh.sections[3].triangleCount != 0);
        CHECK(KeepsBase(*skin, scene.base));
        CHECK(math::Abs(mesh.bounds.boxMin.x) < 1.0e-3 && math::Abs(mesh.bounds.boxMin.y) < 1.0e-3);
        CHECK(math::Abs(mesh.bounds.boxMax.x - double{SecondPlace + PartSize}) < 1.0e-3);
        CHECK(mesh.bounds.sphereRadius >= 1000.0);
        const uint32 vertices = mesh.VertexCount();
        uint32 wrong = 0;
        for (uint32 vertex = 0; vertex < vertices; ++vertex) {
            const Vec2 second = mesh.texCoords[usize{vertices} + vertex];
            if (vertex < baseVertices) {
                wrong += second == Vec2(0.0f, 0.0f) ? 0 : 1;
                continue;
            }

            const bool far = mesh.positions[vertex].x > 1500.0f;
            const Span<const BoneInfluence> bones =
                far ? Span<const BoneInfluence>(Second) : Span<const BoneInfluence>(First);
            wrong += Follows(*skin, skin->influences, vertex, bones) &&
                             Follows(*skin, skin->profiles[0].influences, vertex, bones)
                         ? 0
                         : 1;
            // 부품의 채널 1은 u가 2에서 3까지다. 색이 없으므로 흰색이다.
            const Vec4 color = mesh.colors[vertex];
            wrong += second.x >= 2.0f && color.x == 1.0f && color.y == 1.0f && color.z == 1.0f &&
                             color.w == 1.0f
                         ? 0
                         : 1;
        }

        CHECK(wrong == 0);
    }
}

// 부품에만 정점 색이 있으면 바탕이 흰색이다. 부품의 UV 채널이 적으면 부품 쪽을 0으로 채운다.
TEST(SkinnedPolyteAssembly_FillsWhatThePartOrTheBaseLacks) {
    Scene scene(0, true);
    REQUIRE(scene.ready);
    scene.assembly.base.mesh.colors.Clear();
    SkinnedAssemblyLods lods(scene.allocator);
    REQUIRE(scene.Build(Settings(1.0f), lods));
    const StaticMeshBuildResult& mesh = lods.lod0.mesh;
    CHECK(grid::IsConsistent(lods.lod0));
    REQUIRE(mesh.texCoordChannels == 1 && mesh.colors.Size() == mesh.positions.Size());
    const uint32 baseVertices = scene.base.mesh.VertexCount();
    uint32 wrong = 0;
    for (uint32 vertex = 0; vertex < mesh.VertexCount(); ++vertex) {
        const bool base = vertex < baseVertices;
        wrong += mesh.colors[vertex].x == (base ? 1.0f : 0.0f) ? 0 : 1;
        wrong += base || mesh.texCoords[vertex] == Vec2(0.0f, 0.0f) ? 0 : 1;
    }

    CHECK(wrong == 0);
}

// 대체 메시 설정은 LOD 0의 부품에만 듣고, 뒤 LOD의 기준은 그대로다.
TEST(SkinnedPolyteAssembly_FallbackSettingsReduceOnlyTheParts) {
    Scene scene;
    REQUIRE(scene.ready);
    SkinnedAssemblyLods full(scene.allocator);
    SkinnedAssemblyLods reduced(scene.allocator);
    VirtualGeometrySettings voxels = Settings(0.1f);
    voxels.shapePreservation = VirtualGeometryShapePreservation::Voxelize;
    REQUIRE(scene.Build(Settings(1.0f), full) && scene.Build(voxels, reduced));
    const uint32 parts = PartTriangleCount(reduced.lod0, scene.base);
    CHECK(parts != 0 && parts <= PartTriangles / 2 && reduced.limitedTriangles == 0);
    CHECK(KeepsBase(reduced.lod0, scene.base) && grid::IsConsistent(reduced.lod0));
    CHECK(reduced.lod0.mesh.maxDeviation > scene.base.mesh.maxDeviation);
    CHECK(grid::SameShape(full.expanded.mesh, reduced.expanded.mesh) &&
          grid::SameSkins(full.expanded, reduced.expanded));
}

// 삼각형이 상한을 넘으면 부품을 더 줄이고 남은 수를 알린다.
TEST(SkinnedPolyteAssembly_LimitsTheTrianglesOfTheParts) {
    Scene scene;
    REQUIRE(scene.ready);
    constexpr uint32 Limit = 1000;
    SkinnedAssemblyLods lods(scene.allocator);
    REQUIRE(scene.Build(Settings(1.0f), lods, Limit));
    const uint32 parts = PartTriangleCount(lods.lod0, scene.base);
    CHECK(parts != 0 && parts <= Limit && lods.limitedTriangles == parts);
    CHECK(PartTriangleCount(lods.expanded, scene.base) <= Limit);
    CHECK(KeepsBase(lods.lod0, scene.base) && grid::IsConsistent(lods.lod0));
}

// 삼각형이 없는 부품뿐이면 바탕 그대로다.
TEST(SkinnedPolyteAssembly_EmptyPartsAddNothing) {
    Scene scene;
    REQUIRE(scene.ready);
    const StaticMeshBuildResult nothing(scene.allocator);
    scene.shapes[0].mesh = &nothing;
    SkinnedAssemblyLods lods(scene.allocator);
    REQUIRE(scene.Build(Settings(1.0f), lods));
    CHECK(lods.issue == PolyteCookIssue::None && lods.limitedTriangles == 0);
    for (const SkinnedMeshBuildResult* skin : {&lods.lod0, &lods.expanded}) {
        CHECK(grid::SameShape(skin->mesh, scene.base.mesh) && KeepsBase(*skin, scene.base));
    }
}

TEST(SkinnedPolyteAssembly_RejectsWrongInput) {
    Scene scene;
    REQUIRE(scene.ready);
    const auto error = [&]() noexcept {
        SkinnedAssemblyLods lods(scene.allocator);
        auto done = scene.Build(Settings(1.0f), lods);
        return done ? ErrorCode::None : done.Error();
    };
    scene.assembly.attachments[1].part = 1;
    CHECK(error() == ErrorCode::InvalidArgument);
    scene.assembly.attachments[1].part = 0;
    scene.assembly.attachments[1].transform.axisY = Vec3(0.0f, 0.0f, 0.0f);
    CHECK(error() == ErrorCode::InvalidArgument);
    scene.assembly.attachments[1].transform.axisY = Vec3(0.0f, 1.0f, 0.0f);
    CHECK(error() == ErrorCode::None);

    MeshPolyteBuild built(scene.allocator);
    VirtualGeometrySettings settings = Settings(1.0f);
    settings.shapePreservation = VirtualGeometryShapePreservation::Voxelize;
    settings.voxelLevel = -1;
    auto wrong = BuildSkinnedAssemblyPolyte(scene.assembly, scene.shapes, scene.base.mesh, settings,
                                            nullptr, scene.allocator, built);
    CHECK(!wrong && wrong.Error() == ErrorCode::InvalidArgument);
}

// 바탕과 부품의 계층이다. 섹션과 본의 번호는 LOD와 같다. 대체 메시는 없다.
TEST(SkinnedPolyteAssembly_BuildsTheHierarchy) {
    Scene scene;
    REQUIRE(scene.ready);
    SkinnedAssemblyLods lods(scene.allocator);
    REQUIRE(scene.Build(Settings(1.0f), lods));
    MeshPolyteBuild built(scene.allocator);
    REQUIRE(BuildSkinnedAssemblyPolyte(scene.assembly, scene.shapes, lods.expanded.mesh,
                                       Settings(1.0f), nullptr, scene.allocator, built));
    CHECK(built.issue == PolyteCookIssue::None && !built.hasFallback);
    CHECK(built.leafTriangles == uint64{grid::Triangles(scene.base)} + PartTriangles * 2);
    CHECK(built.encoded.boneCount == scene.assembly.base.boneMap.Size());
    CHECK(built.encoded.format.influences != 0 && built.encoded.format.texCoordChannels == 2);
    CHECK(built.encoded.attachments.Size() == 2 && built.encoded.subtrees.Size() == 1);
    CHECK(built.unmergedParts.IsEmpty() && !built.keptSmallParts);
    REQUIRE(built.uvDensities.Size() == 4 * MeshUvDensityChannels);
    for (usize section = 0; section < 4; ++section) {
        CHECK(built.uvDensities[section * MeshUvDensityChannels] > 0.0f);
    }
}

// 스레드 수와 관계없이 bit까지 같다.
TEST(SkinnedPolyteAssembly_ThreadsDoNotChangeTheResult) {
    Scene scene;
    REQUIRE(scene.ready);
    WorkerScheduler scheduler(scene.allocator);
    WorkerSchedulerConfig config;
    config.workerCount = 4;
    REQUIRE(scheduler.Start(config));
    SkinnedAssemblyLods single(scene.allocator);
    SkinnedAssemblyLods threaded(scene.allocator);
    MeshPolyteBuild singlePolyte(scene.allocator);
    MeshPolyteBuild threadedPolyte(scene.allocator);
    const VirtualGeometrySettings settings = Settings(0.3f);
    const bool built =
        scene.Build(settings, single) &&
        scene.Build(settings, threaded, MeshAssemblyMaxTriangles, &scheduler) &&
        BuildSkinnedAssemblyPolyte(scene.assembly, scene.shapes, single.expanded.mesh, settings,
                                   nullptr, scene.allocator, singlePolyte) &&
        BuildSkinnedAssemblyPolyte(scene.assembly, scene.shapes, threaded.expanded.mesh, settings,
                                   &scheduler, scene.allocator, threadedPolyte);
    REQUIRE(scheduler.Shutdown());
    REQUIRE(built);
    CHECK(grid::SameShape(single.lod0.mesh, threaded.lod0.mesh) &&
          grid::SameSkins(single.lod0, threaded.lod0));
    CHECK(grid::SameShape(single.expanded.mesh, threaded.expanded.mesh) &&
          grid::SameSkins(single.expanded, threaded.expanded));
    CHECK(grid::SameArray(singlePolyte.encoded.pageWords, threadedPolyte.encoded.pageWords) &&
          grid::SameArray(singlePolyte.uvDensities, threadedPolyte.uvDensities));
}

// 본을 맞추는 동안 할당이 몇 번째에 실패해도 OutOfMemory다.
TEST(SkinnedPolyteAssembly_BindReportsFailedAllocations) {
    SystemAllocator allocator;
    SkinnedMeshBuildResult mesh(allocator);
    REQUIRE(grid::MakeSkinGrid(grid::SkinGrid{}, mesh));
    const PolyteAttachment attachment = AttachmentAt(0, 5.0f, Second);
    test::NFailAllocator failing(allocator);
    bool finished = false;
    for (usize fail = 1; !finished && fail <= MaxFailedAllocations; ++fail) {
        failing.FailOnAttempt(fail);
        SkinnedAssembly bound(failing);
        auto done =
            BindSkinnedAssembly(mesh, Span<const PolyteAttachment>(&attachment, 1), failing, bound);
        finished = done.IsOk();
        CHECK(finished || done.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(finished);
}

} // namespace skinned_mesh_polyte_assembly_tests_file
