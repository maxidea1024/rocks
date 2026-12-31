#include "MeshCookNuggetScene.h"
#include "StaticMeshAssemblyScene.h"

#include "../Private/MeshCookPolyte.h"
#include "../Private/StaticMeshCookAssembly.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <MeshTools/StaticMeshBakeLods.h>
#include <MeshTools/StaticMeshBakeShapeKey.h>
#include <MeshTools/StaticMeshLodAdjustment.h>
#include <Platform/Memory.h>

// 조립 메시 쿠킹 시험이다(Docs/Design/Polyte 11.2절·11.7절·11.9절): 펼친 메시에서 나오는 자료(LOD,
// bounds, 충돌, 거리장), 슬롯 대응, 중첩, 틀린 값, 너겟, 경고, 굽기.
using namespace rocks;
namespace static_mesh_cook_assembly_tests_file {

using namespace rocks::test::static_mesh_cook_test;
using rocks::test::mesh_cook_nugget_test::NuggetScene;

namespace {

constexpr uint32 RootTriangles = SphereTriangleCount(RootSegments);
constexpr uint32 PartTriangles = SphereTriangleCount(PartSegments);

uint32 Triangles(const StaticMesh& mesh, usize lod = 0) noexcept {
    uint32 count = 0;
    for (const MeshRenderSection& section : mesh.renderData.lods[lod].sections) {
        count += section.triangleCount;
    }

    return count;
}

bool Near(double value, double expected, double tolerance = 0.2) noexcept {
    return value >= expected - tolerance && value <= expected + tolerance;
}

// box가 x축에서 [min, max]이고 다른 축에서는 바탕 구의 크기다.
bool SpansX(const Box<double>& box, double min, double max) noexcept {
    return Near(box.min.x, min) && Near(box.max.x, max) && Near(box.min.y, -RootRadius) &&
           Near(box.max.z, RootRadius);
}

bool SamePackage(const CookOut& left, const CookOut& right) noexcept {
    const Span<const uint8> a = left.sink.Bytes();
    const Span<const uint8> b = right.sink.Bytes();
    return a.Size() == b.Size() && platform::MemoryEquals(a.Data(), b.Data(), a.Size());
}

// 자기 삼각형을 정점의 x로 센 것이다: x가 split보다 큰 삼각형의 수.
uint32 TrianglesBeyond(const StaticMeshBuildResult& mesh, float split) noexcept {
    uint32 count = 0;
    for (usize corner = 0; corner < mesh.indices.Size(); corner += 3) {
        count += mesh.positions[mesh.indices[corner]].x > split ? 1 : 0;
    }

    return count;
}

} // namespace

// 부품의 삼각형이 계층, 대체 메시, bounds, 충돌, 뒤 LOD에 들어간다. 쿠킹한 패키지는 부품을 가리키지
// 않는다(가리키면 로드가 실패한다).
TEST(StaticMeshCookAssembly_PartsReachEveryOutput) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(81));
    REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
        StaticMeshSourceLod reduced(scene.allocator);
        reduced.hasSource = false;
        reduced.reduction.percentTriangles = 0.5f;
        return value.sourceLods.TryPushBack(Move(reduced)).IsOk();
    }));
    StaticMeshCookProcessor processor;
    CookOut alone(scene.allocator);
    Loaded aloneLoaded;
    const StaticMesh* mesh = scene.CookRoot(processor, alone, aloneLoaded);
    REQUIRE(mesh != nullptr);
    CHECK(!mesh->polyte.IsAssembly() && SpansX(mesh->renderData.box, -50.0, 50.0));
    const uint64 collisionBytes = mesh->cookedCollision.triangles.rawBytes;

    const ObjectHandle part = scene.AddMesh(82, PartRadius);
    REQUIRE(!part.IsNull() && scene.Attach(scene.mesh, part, At(100.0)) &&
            scene.Attach(scene.mesh, part, At(200.0)) &&
            scene.Attach(scene.mesh, part, Scaled(Vec3d(-2.0, 1.0, 1.0), -100.0)));
    CookOut out(scene.allocator);
    Loaded loaded;
    mesh = scene.CookRoot(processor, out, loaded);
    REQUIRE(mesh != nullptr && mesh->polyte.IsPresent());
    CHECK(out.warnings.IsEmpty() && scene.EditorUntouched());
    CHECK(mesh->polyte.attachmentCount == 3 && mesh->assembly.IsEmpty());
    CHECK(mesh->polyte.triangleCount == RootTriangles + PartTriangles * 3);
    CHECK(SpansX(mesh->renderData.box, -120.0, 210.0));
    // 상대 오차 0.1에서 펼친 메시라 원본보다 조금 줄 수 있다. 부품이 없으면 절반도 되지 않는다.
    CHECK(Triangles(*mesh) > RootTriangles && Triangles(*mesh) <= mesh->polyte.triangleCount);
    CHECK(Triangles(*mesh, 1) < Triangles(*mesh));
    CHECK(mesh->renderData.lods[0].sections.Size() == 1);
    CHECK(mesh->cookedCollision.triangles.rawBytes > collisionBytes);
    const ContentHash collision = mesh->cookedCollision.triangles.hash;
    const uint32 fallback = Triangles(*mesh);

    // Polyte를 쓰지 않는 프로파일도 부품까지 그린다.
    scene.profile.polyte = false;
    CookOut plain(scene.allocator);
    Loaded plainLoaded;
    mesh = scene.CookRoot(processor, plain, plainLoaded);
    REQUIRE(mesh != nullptr);
    CHECK(!mesh->polyte.IsPresent() && Triangles(*mesh) == fallback);
    CHECK(SpansX(mesh->renderData.box, -120.0, 210.0));

    // 장치가 없는 프로파일의 bounds와 충돌도 같다.
    scene.profile.graphicsBackends.Clear();
    CookOut server(scene.allocator);
    Loaded serverLoaded;
    mesh = scene.CookRoot(processor, server, serverLoaded);
    REQUIRE(mesh != nullptr);
    CHECK(!mesh->polyte.IsPresent() && mesh->renderData.lods[0].data.IsEmpty());
    CHECK(SpansX(mesh->renderData.box, -120.0, 210.0));
    CHECK(mesh->cookedCollision.triangles.hash == collision);
}

