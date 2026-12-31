#include "StaticMeshAssemblyScene.h"

#include "../Private/ReferencedMeshBuild.h"
#include "../Private/StaticMeshCookAssembly.h"
#include "../Private/StaticMeshCookReference.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <Core/Math/Float16.h>
#include <MeshTools/StaticMeshBakeLods.h>
#include <MeshTools/StaticMeshBakeOccluder.h>
#include <MeshTools/StaticMeshBakeShapeKey.h>
#include <MeshTools/StaticMeshLightmapRules.h>
#include <MeshTools/StaticMeshLodAdjustment.h>
#include <Platform/Memory.h>
#include <Task/WorkerScheduler.h>

// 조립 메시의 굽기 모양이다(Docs/Design/Ignis 14.8.9절): 읽기와 빌드 나누기, 펼친 메시, 모양 키,
// 읽은 에셋.
using namespace rocks;
namespace static_mesh_bake_occluder_tests_file {

using namespace rocks::test::static_mesh_cook_test;

namespace {

constexpr uint32 RootTriangles = SphereTriangleCount(RootSegments);
constexpr uint32 PartTriangles = SphereTriangleCount(PartSegments);

template <typename T>
bool Same(const Array<T>& left, const Array<T>& right) noexcept {
    return left.Size() == right.Size() &&
           (left.IsEmpty() ||
            platform::MemoryEquals(left.Data(), right.Data(), left.Size() * sizeof(T)));
}

bool Same(const StaticMeshBuildResult& left, const StaticMeshBuildResult& right) noexcept {
    if (left.sections.Size() != right.sections.Size()) {
        return false;
    }

    for (usize index = 0; index < left.sections.Size(); ++index) {
        const MeshBuildSection& a = left.sections[index];
        const MeshBuildSection& b = right.sections[index];
        if (a.materialIndex != b.materialIndex || a.firstIndex != b.firstIndex ||
            a.triangleCount != b.triangleCount || a.castShadow != b.castShadow) {
            return false;
        }
    }

    const MeshBuildBounds& a = left.bounds;
    const MeshBuildBounds& b = right.bounds;
    return Same(left.positions, right.positions) && Same(left.normals, right.normals) &&
           Same(left.tangents, right.tangents) && Same(left.binormalSigns, right.binormalSigns) &&
           left.texCoordChannels == right.texCoordChannels &&
           Same(left.texCoords, right.texCoords) && Same(left.colors, right.colors) &&
           Same(left.indices, right.indices) && a.boxMin == b.boxMin && a.boxMax == b.boxMax &&
           a.sphereRadius == b.sphereRadius;
}

// 정점의 x가 split보다 큰 삼각형의 수다.
uint32 TrianglesBeyond(const StaticMeshBuildResult& mesh, float split) noexcept {
    uint32 count = 0;
    for (usize corner = 0; corner < mesh.indices.Size(); corner += 3) {
        count += mesh.positions[mesh.indices[corner]].x > split ? 1 : 0;
    }

    return count;
}

// 모든 패키지의 bulk를 찾는 원본이다. 빌드가 목록에 있는 것만 읽는지도 본다.
class ListedBulkSource final : public PackageBulkSource {
public:
    ListedBulkSource(AssemblyScene& scene, const StaticMeshBakeOccluderInput& input) noexcept
        : scene_(scene), bulks_(scene.allocator) {
        listed_ = input.ListBulks(bulks_).IsOk();
    }

    bool IsListed() const noexcept {
        return listed_;
    }

    usize Count() const noexcept {
        return bulks_.Size();
    }

    // 같은 것이 두 번 있는지다.
    bool HasRepeats() const noexcept {
        for (usize index = 0; index < bulks_.Size(); ++index) {
            for (usize other = 0; other < index; ++other) {
                if (bulks_[index].package == bulks_[other].package &&
                    bulks_[index].ref == bulks_[other].ref) {
                    return true;
                }
            }
        }

        return false;
    }

