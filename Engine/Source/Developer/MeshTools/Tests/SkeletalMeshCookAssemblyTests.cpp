#include "MeshCookNuggetScene.h"
#include "SkeletalMeshAssemblyScene.h"
#include "SkeletalMeshBakeScene.h"

#include "../Private/MeshAssemblyCollect.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>

// 스킨 조립 메시 쿠킹 시험이다(Docs/Design/Polyte 11.6절): 부품이 드는 자료, 본 목록, 바탕의
// morph와 천과 프로필, 뺀 본, 원본이 없는 바탕, 중첩, 틀린 값, 너겟.
using namespace rocks;
namespace skeletal_mesh_cook_assembly_tests_file {

using namespace rocks::test::skeletal_mesh_assembly_test;
using rocks::test::mesh_cook_nugget_test::NuggetScene;
using rocks::test::skeletal_mesh_reduction_test::Triangles;
namespace reduction = rocks::test::skeletal_mesh_reduction_test;
namespace bake = rocks::test::skeletal_mesh_bake_test;

namespace {

bool Near(double value, double expected, double tolerance = 0.2) noexcept {
    return value >= expected - tolerance && value <= expected + tolerance;
}

bool SamePackage(const CookOut& left, const CookOut& right) noexcept {
    return SameBytes(left.sink.Bytes(), right.sink.Bytes());
}

bool HasBones(const SkinnedRenderLod& lod, Span<const uint16> wanted) noexcept {
    bool same = lod.boneMap.Size() == wanted.Size();
    for (usize bone = 0; same && bone < wanted.Size(); ++bone) {
        same = lod.boneMap[bone] == wanted[bone];
    }

    return same;
}

} // namespace

// 부품의 삼각형과 본이 계층, LOD 0, 줄인 LOD, bounds에 든다. 쿠킹한 패키지는 부품을 가리키지
// 않는다.
TEST(SkeletalMeshCookAssembly_PartsReachEveryOutput) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(201, 2));
    SkeletalMeshCookProcessor processor;
    CookOut alone(scene.allocator);
    Loaded aloneLoaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, alone, aloneLoaded);
    REQUIRE(mesh != nullptr && mesh->polyte.IsPresent() && !mesh->polyte.IsAssembly());

    const ObjectHandle part = scene.AddStatic(202);
    const BoneUse blended[] = {{3, 3.0f}, {5, 1.0f}};
    REQUIRE(!part.IsNull() && scene.Attach(scene.mesh, part, At(200.0), 2) &&
            scene.Attach(scene.mesh, part, At(-100.0), blended));
    CookOut out(scene.allocator);
    Loaded loaded;
    mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr && mesh->polyte.IsPresent());
    CHECK(out.warnings.IsEmpty() && scene.EditorUntouched() && mesh->assembly.IsEmpty());
    const uint16 bones[] = {0, 2, 3, 5};
    REQUIRE(mesh->renderData.lods.Size() == 2);
    const SkinnedRenderLod& first = mesh->renderData.lods[0];
    const SkinnedRenderLod& second = mesh->renderData.lods[1];
    CHECK(HasBones(first, bones) && first.sections.Size() == 2);
    CHECK(first.sections[0].triangleCount == RootTriangles &&
          first.sections[1].triangleCount == PartTriangles * 2);
    CHECK(second.sections.Size() == 2 && Triangles(second) < Triangles(first) &&
          second.sections[1].triangleCount != 0 && HasBones(second, bones));
    CHECK(mesh->polyte.attachmentCount == 2 && mesh->polyte.sectionCount == 2 &&
          mesh->polyte.boneCount == 4);
    CHECK(mesh->polyte.triangleCount == RootTriangles + PartTriangles * 2);
    CHECK(Near(mesh->renderData.box.min.x, -110.0) && Near(mesh->renderData.box.max.x, 210.0) &&
          Near(mesh->renderData.box.max.z, RootRadius));

    // Polyte를 쓰지 않는 프로파일의 LOD도 같다.
    const ContentHash lodHash = first.data.hash;
    scene.profile.polyte = false;
    CookOut plain(scene.allocator);
    Loaded plainLoaded;
    mesh = CookAndLoad(scene, processor, plain, plainLoaded);
    REQUIRE(mesh != nullptr);
    CHECK(!mesh->polyte.IsPresent() && mesh->renderData.lods[0].data.hash == lodHash);

    // 장치가 없는 프로파일의 bounds도 같다.
    scene.profile.graphicsBackends.Clear();
    CookOut server(scene.allocator);
    Loaded serverLoaded;
    mesh = CookAndLoad(scene, processor, server, serverLoaded);
    REQUIRE(mesh != nullptr);
    CHECK(mesh->renderData.lods[0].data.IsEmpty() && !mesh->polyte.IsPresent());
    CHECK(Near(mesh->renderData.box.min.x, -110.0) && Near(mesh->renderData.box.max.x, 210.0));
}