// 쿠킹하지 않고 구한 상자도 부품까지 담고 쿠킹한 값과 bit까지 같다(BuildStaticMeshBounds). 틀린
// 조립은 쿠킹하는 에셋이 없는 문맥에서도 메시를 알리고 실패한다.
TEST(StaticMeshCookAssembly_BuildsBoundsWithTheParts) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(87));
    const ObjectHandle part = scene.AddMesh(88, PartRadius);
    REQUIRE(!part.IsNull() && scene.Attach(scene.mesh, part, At(100.0)));
    StaticMeshCookProcessor processor;
    SceneMeshDependencies opener(scene, scene.opener);
    // 바탕에 원본이 있을 때와 없을 때다.
    for (const bool hasBase : {true, false}) {
        if (!hasBase) {
            REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
                value.sourceLods.Clear();
                return true;
            }));
        }

        CookOut out(scene.allocator);
        Loaded loaded;
        const StaticMesh* mesh = scene.CookRoot(processor, out, loaded);
        REQUIRE(mesh != nullptr);
        auto built = BuildSceneBounds(scene, opener);
        REQUIRE(built);
        const StaticMeshRenderData& data = mesh->renderData;
        CHECK(built.Value().boxMin == data.box.min && built.Value().boxMax == data.box.max);
        CHECK(built.Value().sphereRadius == data.sphereRadius);
        CHECK(Near(data.box.max.x, 110.0) && Near(data.box.min.x, hasBase ? -50.0 : 90.0));
    }

    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.assembly.attachments[0].part = 7;
        return true;
    }));
    AssetDiagnostic failure;
    CHECK(BuildSceneBounds(scene, opener, &failure).Error() == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::InvalidSetting && failure.related == scene.asset);
}

// 거리장도 부품까지 펼친 메시의 것이다.
TEST(StaticMeshCookAssembly_DistanceFieldHoldsTheParts) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(83));
    scene.profile.meshDistanceFields.generate = true;
    const ObjectHandle part = scene.AddMesh(84, PartRadius);
    REQUIRE(!part.IsNull() && scene.Attach(scene.mesh, part, At(150.0)));
    StaticMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const StaticMesh* mesh = scene.CookRoot(processor, out, loaded);
    REQUIRE(mesh != nullptr && !mesh->distanceField.mips.IsEmpty());
    CHECK(mesh->distanceField.bounds.max.x >= 160.0 && mesh->distanceField.bounds.min.x <= -50.0);
}

// 바탕에 원본이 없어도 된다.
TEST(StaticMeshCookAssembly_NeedsNoBaseMesh) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(85));
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.sourceLods.Clear();
        return true;
    }));
    const ObjectHandle part = scene.AddMesh(86, PartRadius);
    REQUIRE(!part.IsNull() && scene.Attach(scene.mesh, part, At(-30.0)) &&
            scene.Attach(scene.mesh, part, At(30.0)));
    NuggetScene nuggets(scene.allocator, "static-mesh-cook-assembly-empty");
    REQUIRE(nuggets.ready);
    StaticMeshCookProcessor processor;
    for (uint32 pass = 0; pass < 2; ++pass) {
        CookOut out(scene.allocator);
        Loaded loaded;
        REQUIRE(scene.Cook(processor, out, nuggets.cache.Get(), false, &scene.opener) &&
                scene.Load(out.sink.Bytes(), loaded));
        const StaticMesh* mesh = scene.LoadedMesh(loaded);
        REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 1);
        CHECK(out.warnings.IsEmpty() && processor.PolyteBuilds() == 1);
        CHECK(mesh->polyte.triangleCount == PartTriangles * 2);
        CHECK(Near(mesh->renderData.box.min.x, -40.0) && Near(mesh->renderData.box.max.x, 40.0) &&
              Near(mesh->renderData.box.max.z, PartRadius));
    }
}

// 부품의 슬롯은 대응한 슬롯의 섹션에 들고, 바탕이 쓰지 않는 슬롯은 섹션이 새로 생긴다.
TEST(StaticMeshCookAssembly_MapsMaterialSlots) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(87));
    REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
        MeshSectionInfoEntry entry;
        entry.info.castShadow = false;
        return scene.editor->AddElement(scene.EditorAccess(), scene.mesh, value.materialSlots)
                   .IsOk() &&
               scene.editor->AddElement(scene.EditorAccess(), scene.mesh, value.materialSlots)
                   .IsOk() &&
               value.sectionInfo.TryPushBack(entry).IsOk();
    }));
    const ObjectHandle part = scene.AddMesh(88, PartRadius);
    REQUIRE(!part.IsNull() && scene.Attach(scene.mesh, part, At(100.0)));
    const auto useSlot = [&](int32 slot) noexcept {
        return scene.Edit([&](StaticMesh& value) noexcept {
            value.assembly.parts[0].materialSlots[0] = slot;
            return true;
        });
    };
    StaticMeshCookProcessor processor;
    CookOut shared(scene.allocator);
    Loaded sharedLoaded;
    const StaticMesh* mesh = scene.CookRoot(processor, shared, sharedLoaded);
    REQUIRE(mesh != nullptr);
    CHECK(mesh->polyte.sectionCount == 1 && mesh->renderData.lods[0].sections.Size() == 1 &&
          !mesh->renderData.lods[0].sections[0].castShadow);

    REQUIRE(useSlot(2));
    CookOut separate(scene.allocator);
    Loaded separateLoaded;
    mesh = scene.CookRoot(processor, separate, separateLoaded);
    REQUIRE(mesh != nullptr);
    CHECK(mesh->polyte.sectionCount == 2);
    const StaticMeshRenderLod& lod = mesh->renderData.lods[0];
    REQUIRE(lod.sections.Size() == 2);
    CHECK(lod.sections[0].materialIndex == 0 && !lod.sections[0].castShadow);
    CHECK(lod.sections[1].materialIndex == 2 && lod.sections[1].castShadow);
    CHECK(lod.sections[0].triangleCount > PartTriangles &&
          lod.sections[1].triangleCount <= PartTriangles && lod.sections[1].triangleCount != 0);
}