    Result<Span<const uint8>> ReadBulk(const BulkDataRef& ref) noexcept override {
        for (const StaticMeshBakeBulk& bulk : bulks_) {
            if (bulk.ref == ref) {
                return SourceOf(bulk.package).ReadBulk(ref);
            }
        }

        return Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
    }

private:
    PackageBulkSource& SourceOf(AssetId package) noexcept {
        if (PartAsset* part = scene_.Find(package)) {
            return part->bulk;
        }

        return package == scene_.otherAsset ? scene_.otherBulk : scene_.sourceBulk;
    }

    AssemblyScene& scene_;
    Array<StaticMeshBakeBulk> bulks_;
    bool listed_ = false;
};

// 읽은 결과다.
struct ReadResult {
    explicit ReadResult(Allocator& allocator) noexcept : input(allocator), dependencies(allocator) {
    }

    bool HasDependency(uint64 id) const noexcept {
        for (const AssetId& asset : dependencies) {
            if (asset == MeshId(id)) {
                return true;
            }
        }

        return false;
    }

    StaticMeshBakeOccluderInput input;
    Array<AssetId> dependencies;
    AssetDiagnostic failure;
    ErrorCode error = ErrorCode::None;
};

bool Read(AssemblyScene& scene, ReadResult& out) noexcept {
    CookOut diagnostics(scene.allocator);
    CookContext context = scene.MakeContext(diagnostics, &scene.opener);
    auto read = ReadStaticMeshBakeOccluder(context, scene.mesh, out.input, out.dependencies);
    out.failure = diagnostics.failure;
    out.error = read ? ErrorCode::None : read.Error();
    return read.IsOk();
}

ContentHash KeyOf(AssemblyScene& scene) noexcept {
    ReadResult read(scene.allocator);
    CHECK(Read(scene, read));
    return read.input.ShapeKey();
}

bool Build(AssemblyScene& scene, const StaticMeshBakeOccluderInput& input,
           StaticMeshBuildResult& out, WorkerScheduler* scheduler = nullptr) noexcept {
    ListedBulkSource bulk(scene, input);
    return bulk.IsListed() &&
           BuildStaticMeshBakeOccluder(input, bulk, scene.names, scheduler,
                                       scheduler != nullptr ? &scene.allocator : nullptr, out)
               .IsOk();
}

// 쿠킹이 LOD 0 대신 쓰는 펼친 메시다. UV만 굽기처럼 반올림한다.
bool BuildCooked(AssemblyScene& scene, StaticMeshBuildResult& out) noexcept {
    CookOut diagnostics(scene.allocator);
    CookContext context = scene.MakeContext(diagnostics, &scene.opener);
    mesh_cook::ReferencedMeshInput own;
    StaticMeshBuildResult base(scene.allocator);
    Array<MeshSectionInfo> sections(scene.allocator);
    if (!mesh_cook::ResolveReferencedMesh(context, scene.names, Name(), scene.mesh, scene.mesh,
                                          mesh_cook::ReferencedMeshLod::Own, own) ||
        !mesh_cook::BuildReferencedLod(context, scene.names, own, base, sections)) {
        return false;
    }

    mesh_cook::MeshAssemblyInput assembly(scene.allocator);
    Array<mesh_cook::MeshDisplacementSource> displacement(scene.allocator);
    mesh_cook::MeshPolyteBuild built(scene.allocator);
    if (!mesh_cook::CollectMeshAssembly(context, scene.names, Name(), scene.mesh, assembly) ||
        !mesh_cook::CollectMeshDisplacement(context, scene.mesh, own.build->settings,
                                            displacement) ||
        !mesh_cook::BuildStaticMeshAssembly(context, scene.names, base, own.build->settings,
                                            displacement.View(), assembly, built, out)) {
        return false;
    }

    for (Vec2& uv : out.texCoords) {
        uv.x = Float16::FromFloat(uv.x).ToFloat();
        uv.y = Float16::FromFloat(uv.y).ToFloat();
    }

    return true;
}

// 읽고 빌드한 것이 쿠킹의 펼친 메시와 같고, scheduler가 있어도 같다.
bool MatchesCook(AssemblyScene& scene, StaticMeshBuildResult& out) noexcept {
    ReadResult read(scene.allocator);
    StaticMeshBuildResult cooked(scene.allocator);
    if (!Read(scene, read) || !Build(scene, read.input, out) || !BuildCooked(scene, cooked)) {
        return false;
    }

    WorkerScheduler scheduler(scene.allocator);
    StaticMeshBuildResult threaded(scene.allocator);
    if (!scheduler.Start({.workerCount = 2}) || !Build(scene, read.input, threaded, &scheduler)) {
        return false;
    }

    return !out.indices.IsEmpty() && Same(out, cooked) && Same(threaded, cooked);
}

} // namespace

// 부품까지 펼친 메시로 빛을 가린다. 라이트맵 LOD는 바탕뿐이고 라이트맵 UV가 없다.
TEST(StaticMeshBakeOccluder_HoldsTheParts) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(150));
    const ObjectHandle part = scene.AddMesh(151, PartRadius);
    REQUIRE(!part.IsNull() && scene.Attach(scene.mesh, part, At(100.0)));
    StaticMeshBuildResult whole(scene.allocator);
    REQUIRE(MatchesCook(scene, whole));
    CHECK(TrianglesBeyond(whole, 60.0f) != 0 && TrianglesBeyond(whole, 60.0f) <= PartTriangles);
    CHECK(whole.bounds.boxMax.x > 109.0 && whole.bounds.boxMax.x < 111.0);
    CHECK(whole.texCoordChannels == 1);

    Array<StaticMeshBuildResult> lods(scene.allocator);
    REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
        return BuildStaticMeshBakeLods(value, scene.sourceBulk, scene.names, {}, lods).IsOk();
    }));
    REQUIRE(lods.Size() == 1);
    CHECK(lods[0].indices.Size() / 3 == RootTriangles && lods[0].texCoordChannels == 1);
}

