// 절차 메시를 정적 메시 에셋으로 옮기는 시험이다(Docs/Design/DynamicMesh 4.7·4.8절).
#include "../../../Runtime/ProceduralMesh/Tests/ProceduralMeshComponentTestSupport.h"
#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/StaticMeshDraft.h"

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Math/Color.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialModule.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshSource/MeshSourceTypes.h>
#include <MeshSource/MeshSourceValidation.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <Object/NativeClass.h>
#include <Object/SoftObjectRef.h>

#if ROCKS_WITH_EDITOR_DATA

namespace static_mesh_draft_tests_file {

using namespace procedural_mesh_component_test_support;

using asset_test::AssetEnv;
using asset_test::FixedId;
using editor::AssetCreateInitArgs;
using editor::AssetCreateInitializer;
using editor::AssetOperationReport;
using editor::ReadStaticMeshDraft;
using editor::StaticMeshDraft;
using editor::StaticMeshDraftSlotName;
using editor::WriteStaticMeshDraft;
using editor_session_test::SessionScene;
using editor_set_test::RepresentativeOf;

constexpr uint64 RedId = 7401;
constexpr uint64 MissingId = 7402;
constexpr float ConvexHalf = 30.0f;
constexpr float ValueTolerance = 1.0e-5f;
constexpr const char* TargetPath = "/Game/ProcMesh";

bool Near(float a, float b) noexcept {
    return math::Abs(a - b) <= ValueTolerance;
}

Result<void> Read(MeshBench& bench, StaticMeshDraft& draft) noexcept {
    return bench.Edit(
        [&](ProceduralMeshComponent& mesh) noexcept { return ReadStaticMeshDraft(mesh, draft); });
}

bool SetMaterial(MeshBench& bench, int32 section, uint64 id) noexcept {
    SoftObjectRef<MaterialBase> material(bench.allocator);
    return material.TryAssign(FixedId(id), {}) &&
           bench.Edit([&](ProceduralMeshComponent& mesh) noexcept {
               return mesh.SetMaterial(section, material);
           });
}

bool SlotIs(const StaticMeshDraft& draft, usize slot, uint64 material, StringView name,
            bool collision) noexcept {
    SystemAllocator allocator;
    auto text = StaticMeshDraftSlotName(allocator, draft.slots[slot]);
    return text && text.Value().View() == name && draft.slots[slot].collision == collision &&
           draft.slots[slot].material == (material != 0 ? FixedId(material) : AssetId{});
}

// 법선·접선·색·UV0과 UV2가 있는 사각형을 구간 index에 만든다.
bool CreateFullQuad(MeshBench& bench, int32 index, float left) noexcept {
    const Quad quad(left, 0.0f);
    const Vec3 normals[] = {Vec3(0, 0, 1), Vec3(0, 0, 1), Vec3(0, 0, 1), Vec3(0, 0, 1)};
    const Vec2 uvs[] = {Vec2(0, 0), Vec2(1, 0), Vec2(1, 1), Vec2(0, 1)};
    const Color colors[] = {Color(255, 0, 0, 128), Color(128, 128, 128, 255), Color(0, 0, 0, 0),
                            Color(255, 255, 255, 255)};
    const ProceduralMeshTangent tangents[] = {
        {Vec3(1, 0, 0), true}, {Vec3(1, 0, 0), true}, {Vec3(1, 0, 0), true}, {Vec3(1, 0, 0), true}};
    ProceduralMeshStreams streams = quad.Streams();
    streams.normals = Span<const Vec3>(normals);
    streams.uvs[0] = Span<const Vec2>(uvs);
    streams.uvs[2] = Span<const Vec2>(uvs);
    streams.colors = Span<const Color>(colors);
    streams.tangents = Span<const ProceduralMeshTangent>(tangents);
    return bench
        .Edit([&](ProceduralMeshComponent& mesh) noexcept {
            return mesh.CreateMeshSection(index, streams, Span<const uint32>(QuadIndices), true);
        })
        .IsOk();
}

TEST(StaticMeshDraft_ReadsVertexValues) {
    MeshBench bench;
    REQUIRE(bench.ready && CreateFullQuad(bench, 0, 100.0f));
    StaticMeshDraft draft(bench.allocator);
    REQUIRE(Read(bench, draft));

    const MeshSource& mesh = draft.mesh;
    CHECK(ValidateMeshSource(mesh));
    CHECK(mesh.Count(MeshElement::Vertex) == 4);
    CHECK(mesh.Count(MeshElement::Corner) == 4);
    CHECK(mesh.Count(MeshElement::Triangle) == 2);
    // 둘레 넷과 대각선 하나다.
    CHECK(mesh.Count(MeshElement::Edge) == 5);
    CHECK(mesh.Positions()[1] == Vec3(200, 0, 0));
    CHECK(mesh.TriangleCorners()[0].corners[1] == QuadIndices[1]);

    // 값이 모두 0인 UV1은 가운데라 남고 UV3은 빠진다.
    CHECK(draft.uvChannels == 3);
    const uint32 normal = mesh.FindAttribute(MeshElement::Corner, MeshAttributeName::Normal);
    const uint32 tangent = mesh.FindAttribute(MeshElement::Corner, MeshAttributeName::Tangent);
    const uint32 sign = mesh.FindAttribute(MeshElement::Corner, MeshAttributeName::BinormalSign);
    const uint32 color = mesh.FindAttribute(MeshElement::Corner, MeshAttributeName::Color);
    const uint32 uv = mesh.FindAttribute(MeshElement::Corner, MeshAttributeName::TexCoord);
    REQUIRE(normal != MeshNoAttribute && tangent != MeshNoAttribute && sign != MeshNoAttribute &&
            color != MeshNoAttribute && uv != MeshNoAttribute);
    CHECK(mesh.AttributeInfo(uv).channels == 3);
    CHECK(mesh.GetVec3(normal, 0, 0) == Vec3(0, 0, 1));
    CHECK(mesh.GetVec3(tangent, 0, 0) == Vec3(1, 0, 0));
    CHECK(mesh.GetFloat(sign, 0, 0) == -1.0f);
    CHECK(mesh.GetVec2(uv, 0, 2) == Vec2(1, 1));
    CHECK(mesh.GetVec2(uv, 1, 2) == Vec2(0, 0));
    CHECK(mesh.GetVec2(uv, 2, 2) == Vec2(1, 1));
    // 색은 선형이고 알파는 변환하지 않는다.
    CHECK(mesh.GetVec4(color, 0, 0).x == 1.0f);
    CHECK(Near(mesh.GetVec4(color, 0, 0).w, 128.0f / 255.0f));
    CHECK(Near(mesh.GetVec4(color, 0, 1).x, 0.2158605f));
}

TEST(StaticMeshDraft_SharesSlotsByMaterialAndCollision) {
    MeshBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 0.0f)));
    REQUIRE(bench.CreateQuad(1, Quad(200.0f, 0.0f), false));
    // 구간 2는 비어 있다.
    REQUIRE(bench.CreateQuad(3, Quad(400.0f, 0.0f)));
    REQUIRE(bench.CreateQuad(4, Quad(600.0f, 0.0f)));
    REQUIRE(SetMaterial(bench, 0, RedId) && SetMaterial(bench, 1, RedId));
    REQUIRE(SetMaterial(bench, 4, RedId));
    // 숨긴 구간도 옮긴다.
    REQUIRE(bench.Edit([](ProceduralMeshComponent& mesh) noexcept {
        return mesh.SetMeshSectionVisible(4, false);
    }));

    StaticMeshDraft draft(bench.allocator);
    REQUIRE(Read(bench, draft));
    CHECK(ValidateMeshSource(draft.mesh));
    REQUIRE(draft.slots.Size() == 3);
    CHECK(SlotIs(draft, 0, RedId, "Section0", true));
    CHECK(SlotIs(draft, 1, RedId, "Section1", false));
    CHECK(SlotIs(draft, 2, 0, "Section3", true));
    const uint32 groups[] = {0, 0, 1, 1, 2, 2, 0, 0};
    REQUIRE(draft.mesh.PolygonGroups().Size() == 8);
    for (usize polygon = 0; polygon < 8; ++polygon) {
        CHECK(draft.mesh.PolygonGroups()[polygon] == groups[polygon]);
    }

    const uint32 slotName =
        draft.mesh.FindAttribute(MeshElement::PolygonGroup, MeshAttributeName::MaterialSlotName);
    REQUIRE(slotName != MeshNoAttribute);
    CHECK(draft.mesh.NameValue(slotName, 0, 2) == "Section3");
    CHECK(draft.uvChannels == 1);
}