// 자기 원본을 가진 뒤 LOD에는 부품이 없다.
TEST(SkeletalMeshCookAssembly_LodsWithTheirOwnSourceHaveNoParts) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(203, 2));
    REQUIRE(scene.Edit([&](SkeletalMesh& value) noexcept {
        value.sourceLods[1].hasSource = true;
        value.sourceLods[1].reduction.percentTriangles = 1.0f;
        value.sourceLods[1].reduction.baseLod = 1;
        return scene.StoreSkinned(scene.sourceBulk, RootRadius, PartSegments,
                                  value.sourceLods[1].source);
    }));
    const ObjectHandle part = scene.AddStatic(204);
    REQUIRE(!part.IsNull() && scene.Attach(scene.mesh, part, At(200.0), 2));
    SkeletalMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 2);
    const uint16 bones[] = {0};
    CHECK(Triangles(mesh->renderData.lods[0]) == RootTriangles + PartTriangles);
    CHECK(Triangles(mesh->renderData.lods[1]) == PartTriangles &&
          HasBones(mesh->renderData.lods[1], bones));
}

// morph가 있으면 Polyte로 만들지 않고 LOD로 그린다. morph는 바탕의 정점만 움직인다.
TEST(SkeletalMeshCookAssembly_KeepsMorphTargets) {
    AssemblyScene scene;
    REQUIRE(scene.ready && reduction::MakeReduced(scene, 205, 2));
    SkeletalMeshCookProcessor processor;
    CookOut alone(scene.allocator);
    Loaded aloneLoaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, alone, aloneLoaded);
    REQUIRE(mesh != nullptr && mesh->renderData.lods[0].morphTargets.Size() == 1);
    const uint32 deltas = mesh->renderData.lods[0].morphTargets[0].deltaCount;
    const uint32 vertices = mesh->renderData.lods[0].vertexCount;
    REQUIRE(deltas != 0);

    const ObjectHandle part = scene.AddStatic(206);
    REQUIRE(!part.IsNull() && scene.Attach(scene.mesh, part, At(200.0), 2) &&
            scene.Edit([](SkeletalMesh& value) noexcept {
                AssemblyScene::KeepParts(value.virtualGeometry);
                return true;
            }));
    CookOut out(scene.allocator);
    Loaded loaded;
    mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr);
    CHECK(!mesh->polyte.IsPresent() && processor.PolyteBuilds() == 0);
    const SkinnedRenderLod& lod = mesh->renderData.lods[0];
    REQUIRE(lod.morphTargets.Size() == 1);
    CHECK(lod.morphTargets[0].deltaCount == deltas && lod.vertexCount > vertices);
    CHECK(Triangles(lod) == reduction::SheetTriangles + PartTriangles);
    REQUIRE(lod.sections.Size() == reduction::SheetSections + 1);
    CHECK(lod.sections[2].triangleCount == PartTriangles);
    CHECK(mesh->renderData.lods[1].sections.Size() == reduction::SheetSections + 1);
}