// 읽은 뒤에는 메시와 패키지가 없어도 빌드한다.
TEST(StaticMeshBakeOccluder_BuildsAfterTheMeshesChange) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(152));
    const ObjectHandle part = scene.AddMesh(153, PartRadius);
    REQUIRE(!part.IsNull() && scene.Attach(scene.mesh, part, At(100.0)));
    ReadResult read(scene.allocator);
    REQUIRE(Read(scene, read));
    StaticMeshBuildResult before(scene.allocator);
    REQUIRE(Build(scene, read.input, before));

    const auto erase = [](StaticMesh& value) noexcept {
        value.sourceLods.Clear();
        value.assembly.attachments.Clear();
        value.virtualGeometry = VirtualGeometrySettings{};
        return true;
    };
    REQUIRE(scene.Edit(erase) && scene.EditMesh(part, erase));
    StaticMeshBuildResult after(scene.allocator);
    REQUIRE(Build(scene, read.input, after));
    CHECK(Same(before, after));
}

// 중첩된 조립, 바탕이 빈 조립, voxel, 여러 슬롯 대응도 쿠킹과 같다.
TEST(StaticMeshBakeOccluder_NestedMatchesTheCook) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.Make(154));
    const ObjectHandle leaf = scene.AddMesh(155, PartRadius);
    const ObjectHandle branch = scene.AddMesh(156, PartRadius * 2.0f);
    const ObjectHandle bundle = scene.AddMesh(157, 0.0f);
    REQUIRE(!leaf.IsNull() && !branch.IsNull() && !bundle.IsNull());
    REQUIRE(scene.Attach(branch, leaf, At(60.0)) && scene.Attach(bundle, branch, At(0.0)));
    REQUIRE(scene.Attach(scene.mesh, bundle, Scaled(Vec3d(2.0, 1.0, 1.0), 200.0)) &&
            scene.Attach(scene.mesh, bundle, At(-200.0)) &&
            scene.Attach(scene.mesh, leaf, At(0.0, 100.0)));
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.sourceLods.Clear();
        return true;
    }));
    StaticMeshBuildResult mesh(scene.allocator);
    REQUIRE(MatchesCook(scene, mesh));
    CHECK(mesh.indices.Size() / 3 <= PartTriangles * 5);

    // 잎은 두 길로 들어오지만 원본은 한 번만 읽는다.
    ReadResult read(scene.allocator);
    REQUIRE(Read(scene, read));
    const ListedBulkSource bulks(scene, read.input);
    CHECK(bulks.IsListed() && bulks.Count() != 0 && !bulks.HasRepeats());
    CHECK(read.dependencies.Size() == 3 && read.HasDependency(155) && read.HasDependency(156) &&
          read.HasDependency(157));

    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.virtualGeometry.shapePreservation = VirtualGeometryShapePreservation::Voxelize;
        value.virtualGeometry.numRays = 1;
        return true;
    }));
    StaticMeshBuildResult voxels(scene.allocator);
    CHECK(MatchesCook(scene, voxels));
}