// 조립 메시인 부품은 바탕과 붙임을 편다. 슬롯 대응도 차례로 잇고, 가운데 메시의 바탕은 없어도 된다.
TEST(StaticMeshCookAssembly_FlattensNestedAssemblies) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(89));
    const ObjectHandle leaf = scene.AddMesh(90, PartRadius);
    const ObjectHandle branch = scene.AddMesh(91, PartRadius * 2.0f);
    const ObjectHandle bundle = scene.AddMesh(92, 0.0f);
    REQUIRE(!leaf.IsNull() && !branch.IsNull() && !bundle.IsNull());
    // 가지의 배율은 축마다 다르고 잎은 그 안에서 돌아 있다. 곱하면 기울어진다.
    Transform turned = At(60.0);
    turned.rotation = Quaternion(0.0, 0.0, 0.3826834323650898, 0.9238795325112867);
    REQUIRE(scene.Attach(branch, leaf, turned) && scene.Attach(branch, leaf, At(0.0, 60.0)));
    REQUIRE(scene.Attach(bundle, branch, At(0.0)));
    REQUIRE(scene.Attach(scene.mesh, bundle, Scaled(Vec3d(2.0, 1.0, 1.0), 200.0)) &&
            scene.Attach(scene.mesh, bundle, At(-200.0)));
    StaticMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const StaticMesh* mesh = scene.CookRoot(processor, out, loaded);
    REQUIRE(mesh != nullptr && mesh->polyte.IsPresent());
    CHECK(out.warnings.IsEmpty());
    CHECK(mesh->polyte.attachmentCount == 6 &&
          mesh->polyte.triangleCount == RootTriangles + PartTriangles * 6);
    // 부품의 상자를 옮겨 감싸므로 돌린 잎 쪽은 상자의 모서리까지다: 200 + 2 × (60 + 10√2).
    CHECK(Near(mesh->renderData.box.max.x, 200.0 + 2.0 * (60.0 + 14.1421), 0.5));
    CHECK(Near(mesh->renderData.box.min.x, -220.0) && Near(mesh->renderData.box.max.y, 70.0));

    CookOut inputs(scene.allocator);
    CookContext context = scene.MakeContext(inputs, &scene.opener);
    mesh_cook::MeshAssemblyInput assembly(scene.allocator);
    REQUIRE(mesh_cook::CollectMeshAssembly(context, scene.names, Name(), scene.mesh, assembly));
    // 가지와 잎뿐이다. 빈 묶음은 부품이 되지 않는다.
    CHECK(assembly.parts.Size() == 2 && assembly.attachments.Size() == 6);
    for (const mesh_cook::MeshAssemblyPartInput& part : assembly.parts) {
        CHECK(part.part == 0 && part.slots.Size() == 1 && part.slots[0] == 0);
    }
}

// 안쪽 부품의 슬롯은 가운데 메시의 대응을 거쳐 쿠킹하는 메시의 슬롯이 된다. 같은 메시라도 슬롯이
// 다르면 다른 부품이다.
TEST(StaticMeshCookAssembly_MapsSlotsThroughNestedAssemblies) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(224));
    const ObjectHandle leaf = scene.AddMesh(225, PartRadius);
    const ObjectHandle bundle = scene.AddMesh(226, 0.0f);
    REQUIRE(!leaf.IsNull() && !bundle.IsNull());
    const auto addSlots = [&](ObjectHandle mesh, uint32 count) noexcept {
        return scene.EditMesh(mesh, [&](StaticMesh& value) noexcept {
            bool added = true;
            for (uint32 slot = 0; slot < count; ++slot) {
                added = added &&
                        scene.editor->AddElement(scene.EditorAccess(), mesh, value.materialSlots)
                            .IsOk();
            }

            return added;
        });
    };
    REQUIRE(addSlots(scene.mesh, 2) && addSlots(bundle, 1));
    REQUIRE(scene.Attach(bundle, leaf, At(60.0)) && scene.EditMesh(bundle, [](StaticMesh& value) {
        value.assembly.parts[0].materialSlots[0] = 1;
        return true;
    }));
    REQUIRE(scene.Attach(scene.mesh, bundle, At(100.0)) &&
            scene.Attach(scene.mesh, leaf, At(-100.0)) &&
            scene.Edit([](StaticMesh& value) noexcept {
                value.assembly.parts[0].materialSlots[0] = 0;
                value.assembly.parts[0].materialSlots[1] = 2;
                return true;
            }));
    CookOut out(scene.allocator);
    CookContext context = scene.MakeContext(out, &scene.opener);
    mesh_cook::MeshAssemblyInput assembly(scene.allocator);
    REQUIRE(mesh_cook::CollectMeshAssembly(context, scene.names, Name(), scene.mesh, assembly));
    REQUIRE(assembly.parts.Size() == 2 && assembly.attachments.Size() == 2);
    const mesh_cook::MeshAssemblyPartInput& nested = assembly.parts[0];
    const mesh_cook::MeshAssemblyPartInput& direct = assembly.parts[1];
    CHECK(nested.Mesh() == leaf && nested.part == 0 && nested.slots.Size() == 1 &&
          nested.slots[0] == 2);
    CHECK(direct.Mesh() == leaf && direct.part == 1 && direct.slots.Size() == 1 &&
          direct.slots[0] == 0);
    CHECK(assembly.attachments[0].part == 0 && assembly.attachments[1].part == 1);
}