// 프로필과 천은 바탕의 섹션에 그대로 있다. 프로필의 영향 stream에는 붙인 정점의 것도 있다(로드
// 검사가 크기를 본다).
TEST(SkeletalMeshCookAssembly_KeepsProfilesAndCloth) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.Make(207) && scene.Edit([&](SkeletalMesh& value) noexcept {
        MeshSource quad(scene.allocator);
        AssemblyScene::KeepParts(value.virtualGeometry);
        return BuildRiggedQuad(quad) &&
               quad.Store(scene.sourceBulk, scene.names, value.sourceLods[0].source).IsOk();
    }) && AddCape(scene));
    SkeletalMeshCookProcessor processor;
    CookOut alone(scene.allocator);
    Loaded aloneLoaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, alone, aloneLoaded);
    REQUIRE(mesh != nullptr && mesh->renderData.lods[0].clothSections.Size() == 1);
    const uint64 mappings = mesh->renderData.lods[0].clothSections[0].mappings.byteSize;

    const ObjectHandle part = scene.AddStatic(208);
    REQUIRE(!part.IsNull() && scene.Attach(scene.mesh, part, At(200.0), 0));
    CookOut out(scene.allocator);
    Loaded loaded;
    mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr && CapeUntouched(scene));
    CHECK(!mesh->polyte.IsPresent());
    const SkinnedRenderLod& lod = mesh->renderData.lods[0];
    CHECK(lod.skinWeightProfiles.Size() == 1 && lod.morphTargets.Size() == 2);
    REQUIRE(lod.clothSections.Size() == 1 && lod.sections.Size() == 2);
    CHECK(lod.clothSections[0].sectionIndex == 0 &&
          lod.clothSections[0].mappings.byteSize == mappings);
    CHECK(lod.sections[1].triangleCount == PartTriangles);
}

// BoneRelative면 따라가는 본의 bind pose에 상대적이다. 사슬이라 본 3은 (6, 12, −2)에 있다.
TEST(SkeletalMeshCookAssembly_PlacesPartsRelativeToBones) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(209));
    const ObjectHandle part = scene.AddStatic(210);
    const BoneUse use{3, 1.0f};
    REQUIRE(!part.IsNull() &&
            scene.Attach(scene.mesh, part, At(100.0, 100.0, 100.0), Span<const BoneUse>(&use, 1),
                         MeshAssemblySpace::BoneRelative));
    SkeletalMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr);
    const Vec3d& max = mesh->renderData.box.max;
    CHECK(Near(max.x, 116.0) && Near(max.y, 122.0) && Near(max.z, 108.0));
}

// LOD 0에서 본을 빼면 붙임도 남은 조상을 따라간다. 굽는 pose가 있으면 부품도 그 자리로 간다.
TEST(SkeletalMeshCookAssembly_FollowsRemovedBones) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(211));
    bake::BakeAssets assets(scene);
    scene.opener.next = &assets;
    scene.dependencies = &scene.opener;
    const ObjectHandle skeleton = assets.AddSkeleton(bake::SkeletonSeed);
    const ObjectHandle part = scene.AddStatic(212);
    REQUIRE(!skeleton.IsNull() && assets.UseSkeleton(skeleton) && !part.IsNull() &&
            scene.Attach(scene.mesh, part, At(0.0, 0.0, 200.0), 3));
    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        return value.sourceLods[0].bonesToRemove.TryPushBack(value.bones.bones[3].name).IsOk();
    }));
    SkeletalMeshCookProcessor processor;
    const uint16 bones[] = {0, 2};
    CookOut removed(scene.allocator);
    Loaded removedLoaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, removed, removedLoaded);
    REQUIRE(mesh != nullptr && mesh->polyte.IsPresent());
    CHECK(HasBones(mesh->renderData.lods[0], bones) && mesh->polyte.boneCount == 2);
    CHECK(Near(mesh->renderData.box.max.z, 210.0));

    // 본 3의 기준 이동은 (3, 6, −0.5)다. 클립은 위로 40.5cm 옮긴다.
    REQUIRE(assets.AddClip(bake::ClipSeed, skeleton, 3, Vec3(3.0f, 6.0f, 40.0f)) &&
            scene.Edit([](SkeletalMesh& value) noexcept {
                return value.sourceLods[0].bakePose.TryAssign(MeshId(bake::ClipSeed), "").IsOk();
            }));
    CookOut baked(scene.allocator);
    Loaded bakedLoaded;
    mesh = CookAndLoad(scene, processor, baked, bakedLoaded);
    REQUIRE(mesh != nullptr && mesh->polyte.IsPresent());
    CHECK(HasBones(mesh->renderData.lods[0], bones));
    CHECK(Near(mesh->renderData.box.max.z, 250.5) && Near(mesh->renderData.box.min.z, -50.0));
    scene.opener.next = nullptr;
}