TEST(StaticMeshDraft_ReadsCollision) {
    MeshBench bench;
    REQUIRE(bench.ready && bench.CreateQuad(0, Quad(0.0f, 0.0f)));
    REQUIRE(AddBoxConvex(bench, ConvexHalf));
    {
        StaticMeshDraft draft(bench.allocator);
        REQUIRE(Read(bench, draft));
        CHECK(draft.complexAsSimple);
        REQUIRE(draft.convexes.Size() == 1);
        CHECK(draft.convexes[0].vertices.Size() == 8);
        CHECK(draft.convexes[0].vertices[7] == Vec3d(ConvexHalf, ConvexHalf, ConvexHalf));
    }

    REQUIRE(bench.Edit([](ProceduralMeshComponent& mesh) noexcept {
        mesh.SetUseComplexAsSimpleCollision(false);
        return Result<void>::Success();
    }));
    StaticMeshDraft draft(bench.allocator);
    REQUIRE(Read(bench, draft));
    CHECK(!draft.complexAsSimple);
}

TEST(StaticMeshDraft_NeedsATriangle) {
    MeshBench bench;
    REQUIRE(bench.ready && AddBoxConvex(bench, ConvexHalf));
    StaticMeshDraft empty(bench.allocator);
    const auto read = Read(bench, empty);
    CHECK(!read && read.Error() == ErrorCode::NotFound);

    // 한 점에 모인 삼각형은 저장해도 빌드가 지운다.
    const Vec3 same[] = {Vec3(1, 2, 3), Vec3(1, 2, 3), Vec3(1, 2, 3)};
    const uint32 corners[] = {0, 1, 2};
    ProceduralMeshStreams streams;
    streams.positions = Span<const Vec3>(same);
    REQUIRE(bench.Edit([&](ProceduralMeshComponent& mesh) noexcept {
        return mesh.CreateMeshSection(0, streams, Span<const uint32>(corners), false);
    }));
    StaticMeshDraft point(bench.allocator);
    const auto readPoint = Read(bench, point);
    CHECK(!readPoint && readPoint.Error() == ErrorCode::NotFound);
}