// 부품의 변위는 부품에 굽는다.
TEST(StaticMeshCookAssembly_BakesDisplacedParts) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(93));
    const ObjectHandle part = scene.AddMesh(94, PartRadius);
    const float heights[] = {1.0f, 1.0f, 1.0f, 1.0f};
    REQUIRE(!part.IsNull() && scene.MakeHeightTexture(95, 2, 2, heights) &&
            scene.Attach(scene.mesh, part, At(100.0)));
    const auto displace = [&](ObjectHandle target, int32 channel) noexcept {
        return scene.EditMesh(target, [&](StaticMesh& value) noexcept {
            value.virtualGeometry.enabled = true;
            value.virtualGeometry.trimRelativeError = 0.02f;
            value.virtualGeometry.displacementUvChannel = channel;
            if (value.displacementMaps.IsEmpty() &&
                !scene.editor->AddElement(scene.EditorAccess(), target, value.displacementMaps)) {
                return false;
            }

            MeshDisplacementMap& map = value.displacementMaps[0];
            map.magnitude = 5.0f;
            map.center = 0.0f;
            return scene.editor
                ->SetElementReference(scene.EditorAccess(), target, value.displacementMaps, 0,
                                      map.texture, scene.otherTexture)
                .IsOk();
        });
    };
    REQUIRE(displace(part, 0));
    StaticMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const StaticMesh* mesh = scene.CookRoot(processor, out, loaded);
    REQUIRE(mesh != nullptr);
    CHECK(SpansX(mesh->renderData.box, -50.0, 100.0 + PartRadius + 5.0));

    // 바탕 메시도 자기 높이 맵으로 민다.
    REQUIRE(displace(scene.mesh, 0));
    CookOut both(scene.allocator);
    mesh = scene.CookRoot(processor, both, loaded);
    REQUIRE(mesh != nullptr);
    const Box<double>& box = mesh->renderData.box;
    CHECK(Near(box.min.x, -55.0) && Near(box.max.x, 100.0 + PartRadius + 5.0));
    CHECK(Near(box.min.y, -55.0) && Near(box.max.z, 55.0));

    REQUIRE(displace(part, 3));
    CookOut wrong(scene.allocator);
    CHECK(!scene.Cook(processor, wrong, nullptr, false, &scene.opener));
    CHECK(wrong.failure.code == AssetDiagnosticCode::InvalidSetting &&
          wrong.failure.related == MeshId(94));
}

// voxel로 줄이는 조립 메시도 대체 메시와 충돌은 삼각형이다.
TEST(StaticMeshCookAssembly_VoxelsKeepATriangleFallback) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(96));
    const ObjectHandle part = scene.AddMesh(97, PartRadius);
    REQUIRE(!part.IsNull());
    for (uint32 index = 0; index < 12; ++index) {
        REQUIRE(scene.Attach(scene.mesh, part, At(80.0 + 25.0 * index)));
    }

    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.virtualGeometry.shapePreservation = VirtualGeometryShapePreservation::Voxelize;
        value.virtualGeometry.fallbackPercentTriangles = 0.2f;
        value.virtualGeometry.numRays = 1;
        return true;
    }));
    StaticMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const StaticMesh* mesh = scene.CookRoot(processor, out, loaded);
    REQUIRE(mesh != nullptr && mesh->polyte.IsPresent());
    CHECK(mesh->polyte.attachmentCount == 12);
    CHECK(Triangles(*mesh) != 0 && Triangles(*mesh) <= mesh->polyte.triangleCount / 4);
    CHECK(mesh->cookedCollision.triangles.rawBytes != 0);
}