// 바탕에 원본이 없어도 된다. 원본 LOD가 하나도 없으면 LOD 하나를 만들고, 앞 LOD를 줄이는 LOD도
// 만든다.
TEST(SkeletalMeshCookAssembly_NeedsNoBaseMesh) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(213, 2) && scene.Edit([&](SkeletalMesh& value) noexcept {
        value.sourceLods[0].hasSource = false;
        value.sourceLods[0].source = MeshSourceData(scene.allocator);
        return true;
    }));
    const ObjectHandle part = scene.AddStatic(214);
    REQUIRE(!part.IsNull() && scene.Attach(scene.mesh, part, At(-30.0), 1) &&
            scene.Attach(scene.mesh, part, At(30.0), 4));
    NuggetScene nuggets(scene.allocator, "skeletal-mesh-cook-assembly-empty");
    REQUIRE(nuggets.ready);
    const uint16 bones[] = {1, 4};
    for (const usize lods : {usize{2}, usize{1}}) {
        SkeletalMeshCookProcessor processor;
        CookOut out(scene.allocator);
        Loaded loaded;
        const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
        REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == lods);
        CHECK(out.warnings.IsEmpty() && processor.PolyteBuilds() == 1);
        const SkinnedRenderLod& first = mesh->renderData.lods[0];
        CHECK(first.sections.Size() == 1 && Triangles(first) == PartTriangles * 2 &&
              HasBones(first, bones));
        CHECK(lods == 2 ? Triangles(mesh->renderData.lods[1]) < Triangles(first)
                        : first.screenSize == 1.0f);
        CHECK(mesh->polyte.triangleCount == PartTriangles * 2 && mesh->polyte.boneCount == 2);
        CHECK(Near(mesh->renderData.box.min.x, -40.0) && Near(mesh->renderData.box.max.x, 40.0) &&
              Near(mesh->renderData.box.max.z, PartRadius));

        CookOut stored(scene.allocator);
        CookOut found(scene.allocator);
        REQUIRE(scene.Cook(processor, stored, nuggets.cache.Get()) &&
                scene.Cook(processor, found, nuggets.cache.Get()));
        // 원본이 없는 LOD는 계층의 키를 바꾸지 않으므로, 두 번째에는 앞에서 저장한 계층을 찾는다.
        CHECK(processor.PolyteBuilds() == lods && SamePackage(out, stored) &&
              SamePackage(out, found));
        REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
            value.sourceLods.Clear();
            return true;
        }));
    }
}