// 바탕과 부품을 미는 높이 그림을 따른다. 높이 텍스처도 읽은 에셋이다.
TEST(StaticMeshBakeOccluder_Displaces) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(158));
    const ObjectHandle part = scene.AddMesh(159, PartRadius);
    const float heights[] = {1.0f, 1.0f, 1.0f, 1.0f};
    REQUIRE(!part.IsNull() && scene.MakeHeightTexture(160, 2, 2, heights) &&
            scene.Attach(scene.mesh, part, At(100.0)));
    const ContentHash plain = KeyOf(scene);
    REQUIRE(scene.Displace(part, 0));
    const ContentHash displacedPart = KeyOf(scene);
    CHECK(displacedPart != plain);
    REQUIRE(scene.Displace(scene.mesh, 0));
    const ContentHash displacedBoth = KeyOf(scene);
    CHECK(displacedBoth != displacedPart);
    StaticMeshBuildResult mesh(scene.allocator);
    REQUIRE(MatchesCook(scene, mesh));
    CHECK(mesh.bounds.boxMin.x < -54.0 && mesh.bounds.boxMax.x > 114.0);
    ReadResult read(scene.allocator);
    REQUIRE(Read(scene, read));
    CHECK(read.dependencies.Size() == 2 && read.HasDependency(159) && read.HasDependency(160));

    REQUIRE(scene.Displace(part, 0, 4.0f));
    CHECK(KeyOf(scene) != displacedBoth);
    REQUIRE(scene.Displace(part, 0));
    CHECK(KeyOf(scene) == displacedBoth);
    REQUIRE(scene.EditMesh(part, [](StaticMesh& value) noexcept {
        value.virtualGeometry.trimRelativeError = 0.03f;
        return true;
    }));
    CHECK(KeyOf(scene) != displacedBoth);

    // 메시에 없는 UV 채널은 빌드해야 안다.
    REQUIRE(scene.Displace(part, 3));
    ReadResult wrong(scene.allocator);
    REQUIRE(Read(scene, wrong));
    ListedBulkSource bulk(scene, wrong.input);
    StaticMeshBuildResult none(scene.allocator);
    AssetDiagnostic failure;
    auto built = BuildStaticMeshBakeOccluder(wrong.input, bulk, scene.names, nullptr, nullptr, none,
                                             &failure);
    CHECK(!built && built.Error() == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::InvalidSetting && failure.related == MeshId(159));
    CHECK(none.positions.IsEmpty());
}