// 부품, 붙임, 대응을 바꾸면 다시 만들고 아니면 적중한다.
TEST(StaticMeshCookAssembly_Nuggets) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(98));
    const ObjectHandle part = scene.AddMesh(99, PartRadius);
    REQUIRE(!part.IsNull() && scene.Attach(scene.mesh, part, At(100.0)) &&
            scene.Edit([&](StaticMesh& value) noexcept {
                return scene.editor
                    ->AddElement(scene.EditorAccess(), scene.mesh, value.materialSlots)
                    .IsOk();
            }));
    NuggetScene nuggets(scene.allocator, "static-mesh-cook-assembly");
    REQUIRE(nuggets.ready);
    StaticMeshCookProcessor processor;
    const auto cook = [&](CookOut& out, bool verify = false) noexcept {
        return scene.Cook(processor, out, nuggets.cache.Get(), verify, &scene.opener).IsOk();
    };
    CookOut first(scene.allocator);
    REQUIRE(cook(first));
    CHECK(processor.PolyteBuilds() == 1);
    const uint64 lodBuilds = processor.Builds();
    CookOut second(scene.allocator);
    REQUIRE(cook(second));
    CHECK(processor.PolyteBuilds() == 1 && processor.Builds() == lodBuilds &&
          SamePackage(first, second));
    CookOut verified(scene.allocator);
    REQUIRE(cook(verified, true));
    CHECK(processor.PolyteBuilds() == 2 && SamePackage(first, verified));

    // 부품의 모양과 상관없는 값은 다시 만들지 않는다.
    REQUIRE(scene.EditMesh(part, [](StaticMesh& value) noexcept {
        value.lightMapResolution = 128;
        value.positiveBoundsExtension = Vec3d(1.0, 1.0, 1.0);
        return true;
    }));
    CookOut unrelated(scene.allocator);
    REQUIRE(cook(unrelated));
    CHECK(processor.PolyteBuilds() == 2 && SamePackage(first, unrelated));

    uint64 builds = 2;
    const auto rebuilds = [&]() noexcept {
        CookOut changed(scene.allocator);
        return cook(changed) && processor.PolyteBuilds() == ++builds &&
               !SamePackage(first, changed);
    };
    const auto setScale = [&](double scale) noexcept {
        return scene.EditMesh(part, [&](StaticMesh& value) noexcept {
            value.sourceLods[0].build.buildScale = Vec3d(scale, scale, scale);
            return true;
        });
    };
    REQUIRE(setScale(1.5));
    CHECK(rebuilds());
    REQUIRE(setScale(1.0));
    const auto setPlace = [&](const Transform& place) noexcept {
        return scene.Edit([&](StaticMesh& value) noexcept {
            value.assembly.attachments[0].transform = place;
            return true;
        });
    };
    REQUIRE(setPlace(At(101.0)));
    CHECK(rebuilds());
    REQUIRE(setPlace(At(100.0)));
    const auto setSlot = [&](int32 slot) noexcept {
        return scene.Edit([&](StaticMesh& value) noexcept {
            value.assembly.parts[0].materialSlots[0] = slot;
            return true;
        });
    };
    REQUIRE(setSlot(1));
    CHECK(rebuilds());
    REQUIRE(setSlot(0));
    CookOut back(scene.allocator);
    REQUIRE(cook(back));
    CHECK(processor.PolyteBuilds() == builds && SamePackage(first, back));

    // Polyte 너겟만 없으면 LOD 너겟은 적중하고 부품부터 다시 빌드한다.
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.assembly.attachments.Clear();
        return true;
    }));
    CHECK(rebuilds());
}

// 11.2절의 틀린 값마다 진단 하나다. related는 값을 가진 메시다.
TEST(StaticMeshCookAssembly_RejectsWrongValues) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(100));
    const ObjectHandle part = scene.AddMesh(101, PartRadius);
    REQUIRE(!part.IsNull() && scene.Attach(scene.mesh, part, At(100.0)));
    StaticMeshCookProcessor processor;
    const auto fails = [&](AssetDiagnosticCode code, uint64 related) noexcept {
        CookOut out(scene.allocator);
        return !scene.Cook(processor, out, nullptr, false, &scene.opener) &&
               out.failure.code == code && out.failure.related == MeshId(related);
    };
    const auto cooks = [&]() noexcept {
        CookOut out(scene.allocator);
        return scene.Cook(processor, out, nullptr, false, &scene.opener).IsOk();
    };
    REQUIRE(cooks());
    // change가 고친 뒤 실패하고 undo가 되돌린 뒤 다시 쿠킹된다.
    const auto rejects = [&](void (*change)(StaticMesh&) noexcept,
                             void (*undo)(StaticMesh&) noexcept) noexcept {
        const auto apply = [&](void (*edit)(StaticMesh&) noexcept) noexcept {
            return scene.Edit([&](StaticMesh& value) noexcept {
                edit(value);
                return true;
            });
        };
        return apply(change) && fails(AssetDiagnosticCode::InvalidSetting, 100) && apply(undo) &&
               cooks();
    };
    for (const int32 number : {-1, 1}) {
        REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
            value.assembly.attachments[0].part = number;
            return true;
        }));
        CHECK(fails(AssetDiagnosticCode::InvalidSetting, 100));
    }

    CHECK(rejects([](StaticMesh& value) noexcept { value.assembly.attachments[0].part = 7; },
                  [](StaticMesh& value) noexcept { value.assembly.attachments[0].part = 0; }));
    CHECK(rejects(
        [](StaticMesh& value) noexcept {
            value.assembly.attachments[0].space = MeshAssemblySpace::BoneRelative;
        },
        [](StaticMesh& value) noexcept {
            value.assembly.attachments[0].space = MeshAssemblySpace::Local;
        }));
    CHECK(rejects(
        [](StaticMesh& value) noexcept {
            value.assembly.attachments[0].transform.scale = Vec3d(1.0, 0.0, 1.0);
        },
        [](StaticMesh& value) noexcept {
            value.assembly.attachments[0].transform.scale = Vec3d(1.0, 1.0, 1.0);
        }));
    CHECK(rejects(
        [](StaticMesh& value) noexcept {
            value.assembly.attachments[0].transform.translation.x =
                mesh_source_test::TestInfinity();
        },
        [](StaticMesh& value) noexcept {
            value.assembly.attachments[0].transform.translation.x = 100.0;
        }));
    CHECK(
        rejects([](StaticMesh& value) noexcept { value.assembly.parts[0].materialSlots[0] = 1; },
                [](StaticMesh& value) noexcept { value.assembly.parts[0].materialSlots[0] = 0; }));
    CHECK(rejects([](StaticMesh& value) noexcept { value.virtualGeometry.enabled = false; },
                  [](StaticMesh& value) noexcept { value.virtualGeometry.enabled = true; }));

    // 부품의 슬롯을 다 담지 않은 대응이다.
    REQUIRE(scene.EditMesh(part, [&](StaticMesh& value) noexcept {
        return scene.editor->AddElement(scene.EditorAccess(), part, value.materialSlots).IsOk();
    }));
    CHECK(fails(AssetDiagnosticCode::InvalidSetting, 100));
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        // 대응이 비면 같은 번호를 쓰고, 이 메시에는 1번 슬롯이 없다.
        value.assembly.parts[0].materialSlots.Clear();
        return true;
    }));
    CHECK(fails(AssetDiagnosticCode::InvalidSetting, 100));
    REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
        return scene.editor->AddElement(scene.EditorAccess(), scene.mesh, value.materialSlots)
            .IsOk();
    }));
    CHECK(cooks());

    // 메시가 없는 부품과 원본이 없는 부품이다.
    const auto usePart = [&](ObjectHandle target) noexcept {
        return scene.Edit([&](StaticMesh& value) noexcept {
            return scene.editor
                ->SetElementReference(scene.EditorAccess(), scene.mesh, value.assembly.parts, 0,
                                      value.assembly.parts[0].staticMesh, target)
                .IsOk();
        });
    };
    REQUIRE(usePart(ObjectHandle{}));
    CHECK(fails(AssetDiagnosticCode::InvalidSetting, 100));
    const ObjectHandle hollow = scene.AddMesh(102, 0.0f);
    REQUIRE(!hollow.IsNull() && usePart(hollow));
    CHECK(fails(AssetDiagnosticCode::InvalidSource, 102));

    // 열 수 없는 부품이다.
    REQUIRE(usePart(part));
    CookOut closed(scene.allocator);
    scene.Find(MeshId(101))->opened = false;
    CHECK(!scene.Cook(processor, closed) &&
          closed.failure.code == AssetDiagnosticCode::MissingDependency &&
          closed.failure.related == MeshId(101));

    // 붙임이 없으면 부품이 틀려도 보통 메시다.
    REQUIRE(usePart(ObjectHandle{}) && scene.Edit([](StaticMesh& value) noexcept {
        value.assembly.attachments.Clear();
        return true;
    }));
    CHECK(cooks());
}