// 스킨 부품의 본은 쓰지 않는다. 부품 안의 붙임도 바깥 붙임의 본을 따라간다.
TEST(SkeletalMeshCookAssembly_FlattensSkinnedParts) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(215));
    const ObjectHandle leaf = scene.AddStatic(216);
    const ObjectHandle branch = scene.AddSkinned(217, PartRadius * 2.0f);
    REQUIRE(!leaf.IsNull() && !branch.IsNull());
    REQUIRE(scene.Attach(branch, leaf, At(60.0), 1) &&
            scene.Attach(scene.mesh, branch, At(200.0), 6));
    SkeletalMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr && mesh->polyte.IsPresent());
    const uint16 bones[] = {0, 6};
    CHECK(HasBones(mesh->renderData.lods[0], bones));
    CHECK(mesh->polyte.attachmentCount == 2 &&
          mesh->polyte.triangleCount == RootTriangles + PartTriangles * 2);
    CHECK(Near(mesh->renderData.box.max.x, 270.0) && out.warnings.IsEmpty());
}

// LOD의 머티리얼 맵은 바탕의 섹션에만 듣는다. 부품의 슬롯은 부품의 대응이 정한다.
TEST(SkeletalMeshCookAssembly_MaterialMapsReachOnlyTheBase) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(218, 1, 3));
    const ObjectHandle part = scene.AddStatic(219);
    REQUIRE(!part.IsNull() && scene.Attach(scene.mesh, part, At(200.0), 2) &&
            scene.Edit([](SkeletalMesh& value) noexcept {
                value.assembly.parts[0].materialSlots[0] = 2;
                return value.sourceLods[0].lodMaterialMap.TryPushBack(1).IsOk() &&
                       value.sourceLods[0].lodMaterialMap.TryPushBack(0).IsOk();
            }));
    SkeletalMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr && mesh->renderData.lods[0].sections.Size() == 2);
    CHECK(mesh->renderData.lods[0].sections[0].materialIndex == 1);
    CHECK(mesh->renderData.lods[0].sections[1].materialIndex == 2);
}

// 붙임이 같은 본을 여러 번 적으면 하나로 더한다. 가중치 0인 본은 빠지고, 합은 늘 65,535이며 큰
// 것부터 놓인다.
TEST(SkeletalMeshCookAssembly_MergesRepeatedBones) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(222));
    const ObjectHandle part = scene.AddStatic(223);
    const BoneUse uses[] = {{1, 1.0f}, {3, 1.0f}, {2, 0.0f}, {3, 2.0f}};
    REQUIRE(!part.IsNull() && scene.Attach(scene.mesh, part, At(200.0), uses));
    CookOut out(scene.allocator);
    CookContext context = scene.MakeContext(out);
    mesh_cook::MeshAssemblyInput assembly(scene.allocator);
    REQUIRE(mesh_cook::CollectMeshAssembly(context, scene.names, Name(), scene.mesh, assembly));
    REQUIRE(assembly.attachments.Size() == 1 && !assembly.trimmedInfluences);
    const PolyteAttachment& attachment = assembly.attachments[0];
    REQUIRE(attachment.influenceCount == 2);
    CHECK(attachment.bones[0] == 3 && attachment.bones[1] == 1);
    CHECK(Near(attachment.weights[0], 49151.0, 1.0) && Near(attachment.weights[1], 16384.0, 1.0));
    CHECK(uint32{attachment.weights[0]} + attachment.weights[1] == BoneWeightTotal);
}