// 모양을 바꾸는 값마다 키가 달라지고, 되돌리면 같다. 모양과 관계없는 값에는 그대로다.
TEST(StaticMeshBakeOccluder_ShapeKey) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(161));
    const ObjectHandle part = scene.AddMesh(162, PartRadius);
    REQUIRE(!part.IsNull() && scene.Attach(scene.mesh, part, At(100.0)));
    for (const ObjectHandle mesh : {scene.mesh, part}) {
        REQUIRE(scene.EditMesh(mesh, [](StaticMesh& value) noexcept {
            return value.sectionInfo.TryPushBack(MeshSectionInfoEntry{}).IsOk();
        }));
    }

    const ContentHash first = KeyOf(scene);
    CHECK(first != ContentHash{});
    using Change = void (*)(StaticMesh&) noexcept;
    const auto keyWith = [&](ObjectHandle mesh, Change change, Change undo) noexcept {
        const auto apply = [&](Change edit) noexcept {
            CHECK(scene.EditMesh(mesh, [&](StaticMesh& value) noexcept {
                edit(value);
                return true;
            }));
        };
        apply(change);
        const ContentHash changed = KeyOf(scene);
        apply(undo);
        CHECK(KeyOf(scene) == first);
        return changed;
    };
    CHECK(keyWith(
              scene.mesh,
              [](StaticMesh& value) noexcept {
                  value.assembly.attachments[0].transform.translation.y = 1.0;
              },
              [](StaticMesh& value) noexcept {
                  value.assembly.attachments[0].transform.translation.y = 0.0;
              }) != first);
    CHECK(keyWith(
              scene.mesh,
              [](StaticMesh& value) noexcept { value.virtualGeometry.trimRelativeError = 0.1f; },
              [](StaticMesh& value) noexcept { value.virtualGeometry.trimRelativeError = 0.0f; }) !=
          first);
    CHECK(keyWith(
              scene.mesh, [](StaticMesh& value) noexcept { value.virtualGeometry.lerpUvs = false; },
              [](StaticMesh& value) noexcept { value.virtualGeometry.lerpUvs = true; }) != first);
    CHECK(keyWith(
              scene.mesh,
              [](StaticMesh& value) noexcept { value.virtualGeometry.explicitTangents = true; },
              [](StaticMesh& value) noexcept { value.virtualGeometry.explicitTangents = false; }) !=
          first);
    CHECK(keyWith(
              scene.mesh,
              [](StaticMesh& value) noexcept { value.virtualGeometry.keepPercentTriangles = 0.5f; },
              [](StaticMesh& value) noexcept {
                  value.virtualGeometry.keepPercentTriangles = 1.0f;
              }) != first);
    CHECK(keyWith(
              scene.mesh,
              [](StaticMesh& value) noexcept { value.virtualGeometry.maxEdgeLengthFactor = 2.0f; },
              [](StaticMesh& value) noexcept {
                  value.virtualGeometry.maxEdgeLengthFactor = 0.0f;
              }) != first);
    CHECK(keyWith(
              scene.mesh,
              [](StaticMesh& value) noexcept {
                  value.virtualGeometry.shapePreservation =
                      VirtualGeometryShapePreservation::PreserveArea;
              },
              [](StaticMesh& value) noexcept {
                  value.virtualGeometry.shapePreservation = VirtualGeometryShapePreservation::None;
              }) != first);
    for (const ObjectHandle mesh : {scene.mesh, part}) {
        CHECK(keyWith(
                  mesh,
                  [](StaticMesh& value) noexcept {
                      value.sourceLods[0].build.buildScale = Vec3d(2.0, 2.0, 2.0);
                  },
                  [](StaticMesh& value) noexcept {
                      value.sourceLods[0].build.buildScale = Vec3d(1.0, 1.0, 1.0);
                  }) != first);
        CHECK(keyWith(
                  mesh,
                  [](StaticMesh& value) noexcept {
                      value.sourceLods[0].reduction.percentTriangles = 0.5f;
                  },
                  [](StaticMesh& value) noexcept {
                      value.sourceLods[0].reduction.percentTriangles = 1.0f;
                  }) != first);
        CHECK(keyWith(
                  mesh,
                  [](StaticMesh& value) noexcept { value.sectionInfo[0].info.materialIndex = 1; },
                  [](StaticMesh& value) noexcept {
                      value.sectionInfo[0].info.materialIndex = 0;
                  }) != first);
        // 그림자, 충돌, 라이트맵 설정은 모양이 아니다.
        CHECK(keyWith(
                  mesh,
                  [](StaticMesh& value) noexcept {
                      value.sectionInfo[0].info.castShadow = false;
                      value.sectionInfo[0].info.enableCollision = false;
                      value.lightMapResolution = 256;
                      value.lodForCollision = 1;
                  },
                  [](StaticMesh& value) noexcept {
                      value.sectionInfo[0].info = MeshSectionInfo{};
                      value.lightMapResolution = StaticMeshDefaultLightMapResolution;
                      value.lodForCollision = 0;
                  }) == first);
    }

    // 정밀도, 대체 메시, voxel 설정은 펼친 메시를 바꾸지 않는다.
    CHECK(keyWith(
              scene.mesh,
              [](StaticMesh& value) noexcept {
                  value.virtualGeometry.positionPrecision = 2;
                  value.virtualGeometry.fallbackPercentTriangles = 0.25f;
                  value.virtualGeometry.voxelLevel = 3;
                  value.virtualGeometry.numRays = 4;
              },
              [](StaticMesh& value) noexcept {
                  const VirtualGeometrySettings defaults;
                  value.virtualGeometry.positionPrecision = defaults.positionPrecision;
                  value.virtualGeometry.fallbackPercentTriangles = 1.0f;
                  value.virtualGeometry.voxelLevel = defaults.voxelLevel;
                  value.virtualGeometry.numRays = defaults.numRays;
              }) == first);
}