// 빌드가 받지 않는 값은 고치고 한 번 알린다.
TEST(StaticMeshDraft_ReportsReplacedValues) {
    LogCounts logs;
    MeshBench bench;
    REQUIRE(logs.ready && bench.ready && CreateFullQuad(bench, 0, 0.0f));
    // 구간을 만드는 함수는 이런 값을 받지 않는다. 저장된 레벨에서 읽은 값이라고 본다.
    REQUIRE(bench.Edit([&](ProceduralMeshComponent& mesh) noexcept -> Result<void> {
        Array<ProceduralMeshSection> sections(bench.allocator);
        ProceduralMeshSection section(bench.allocator);
        const ProceduralMeshSection& source = mesh.MeshSections()[0];
        if (!section.vertices.TryAppend(source.vertices.View()) ||
            !section.indices.TryAppend(source.indices.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        section.vertices[0].uv0.x = platform::PlatformMath::QuietNaN<float>();
        if (!sections.TryPushBack(Move(section))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return mesh.ReplaceContents(Move(sections),
                                    Array<ProceduralCollisionConvex>(bench.allocator));
    }));

    const uint32 before = logs.Warnings();
    StaticMeshDraft draft(bench.allocator);
    REQUIRE(Read(bench, draft));
    CHECK(logs.Warnings() == before + 1);
    const uint32 uv = draft.mesh.FindAttribute(MeshElement::Corner, MeshAttributeName::TexCoord);
    REQUIRE(uv != MeshNoAttribute);
    CHECK(draft.mesh.GetVec2(uv, 0, 0) == Vec2(0, 0));
    CHECK(draft.mesh.GetVec2(uv, 0, 2) == Vec2(1, 1));
}

// 깨진 값은 빼고 한 번씩 알린다. 남은 구간은 옮긴다.
TEST(StaticMeshDraft_LeavesOutBrokenValues) {
    LogCounts logs;
    MeshBench bench;
    REQUIRE(logs.ready && bench.ready && bench.CreateQuad(0, Quad(0.0f, 0.0f)));
    REQUIRE(bench.Edit([&](ProceduralMeshComponent& mesh) noexcept -> Result<void> {
        Array<ProceduralMeshSection> sections(bench.allocator);
        Array<ProceduralCollisionConvex> convexes(bench.allocator);
        const BoxPoints box(ConvexHalf);
        const Vec3 flat[] = {Vec3(0, 0, 0), Vec3(1, 0, 0), Vec3(1, 1, 0), Vec3(0, 1, 0)};
        ProceduralMeshSection good(bench.allocator);
        ProceduralMeshSection broken(bench.allocator);
        // 번호가 같은 꼭짓점이 있는 삼각형은 메시 원본에 넣을 수 없다.
        const uint32 withRepeated[] = {0, 2, 1, 1, 1, 0};
        const uint32 outOfRange[] = {0, 1, 9};
        const ProceduralMeshSection& source = mesh.MeshSections()[0];
        if (!good.vertices.TryAppend(source.vertices.View()) ||
            !good.indices.TryAppend(Span<const uint32>(withRepeated)) ||
            !broken.vertices.TryAppend(source.vertices.View()) ||
            !broken.indices.TryAppend(Span<const uint32>(outOfRange)) ||
            !sections.TryPushBack(Move(broken)) || !sections.TryPushBack(Move(good)) ||
            !AppendConvex(convexes, Span<const Vec3>(flat)) ||
            !AppendConvex(convexes, box.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
        return mesh.ReplaceContents(Move(sections), Move(convexes));
    }));

    const uint32 before = logs.Warnings();
    StaticMeshDraft draft(bench.allocator);
    REQUIRE(Read(bench, draft));
    CHECK(logs.Warnings() == before + 2);
    CHECK(ValidateMeshSource(draft.mesh));
    CHECK(draft.mesh.Count(MeshElement::Triangle) == 1);
    CHECK(draft.convexes.Size() == 1);
    REQUIRE(draft.slots.Size() == 1);
    CHECK(SlotIs(draft, 0, 0, "Section1", false));
}

// 저장한 에셋을 다시 열어 빌드하면 컴포넌트와 같은 삼각형이 나온다.
TEST(StaticMeshDraft_SavedAssetBuildsTheSameMesh) {
    LogCounts logs;
    MeshBench bench;
    REQUIRE(logs.ready && bench.ready && CreateFullQuad(bench, 0, 100.0f));
    REQUIRE(bench.CreateQuad(1, Quad(300.0f, 50.0f), false));
    REQUIRE(AddBoxConvex(bench, ConvexHalf));
    REQUIRE(SetMaterial(bench, 0, RedId) && SetMaterial(bench, 1, MissingId));
    StaticMeshDraft draft(bench.allocator);
    REQUIRE(Read(bench, draft));

    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules) && RegisterMeshTypes(env.modules));
    SessionScene scene(env, "static-mesh-draft", "static-mesh-draft-engine");
    REQUIRE(scene.Prepare(env, nullptr) && scene.Open(env));
    EditorPackageSet& packages = scene.session.Packages();
    {
        auto path = ParseLogicalPath(env.allocator, "/Game/M_Red");
        auto scope = scene.session.BeginWrite();
        REQUIRE(path && scope);
        REQUIRE(packages.Create(path.Value(), ObjectTypeIdOf<Material>(), FixedId(RedId)));
        REQUIRE(packages.Save(FixedId(RedId), scope.Value().Lock(), EditorSaveOptions{}));
        REQUIRE(packages.Close(FixedId(RedId)));
    }

    const uint32 before = logs.Warnings();
    AssetOperationReport report(env.allocator);
    REQUIRE(scene.session.CreateAsset(
        TargetPath, ObjectTypeIdOf<StaticMesh>(),
        AssetCreateInitializer::CreateLambda([&draft](const AssetCreateInitArgs& args) noexcept {
            return WriteStaticMeshDraft(draft, args);
        }),
        report));
    // 없는 머티리얼 하나다.
    CHECK(logs.Warnings() == before + 1);
    REQUIRE(packages.CloseTemporary({}));
    CHECK(packages.Find(FixedId(RedId)) == nullptr);

    auto opened = packages.Open(report.id);
    REQUIRE(opened);
    ObjectRegistry& registry = packages.Registry();
    const auto access = packages.Access();
    auto handle = registry.FindChild(access, opened.Value(), StringView());
    REQUIRE(handle);
    const StaticMesh* mesh = asset_test::Pointer<StaticMesh>(registry, handle.Value());
    const Package* package = asset_test::Pointer<Package>(registry, opened.Value());
    REQUIRE(mesh != nullptr && package != nullptr);

    REQUIRE(mesh->materialSlots.Size() == 2);
    CHECK(mesh->materialSlots[0].material.Handle() == RepresentativeOf(packages, RedId));
    CHECK(mesh->materialSlots[1].material.Handle().IsNull());
    CHECK(mesh->materialSlots[0].slotName == mesh->materialSlots[0].importedSlotName);
    REQUIRE(mesh->sectionInfo.Size() == 2);
    CHECK(mesh->sectionInfo[0].info.enableCollision);
    CHECK(!mesh->sectionInfo[1].info.enableCollision);
    CHECK(mesh->sectionInfo[1].section == 1 && mesh->sectionInfo[1].info.materialIndex == 1);
    CHECK(mesh->complexity == CollisionComplexity::ComplexAsSimple);
    CHECK(mesh->doubleSidedGeometry);
    CHECK(!mesh->sourceLods.IsEmpty() && !mesh->sourceLods[0].build.removeDegenerates);
    CHECK(mesh->lightMapCoordinateIndex == 3);
    REQUIRE(mesh->simpleCollision.convexes.Size() == 1);
    ConvexGeometry convex(env.allocator);
    REQUIRE(LoadConvexGeometry(mesh->simpleCollision.convexes[0], *package, convex));
    CHECK(convex.vertices.Size() == 8);

    REQUIRE(mesh->sourceLods.Size() == 1 && mesh->sourceLods[0].hasSource);
    MeshSource source(env.allocator);
    REQUIRE(source.Load(mesh->sourceLods[0].source, *package, env.names));
    const StringView slotNames[] = {"Section0", "Section1"};
    StaticMeshBuildInput input;
    input.source = &source;
    input.settings = mesh->sourceLods[0].build;
    input.slotNames = Span<const StringView>(slotNames);
    StaticMeshBuildResult built(env.allocator);
    REQUIRE(BuildStaticMeshLod(input, built));
    CHECK(built.VertexCount() == 8);
    // 옮긴 채널 셋 다음에 라이트맵 UV가 생긴다.
    CHECK(built.texCoordChannels == 4);
    REQUIRE(built.sections.Size() == 2 && built.indices.Size() == 12);
    for (usize section = 0; section < 2; ++section) {
        CHECK(built.sections[section].materialIndex == section);
        CHECK(built.sections[section].triangleCount == 2);
    }
    for (usize index = 0; index < 6; ++index) {
        const Vec3 expected = Quad(100.0f, 0.0f).positions[QuadIndices[index]];
        CHECK(built.positions[built.indices[index]] == expected);
    }
    CHECK(built.normals[0] == Vec3(0, 0, 1));
    CHECK(built.binormalSigns[0] == -1.0f);
}

} // namespace static_mesh_draft_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