// 붙임 하나가 본을 여덟보다 많이 따라가면 큰 것만 남기고 알린다. 너겟이 적중해도 알린다.
TEST(SkeletalMeshCookAssembly_WarnsAboutTrimmedInfluences) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(220));
    const ObjectHandle part = scene.AddStatic(221);
    BoneUse uses[9];
    for (uint32 bone = 0; bone < 9; ++bone) {
        uses[bone] = BoneUse{bone, bone == 4 ? 0.1f : 1.0f};
    }

    REQUIRE(!part.IsNull() && scene.Attach(scene.mesh, part, At(200.0), uses));
    NuggetScene nuggets(scene.allocator, "skeletal-mesh-cook-assembly-trimmed");
    REQUIRE(nuggets.ready);
    SkeletalMeshCookProcessor processor;
    const uint16 bones[] = {0, 1, 2, 3, 5, 6, 7, 8};
    for (uint32 pass = 0; pass < 2; ++pass) {
        CookOut out(scene.allocator);
        Loaded loaded;
        REQUIRE(scene.Cook(processor, out, nuggets.cache.Get()) &&
                scene.Load(out.sink.Bytes(), loaded));
        const SkeletalMesh* mesh = scene.LoadedMesh(loaded);
        REQUIRE(mesh != nullptr);
        CHECK(CountWarnings(out, AssetDiagnosticCode::InfluencesTrimmed) == 1 &&
              out.warnings.Size() == 1);
        CHECK(HasBones(mesh->renderData.lods[0], bones) &&
              mesh->renderData.lods[0].influencesPerVertex == MeshCookedInfluencesHigh);
        CHECK(processor.PolyteBuilds() == 1);
    }
}

// 붙임, 본, 부품을 바꾸면 다시 만들고 아니면 적중한다.
TEST(SkeletalMeshCookAssembly_Nuggets) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(222, 2, 2));
    const ObjectHandle part = scene.AddStatic(223);
    const BoneUse uses[] = {{2, 1.0f}, {3, 1.0f}};
    REQUIRE(!part.IsNull() && scene.Attach(scene.mesh, part, At(200.0), uses));
    NuggetScene nuggets(scene.allocator, "skeletal-mesh-cook-assembly");
    REQUIRE(nuggets.ready);
    SkeletalMeshCookProcessor processor;
    CookOut fresh(scene.allocator);
    REQUIRE(scene.Cook(processor, fresh));

    // LOD 너겟만 있으면 부품을 다시 붙여 Polyte를 만든다. 결과는 처음부터 만든 것과 같다.
    scene.profile.polyte = false;
    CookOut lodsOnly(scene.allocator);
    REQUIRE(scene.Cook(processor, lodsOnly, nuggets.cache.Get()));
    scene.profile.polyte = true;
    uint64 builds = processor.PolyteBuilds();
    uint64 lodBuilds = processor.Builds();
    CookOut first(scene.allocator);
    REQUIRE(scene.Cook(processor, first, nuggets.cache.Get()));
    CHECK(processor.PolyteBuilds() == builds + 1 && processor.Builds() == lodBuilds);
    CHECK(SamePackage(fresh, first));
    CookOut second(scene.allocator);
    REQUIRE(scene.Cook(processor, second, nuggets.cache.Get()));
    CHECK(processor.PolyteBuilds() == builds + 1 && processor.Builds() == lodBuilds &&
          SamePackage(first, second));
    CookOut verified(scene.allocator);
    REQUIRE(scene.Cook(processor, verified, nuggets.cache.Get(), true));
    CHECK(processor.PolyteBuilds() == builds + 2 && processor.Builds() > lodBuilds &&
          SamePackage(first, verified));

    builds = processor.PolyteBuilds();
    lodBuilds = processor.Builds();
    // change가 고치면 LOD와 Polyte를 다시 만들고, undo가 되돌리면 적중한다.
    const auto rebuilds = [&](void (*change)(SkeletalMesh&) noexcept,
                              void (*undo)(SkeletalMesh&) noexcept) noexcept {
        const auto apply = [&](void (*edit)(SkeletalMesh&) noexcept) noexcept {
            return scene.Edit([&](SkeletalMesh& value) noexcept {
                edit(value);
                return true;
            });
        };
        CookOut changed(scene.allocator);
        CookOut back(scene.allocator);
        const bool cooked = apply(change) && scene.Cook(processor, changed, nuggets.cache.Get());
        const bool rebuilt = processor.PolyteBuilds() == ++builds && processor.Builds() > lodBuilds;
        lodBuilds = processor.Builds();
        return cooked && rebuilt && !SamePackage(first, changed) && apply(undo) &&
               scene.Cook(processor, back, nuggets.cache.Get()) && SamePackage(first, back) &&
               processor.PolyteBuilds() == builds && processor.Builds() == lodBuilds;
    };
    CHECK(rebuilds(
        [](SkeletalMesh& value) noexcept {
            value.assembly.attachments[0].transform.translation.x = 201.0;
        },
        [](SkeletalMesh& value) noexcept {
            value.assembly.attachments[0].transform.translation.x = 200.0;
        }));
    CHECK(rebuilds(
        [](SkeletalMesh& value) noexcept { value.assembly.attachments[0].bones[1].weight = 3.0f; },
        [](SkeletalMesh& value) noexcept {
            value.assembly.attachments[0].bones[1].weight = 1.0f;
        }));
    CHECK(rebuilds(
        [](SkeletalMesh& value) noexcept {
            value.assembly.attachments[0].bones[1].name = value.bones.bones[4].name;
        },
        [](SkeletalMesh& value) noexcept {
            value.assembly.attachments[0].bones[1].name = value.bones.bones[3].name;
        }));
    CHECK(rebuilds(
        [](SkeletalMesh& value) noexcept { value.assembly.parts[0].materialSlots[0] = 1; },
        [](SkeletalMesh& value) noexcept { value.assembly.parts[0].materialSlots[0] = 0; }));
    REQUIRE(scene.EditAs<StaticMesh>(part, [](StaticMesh& value) noexcept {
        value.sourceLods[0].build.buildScale = Vec3d(1.5, 1.5, 1.5);
        return true;
    }));
    CookOut larger(scene.allocator);
    REQUIRE(scene.Cook(processor, larger, nuggets.cache.Get()));
    CHECK(processor.PolyteBuilds() == builds + 1 && !SamePackage(first, larger));
}