// 부품의 LOD 그룹도 대상 프로파일의 보정을 따른다. 그룹이 없으면 프로파일과 관계없다.
TEST(StaticMeshBakeOccluder_FollowsThePartsLodGroup) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(163));
    const ObjectHandle part = scene.AddMesh(164, PartRadius);
    REQUIRE(!part.IsNull() && scene.Attach(scene.mesh, part, At(100.0)));
    ReadResult plain(scene.allocator);
    REQUIRE(Read(scene, plain));
    CHECK(!plain.input.UsesLodGroup());
    auto name = scene.names.TryIntern("Prop");
    REQUIRE(name);
    REQUIRE(scene.EditMesh(part, [&](StaticMesh& value) noexcept {
        value.lodGroup = name.Value();
        return true;
    }));
    ReadResult grouped(scene.allocator);
    REQUIRE(Read(scene, grouped));
    CHECK(grouped.input.UsesLodGroup() && grouped.input.ShapeKey() == plain.input.ShapeKey());

    MeshLodGroup group(scene.allocator);
    group.basePercentTrianglesScale = 0.5f;
    String key(scene.allocator);
    REQUIRE(key.TryAppend("Prop"));
    REQUIRE(scene.profile.meshLodGroups.InsertOrAssign(Move(key), Move(group)).IsOk());
    ReadResult adjusted(scene.allocator);
    REQUIRE(Read(scene, adjusted));
    CHECK(adjusted.input.ShapeKey() != plain.input.ShapeKey());
}

// 실패해도 그때까지 읽은 에셋을 준다. 그것을 고치면 다시 읽을 수 있다.
TEST(StaticMeshBakeOccluder_ReportsWhatItReadBeforeFailing) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(165));
    const ObjectHandle part = scene.AddMesh(166, PartRadius);
    const ObjectHandle hollow = scene.AddMesh(167, 0.0f);
    REQUIRE(!part.IsNull() && !hollow.IsNull() && scene.Attach(scene.mesh, part, At(100.0)) &&
            scene.Attach(scene.mesh, hollow, At(-100.0)));
    ReadResult hollowRead(scene.allocator);
    CHECK(!Read(scene, hollowRead));
    CHECK(hollowRead.failure.code == AssetDiagnosticCode::InvalidSource &&
          hollowRead.failure.related == MeshId(167));
    CHECK(!hollowRead.input.IsRead() && hollowRead.HasDependency(166) &&
          hollowRead.HasDependency(167));

    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.assembly.attachments[1].part = 0;
        value.virtualGeometry.shapePreservation = VirtualGeometryShapePreservation::Voxelize;
        value.virtualGeometry.numRays = -1;
        return true;
    }));
    // 틀린 voxel 설정은 읽을 때 안다. 색인 항목이 없는 문맥에서도 오류로 끝난다.
    CookOut diagnostics(scene.allocator);
    CookContext context = scene.MakeContext(diagnostics, &scene.opener);
    context.entry = nullptr;
    StaticMeshBakeOccluderInput input(scene.allocator);
    Array<AssetId> dependencies(scene.allocator);
    CHECK(!ReadStaticMeshBakeOccluder(context, scene.mesh, input, dependencies));
    CHECK(diagnostics.failure.code == AssetDiagnosticCode::InvalidSetting);
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.virtualGeometry.numRays = 0;
        value.assembly.attachments[0].part = 9;
        return true;
    }));
    CHECK(!ReadStaticMeshBakeOccluder(context, scene.mesh, input, dependencies));
    CHECK(diagnostics.failure.code == AssetDiagnosticCode::InvalidSetting);

    // 색인에 없는 새 메시도 읽고 빌드한다.
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.assembly.attachments[0].part = 0;
        return true;
    }));
    REQUIRE(ReadStaticMeshBakeOccluder(context, scene.mesh, input, dependencies));
    StaticMeshBuildResult mesh(scene.allocator);
    CHECK(Build(scene, input, mesh));
}