// 자신을 담는 부품, 켜지 않은 중간 메시, 지나치게 깊거나 많은 붙임이다.
TEST(StaticMeshCookAssembly_RejectsWrongNesting) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(103));
    const ObjectHandle inner = scene.AddMesh(104, PartRadius);
    const ObjectHandle outer = scene.AddMesh(105, PartRadius);
    REQUIRE(!inner.IsNull() && !outer.IsNull());
    REQUIRE(scene.Attach(outer, inner, At(30.0)) && scene.Attach(scene.mesh, outer, At(100.0)));
    StaticMeshCookProcessor processor;
    const auto fails = [&](uint64 related) noexcept {
        CookOut out(scene.allocator);
        return !scene.Cook(processor, out, nullptr, false, &scene.opener) &&
               out.failure.code == AssetDiagnosticCode::InvalidSetting &&
               out.failure.related == MeshId(related);
    };
    REQUIRE(scene.EditMesh(outer, [](StaticMesh& value) noexcept {
        value.virtualGeometry.enabled = false;
        return true;
    }));
    CHECK(fails(105));
    REQUIRE(scene.Attach(inner, outer, At(30.0)) &&
            scene.EditMesh(outer, [](StaticMesh& value) noexcept {
                value.virtualGeometry.enabled = true;
                return true;
            }));
    CHECK(fails(105));

    // 부품 하나를 8번씩 여섯 겹으로 놓으면 26만 개가 넘는다.
    const auto clear = [](StaticMesh& value) noexcept {
        value.assembly.attachments.Clear();
        return true;
    };
    REQUIRE(scene.EditMesh(inner, clear) && scene.EditMesh(outer, clear) && scene.Edit(clear));
    ObjectHandle below = inner;
    for (uint64 level = 0; level < 5; ++level) {
        const ObjectHandle next = scene.AddMesh(106 + level, 0.0f);
        REQUIRE(!next.IsNull());
        for (uint32 index = 0; index < 8; ++index) {
            REQUIRE(scene.Attach(next, below, At(30.0 * index)));
        }

        below = next;
    }

    for (uint32 index = 0; index < 8; ++index) {
        REQUIRE(scene.Attach(scene.mesh, below, At(30.0 * index)));
    }

    CHECK(fails(103));

    // 한 번씩 놓으면 쿠킹하는 메시와 맨 안 부품까지 16겹이 되고, 하나 더 깊으면 거절한다.
    REQUIRE(scene.Edit(clear));
    below = inner;
    for (uint64 level = 0; level < 14; ++level) {
        const ObjectHandle next = scene.AddMesh(120 + level, 0.0f);
        REQUIRE(!next.IsNull() && scene.Attach(next, below, At(1.0)));
        below = next;
    }

    REQUIRE(scene.Attach(scene.mesh, below, At(100.0)));
    CookOut deepest(scene.allocator);
    CHECK(scene.Cook(processor, deepest, nullptr, false, &scene.opener));
    const ObjectHandle over = scene.AddMesh(140, 0.0f);
    REQUIRE(!over.IsNull() && scene.Attach(over, below, At(1.0)) && scene.Edit(clear) &&
            scene.Attach(scene.mesh, over, At(100.0)));
    CookOut deep(scene.allocator);
    CHECK(!scene.Cook(processor, deep, nullptr, false, &scene.opener) &&
          deep.failure.code == AssetDiagnosticCode::InvalidSetting);
}