// 11.2절과 11.6.1절의 틀린 값마다 진단 하나다. related는 값을 가진 메시다.
TEST(SkeletalMeshCookAssembly_RejectsWrongValues) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(224));
    const ObjectHandle part = scene.AddStatic(225);
    REQUIRE(!part.IsNull() && scene.Attach(scene.mesh, part, At(200.0), 2));
    SkeletalMeshCookProcessor processor;
    const auto fails = [&](AssetDiagnosticCode code, uint64 related) noexcept {
        CookOut out(scene.allocator);
        return !scene.Cook(processor, out) && out.failure.code == code &&
               out.failure.related == MeshId(related);
    };
    const auto cooks = [&]() noexcept {
        CookOut out(scene.allocator);
        return scene.Cook(processor, out).IsOk();
    };
    REQUIRE(cooks());
    // change가 고친 뒤 실패하고, 원래 붙임으로 되돌리면 다시 쿠킹된다.
    const auto rejects = [&](void (*change)(SkeletalMesh&) noexcept) noexcept {
        const bool failed = scene.Edit([&](SkeletalMesh& value) noexcept {
            change(value);
            return true;
        }) && fails(AssetDiagnosticCode::InvalidSetting, 224);
        return failed && scene.Edit([](SkeletalMesh& value) noexcept {
            MeshAssemblyAttachment& attachment = value.assembly.attachments[0];
            attachment.part = 0;
            attachment.transform = At(200.0);
            attachment.bones.Clear();
            MeshAssemblyBone bone;
            bone.name = value.bones.bones[2].name;
            value.virtualGeometry.enabled = true;
            return attachment.bones.TryPushBack(bone).IsOk();
        }) && cooks();
    };
    CHECK(rejects([](SkeletalMesh& value) noexcept { value.assembly.attachments[0].part = 1; }));
    CHECK(
        rejects([](SkeletalMesh& value) noexcept { value.assembly.attachments[0].bones.Clear(); }));
    CHECK(rejects([](SkeletalMesh& value) noexcept {
        value.assembly.attachments[0].bones[0].name = Name();
    }));
    CHECK(rejects([](SkeletalMesh& value) noexcept {
        value.assembly.attachments[0].bones[0].weight = 0.0f;
    }));
    CHECK(rejects([](SkeletalMesh& value) noexcept {
        value.assembly.attachments[0].bones[0].weight = -1.0f;
    }));
    CHECK(rejects([](SkeletalMesh& value) noexcept {
        value.assembly.attachments[0].bones[0].weight =
            static_cast<float>(mesh_source_test::TestInfinity());
    }));
    CHECK(rejects([](SkeletalMesh& value) noexcept {
        value.assembly.attachments[0].transform.scale = Vec3d(1.0, 0.0, 1.0);
    }));
    CHECK(rejects([](SkeletalMesh& value) noexcept { value.virtualGeometry.enabled = false; }));

    // 부품에는 메시가 꼭 하나여야 한다. 정적 메시는 스킨 부품을 갖지 못한다.
    const auto name = [&](bool skinned, ObjectHandle target) noexcept {
        return scene.Edit([&](SkeletalMesh& value) noexcept {
            StructRefArray<MeshAssemblyPart>& parts = value.assembly.parts;
            const ObjectAccessContext access = scene.EditorAccess();
            return skinned ? scene.editor
                                 ->SetElementReference(access, scene.mesh, parts, 0,
                                                       parts[0].skeletalMesh, target)
                                 .IsOk()
                           : scene.editor
                                 ->SetElementReference(access, scene.mesh, parts, 0,
                                                       parts[0].staticMesh, target)
                                 .IsOk();
        });
    };
    const ObjectHandle skinned = scene.AddSkinned(226);
    REQUIRE(!skinned.IsNull() && name(true, skinned));
    CHECK(fails(AssetDiagnosticCode::InvalidSetting, 224));
    REQUIRE(name(false, ObjectHandle{}));
    CHECK(cooks());
    REQUIRE(name(true, ObjectHandle{}));
    CHECK(fails(AssetDiagnosticCode::InvalidSetting, 224));
    REQUIRE(name(false, part) && scene.EditAs<StaticMesh>(part, [&](StaticMesh& value) noexcept {
        const ObjectAccessContext access = scene.EditorAccess();
        value.virtualGeometry.enabled = true;
        return scene.editor->AddElement(access, part, value.assembly.parts).IsOk() &&
               scene.editor
                   ->SetElementReference(access, part, value.assembly.parts, 0,
                                         value.assembly.parts[0].skeletalMesh, skinned)
                   .IsOk() &&
               value.assembly.attachments.TryPushBack(MeshAssemblyAttachment(scene.allocator))
                   .IsOk();
    }));
    CHECK(fails(AssetDiagnosticCode::InvalidSetting, 225));

    // 본 계층이 틀린 부품, 원본이 없는 부품, 열 수 없는 부품이다.
    REQUIRE(name(false, ObjectHandle{}) && name(true, skinned) &&
            scene.EditAs<SkeletalMesh>(skinned, [](SkeletalMesh& value) noexcept {
                value.bones.bones[1].parentIndex = 1;
                return true;
            }));
    CHECK(fails(AssetDiagnosticCode::InvalidSkeletonData, 226));
    const ObjectHandle hollow = scene.AddStatic(227, 0.0f);
    REQUIRE(!hollow.IsNull() && name(true, ObjectHandle{}) && name(false, hollow));
    CHECK(fails(AssetDiagnosticCode::InvalidSource, 227));
    scene.dependencies = nullptr;
    CHECK(fails(AssetDiagnosticCode::MissingDependency, 227));

    // 붙임이 없으면 부품이 틀려도 보통 메시다.
    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        value.assembly.attachments.Clear();
        return true;
    }));
    CHECK(cooks());
}

} // namespace skeletal_mesh_cook_assembly_tests_file