// 조립 메시는 이 길로만 읽는다.
TEST(StaticMeshBakeOccluder_OnlyForAssemblies) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(168));
    const ObjectHandle part = scene.AddMesh(169, PartRadius);
    REQUIRE(!part.IsNull());
    ReadResult plain(scene.allocator);
    CHECK(!Read(scene, plain) && plain.error == ErrorCode::InvalidArgument);
    CHECK(plain.input.ShapeKey() == ContentHash{} && !plain.input.UsesLodGroup());
    Array<StaticMeshBakeBulk> bulks(scene.allocator);
    CHECK(plain.input.ListBulks(bulks) && bulks.IsEmpty());
    StaticMeshBuildResult none(scene.allocator);
    auto built = BuildStaticMeshBakeOccluder(plain.input, scene.sourceBulk, scene.names, nullptr,
                                             nullptr, none);
    CHECK(!built && built.Error() == ErrorCode::InvalidArgument);

    const auto keys = [&](ErrorCode& shape, ContentHash& uvs) noexcept {
        return scene.Edit([&](StaticMesh& value) noexcept {
            auto made =
                ComputeStaticMeshBakeShapeKey(*scene.editor, scene.EditorAccess(), value, {});
            shape = made ? ErrorCode::None : made.Error();
            auto uv =
                ComputeStaticMeshLightmapUvKey(*scene.editor, scene.EditorAccess(), value, {});
            uvs = uv ? uv.Value() : ContentHash{};
            return uv.IsOk();
        });
    };
    ErrorCode shapeError = ErrorCode::None;
    ContentHash alone{};
    ContentHash attached{};
    REQUIRE(keys(shapeError, alone));
    CHECK(shapeError == ErrorCode::None);
    REQUIRE(scene.Attach(scene.mesh, part, At(100.0)) && keys(shapeError, attached));
    CHECK(shapeError == ErrorCode::InvalidArgument && alone != attached);
}

// 구운 그림자의 항목이 LOD 0에만 있으므로, 자기 원본을 가진 뒤 LOD도 그것을 쓴다.
TEST(StaticMeshBakeOccluder_LaterLodsShareTheEntry) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(170));
    const ObjectHandle part = scene.AddMesh(171, PartRadius);
    REQUIRE(!part.IsNull());
    REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
        StaticMeshSourceLod lod(scene.allocator);
        lod.hasSource = true;
        return scene.StoreSphere(scene.sourceBulk, RootRadius, PartSegments, lod) &&
               value.sourceLods.TryPushBack(Move(lod)).IsOk();
    }));
    const auto cookedLod = [&](uint32& lightmapLod) noexcept {
        StaticMeshCookProcessor processor;
        CookOut out(scene.allocator);
        Loaded loaded;
        const StaticMesh* mesh = scene.CookRoot(processor, out, loaded);
        if (mesh == nullptr || mesh->renderData.lods.Size() != 2) {
            return false;
        }

        lightmapLod = mesh->renderData.lods[1].lightmapLod;
        return true;
    };
    uint32 lightmapLod = 0;
    REQUIRE(cookedLod(lightmapLod));
    CHECK(lightmapLod == 1);
    REQUIRE(scene.Attach(scene.mesh, part, At(100.0)));
    CHECK(scene.Edit(
        [](StaticMesh& value) noexcept { return StaticMeshLodsShareStaticLighting(value); }));
    REQUIRE(cookedLod(lightmapLod));
    CHECK(lightmapLod == 0);
}

} // namespace static_mesh_bake_occluder_tests_file