// 다른 메시의 정밀 충돌로 쓰면 부품까지 펼친 모양이고, 그 메시를 쿠킹한 충돌과 같다.
TEST(StaticMeshCookAssembly_CollidesForAnotherMesh) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(140));
    const ObjectHandle part = scene.AddMesh(141, PartRadius);
    REQUIRE(!part.IsNull() && scene.Attach(scene.mesh, part, At(100.0)));
    StaticMeshCookProcessor processor;
    CookOut own(scene.allocator);
    Loaded ownLoaded;
    const StaticMesh* mesh = scene.CookRoot(processor, own, ownLoaded);
    REQUIRE(mesh != nullptr);
    const uint64 ownBytes = mesh->cookedCollision.triangles.rawBytes;

    const ObjectHandle assembled = scene.AddMesh(142, RootRadius, RootSegments);
    REQUIRE(!assembled.IsNull() && scene.Attach(assembled, part, At(100.0)));
    REQUIRE(scene.MakeRoot(143) && scene.SetComplex(assembled));
    CookOut out(scene.allocator);
    Loaded loaded;
    mesh = scene.CookRoot(processor, out, loaded);
    REQUIRE(mesh != nullptr);
    CHECK(mesh->cookedCollision.trianglesFromOtherMesh &&
          mesh->cookedCollision.triangles.rawBytes == ownBytes);
    CHECK(SpansX(mesh->renderData.box, -50.0, 50.0));

    // 부품을 고치면 충돌도 다시 만든다.
    NuggetScene nuggets(scene.allocator, "static-mesh-cook-assembly-complex");
    REQUIRE(nuggets.ready);
    CookOut first(scene.allocator);
    REQUIRE(scene.Cook(processor, first, nuggets.cache.Get(), false, &scene.opener));
    const uint64 builds = processor.Builds();
    CookOut second(scene.allocator);
    REQUIRE(scene.Cook(processor, second, nuggets.cache.Get(), false, &scene.opener));
    CHECK(processor.Builds() == builds && SamePackage(first, second));
    REQUIRE(scene.EditMesh(part, [](StaticMesh& value) noexcept {
        value.sourceLods[0].build.buildScale = Vec3d(2.0, 2.0, 2.0);
        return true;
    }));
    CookOut third(scene.allocator);
    REQUIRE(scene.Cook(processor, third, nuggets.cache.Get(), false, &scene.opener));
    CHECK(processor.Builds() > builds && !SamePackage(first, third));
}

// 합쳐지지 않은 붙임은 쿠킹하는 메시의 부품 번호로 모은다. 부품이 float로 다루기 어려울 만큼 크면
// 뿌리가 줄지 않는다.
TEST(StaticMeshCookAssembly_CountsUnmergedPartsOfTheMesh) {
    constexpr double Huge = 1.0e11;
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(144));
    const ObjectHandle ball = scene.AddMesh(145, 1.0f);
    const ObjectHandle inner = scene.AddMesh(146, 1.0f, 80);
    const ObjectHandle outer = scene.AddMesh(147, 1.0f, 80);
    REQUIRE(!ball.IsNull() && !inner.IsNull() && !outer.IsNull());
    const auto enlarge = [](StaticMesh& value) noexcept {
        value.sourceLods[0].build.buildScale = Vec3d(1.0e11, 1.0e11, 1.0e11);
        return true;
    };
    REQUIRE(scene.EditMesh(inner, enlarge) && scene.EditMesh(outer, enlarge) &&
            scene.Attach(outer, inner, At(Huge * 3.0)) && scene.Attach(scene.mesh, ball, At(70.0)));
    constexpr uint32 Count = 5;
    const Vec3d shrink(1.0 / Huge, 1.0 / Huge, 1.0 / Huge);
    for (uint32 index = 0; index < Count; ++index) {
        REQUIRE(scene.Attach(scene.mesh, outer, Scaled(shrink, 100.0 + 10.0 * index)));
    }

    VirtualGeometrySettings settings;
    settings.enabled = true;
    settings.shapePreservation = VirtualGeometryShapePreservation::Voxelize;
    settings.voxelLevel = 1;
    settings.numRays = 1;
    CookOut out(scene.allocator);
    CookContext context = scene.MakeContext(out, &scene.opener);
    mesh_cook::MeshAssemblyInput assembly(scene.allocator);
    REQUIRE(mesh_cook::CollectMeshAssembly(context, scene.names, Name(), scene.mesh, assembly));
    REQUIRE(assembly.parts.Size() == 3 && assembly.attachments.Size() == 1 + Count * 2);
    StaticMeshBuildResult base(scene.allocator);
    mesh_cook::MeshPolyteBuild built(scene.allocator);
    StaticMeshBuildResult expanded(scene.allocator);
    REQUIRE(mesh_cook::BuildStaticMeshAssembly(context, scene.names, base, settings, {}, assembly,
                                               built, expanded));
    // 큰 부품들이 줄지 않으므로 작은 공도 함께 묶일 이웃이 없어 남는다.
    REQUIRE(built.unmergedParts.Size() == 2);
    CHECK(built.unmergedParts[0].part == 0 && built.unmergedParts[0].attachments == 1);
    CHECK(built.unmergedParts[1].part == 1 && built.unmergedParts[1].attachments == Count * 2);
}

namespace {

// 조립 메시의 결과에 경고 넷을 적어 준다.
class WarningSource final : public mesh_cook::PolyteCookSource {
public:
    WarningSource(CookContext& context, mesh_cook::MeshPolyteBuild& built) noexcept
        : context_(context), built_(built) {
    }

    Result<void> Build(mesh_cook::CookedPolyte& out) noexcept override {
        built_.keptSmallParts = true;
        built_.limitedFallbackTriangles = static_cast<uint32>(built_.leafTriangles / 4);
        built_.lostFallback = true;
        built_.hasFallback = false;
        for (const mesh_cook::MeshUnmergedPart part :
             {mesh_cook::MeshUnmergedPart{2, 30}, mesh_cook::MeshUnmergedPart{5, 7}}) {
            if (auto pushed = built_.unmergedParts.TryPushBack(part); !pushed) {
                return pushed;
            }
        }

        return mesh_cook::TakeEncodedPolyte(context_, built_, 1, 0, out);
    }

private:
    CookContext& context_;
    mesh_cook::MeshPolyteBuild& built_;
};

} // namespace

// 조립 메시의 경고는 너겟이 적중해도 나온다.
TEST(StaticMeshCookAssembly_WarningsSurviveTheNugget) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(148));
    const ObjectHandle part = scene.AddMesh(149, PartRadius);
    REQUIRE(!part.IsNull() && scene.Attach(scene.mesh, part, At(100.0)));
    NuggetScene nuggets(scene.allocator, "static-mesh-cook-assembly-warnings");
    REQUIRE(nuggets.ready);
    uint64 builds = 0;
    for (uint32 pass = 0; pass < 2; ++pass) {
        CookOut out(scene.allocator);
        CookContext context = scene.MakeContext(out, &scene.opener);
        context.nuggets = nuggets.cache.Get();
        mesh_cook::MeshAssemblyInput assembly(scene.allocator);
        REQUIRE(mesh_cook::CollectMeshAssembly(context, scene.names, Name(), scene.mesh, assembly));
        VirtualGeometrySettings settings;
        settings.enabled = true;
        StaticMeshBuildResult base(scene.allocator);
        mesh_cook::MeshPolyteBuild built(scene.allocator);
        StaticMeshBuildResult expanded(scene.allocator);
        REQUIRE(mesh_cook::BuildStaticMeshAssembly(context, scene.names, base, settings, {},
                                                   assembly, built, expanded));
        // 붙임 하나의 뿌리가 메시의 뿌리다. 더 합칠 것이 없으므로 경고하지 않는다.
        CHECK(built.unmergedParts.IsEmpty() && built.rootClusters == 1);
        ContentHash key{};
        key.bytes[0] = 1;
        mesh_cook::PolyteCookQuery query;
        query.sectionCount = 1;
        query.key = &key;
        WarningSource source(context, built);
        mesh_cook::CookedPolyte cooked(scene.allocator);
        REQUIRE(mesh_cook::FindOrBuildPolyte(context, query, source, cooked, builds));
        CHECK(builds == 1);
        REQUIRE(out.warnings.Size() == 5);
        // 대체 메시의 경고는 값이 남긴 비율이고, 0은 비어서 원본을 쓴다는 뜻이다.
        const uint32 settingsOf[] = {2, 5, 0xFFFFFFFFu, 0, 25};
        for (usize index = 0; index < 5; ++index) {
            CHECK(out.warnings[index].code == (index < 3
                                                   ? AssetDiagnosticCode::PolyteAssemblyPart
                                                   : AssetDiagnosticCode::PolyteFallbackLimited));
            CHECK(out.warnings[index].warning && out.warnings[index].setting == settingsOf[index]);
        }

        CHECK(cooked.shape.attachmentCount == 1);
    }
}

// 굽기는 부품까지 펼친 메시로 빛을 가린다. 라이트맵 LOD는 바탕뿐이고 라이트맵 UV가 없다.
TEST(StaticMeshCookAssembly_BakesWithTheParts) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(150));
    const ObjectHandle part = scene.AddMesh(151, PartRadius);
    REQUIRE(!part.IsNull());
    const auto shapeKey = [&]() noexcept {
        ContentHash key{};
        CHECK(scene.Edit([&](StaticMesh& value) noexcept {
            auto made =
                ComputeStaticMeshBakeShapeKey(*scene.editor, scene.EditorAccess(), value, {});
            if (made) {
                key = made.Value();
            }

            return made.IsOk();
        }));
        return key;
    };
    const auto occluder = [&](StaticMeshBuildResult& out) noexcept {
        CookOut diagnostics(scene.allocator);
        CookContext context = scene.MakeContext(diagnostics, &scene.opener);
        return BuildStaticMeshBakeOccluder(context, scene.mesh, out).IsOk();
    };
    StaticMeshBuildResult plain(scene.allocator);
    REQUIRE(occluder(plain));
    CHECK(plain.indices.Size() / 3 == RootTriangles && plain.texCoordChannels == 1);

    const ContentHash alone = shapeKey();
    REQUIRE(scene.Attach(scene.mesh, part, At(100.0)));
    const ContentHash attached = shapeKey();
    CHECK(attached != alone);
    StaticMeshBuildResult whole(scene.allocator);
    REQUIRE(occluder(whole));
    CHECK(TrianglesBeyond(plain, 60.0f) == 0);
    CHECK(TrianglesBeyond(whole, 60.0f) != 0 && TrianglesBeyond(whole, 60.0f) <= PartTriangles);
    CHECK(Near(whole.bounds.boxMax.x, 110.0));

    Array<StaticMeshBuildResult> lods(scene.allocator);
    REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
        return BuildStaticMeshBakeLods(value, scene.sourceBulk, scene.names, {}, lods).IsOk();
    }));
    REQUIRE(lods.Size() == 1);
    CHECK(lods[0].indices.Size() / 3 == RootTriangles && lods[0].texCoordChannels == 1);

    REQUIRE(scene.EditMesh(part, [](StaticMesh& value) noexcept {
        value.sourceLods[0].build.buildScale = Vec3d(2.0, 2.0, 2.0);
        return true;
    }));
    CHECK(shapeKey() != attached);
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.assembly.attachments[0].transform.translation.y = 1.0;
        return true;
    }));
    const ContentHash moved = shapeKey();
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.assembly.attachments[0].transform.translation.y = 2.0;
        return true;
    }));
    CHECK(shapeKey() != moved);
}

} // namespace static_mesh_cook_assembly_tests_file
