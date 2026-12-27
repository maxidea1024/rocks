// Sparks가 부르는 절차 메시 함수의 시험이다(Docs/Design/DynamicMesh 4.5절). 확인은 Sparks가 하고,
// 여기서는 모두 했고 모두 맞았는지 본다.
#include "ProceduralMeshScriptTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/Vector3.h>
#include <Material/MaterialBase.h>

namespace procedural_mesh_script_tests_file {

using namespace procedural_mesh_script_test_support;

namespace {

constexpr Guid RockId{0x5eed0001ull, 0x11ull};

constexpr StringView Text =
    R"spark(open class Checker : Actor {
    var Target: ProceduralMeshComponent? = null;
    var Checks: int32 = 0;
    // 처음 틀린 확인의 번호다. 0이면 모두 맞았다.
    var Failed: int32 = 0;

    fn Expect(ok: bool) {
        Checks = Checks + 1;
        if (!ok && Failed == 0) {
            Failed = Checks;
        }
    }

    fn Near(value: float, expected: float): bool {
        return value > expected - 0.001 && value < expected + 0.001;
    }

    // 넓이가 있는 수평 삼각형이다.
    fn Corners(z: float): Array<vec3> {
        return [vec3(0.0, 0.0, z), vec3(100.0, 0.0, z), vec3(0.0, 100.0, z)];
    }
}

class SectionMaker : Checker {
    on Start() {
        let mesh = Target ?? return;
        let uvs = [vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(0.0, 1.0)];
        let up = vec3(0.0, 0.0, 1.0);
        Expect(mesh.CreateMeshSection(1, Corners(5.0), [0, 1, 2], [up, up, up], uvs, true).Error == null);
        Expect(mesh.NumSections() == 2);
        Expect(mesh.MeshSectionPositions(0).Count == 0 && mesh.MeshSectionPositions(1).Count == 3);

        let indices = mesh.MeshSectionIndices(1);
        Expect(indices.Count == 3 && indices[0] == 0 && indices[1] == 1 && indices[2] == 2);
        let first = mesh.MeshSectionPositions(1)[1] ?? return;
        Expect(Near(first.X, 100.0) && Near(first.Y, 0.0) && Near(first.Z, 5.0));
        let normal = mesh.MeshSectionNormals(1)[2] ?? return;
        Expect(Near(normal.Z, 1.0));
        let uv = mesh.MeshSectionUvs(1, 0)[2] ?? return;
        Expect(Near(uv.X, 0.0) && Near(uv.Y, 1.0));

        // 없는 구간과 채널은 빈 배열이다.
        Expect(mesh.MeshSectionPositions(9).Count == 0 && mesh.MeshSectionIndices(-1).Count == 0);
        Expect(mesh.MeshSectionNormals(9).Count == 0 && mesh.MeshSectionColors(9).Count == 0);
        Expect(mesh.MeshSectionTangents(9).Count == 0 && mesh.MeshSectionUvs(9, 0).Count == 0);
        Expect(mesh.MeshSectionUvs(1, 4).Count == 0 && mesh.MeshSectionUvs(1, -1).Count == 0);

        Expect(mesh.ClearMeshSection(1).Error == null);
        Expect(mesh.NumSections() == 2 && mesh.MeshSectionPositions(1).Count == 0);
        Expect(mesh.ClearAllMeshSections().Error == null && mesh.NumSections() == 0);
    }
}

class SectionEditor : Checker {
    on Start() {
        let mesh = Target ?? return;
        _ = mesh.CreateMeshSection(0, Corners(0.0), [0, 1, 2], [], [], false);

        // 위치만 바꾸면 나머지는 그대로다.
        let half = Color(R: 1.0, G: 0.5, B: 0.0, A: 1.0);
        Expect(mesh.SetMeshSectionColors(0, [half, half, half], false).Error == null);
        Expect(mesh.UpdateMeshSection(0, Corners(7.0), [], []).Error == null);
        let moved = mesh.MeshSectionPositions(0)[0] ?? return;
        Expect(Near(moved.Z, 7.0));
        // 0.5는 128/255로 담긴다. sRGB로 바꾸면 188/255다.
        let linear = mesh.MeshSectionColors(0)[0] ?? return;
        Expect(Near(linear.R, 1.0) && Near(linear.G, 0.50196) && Near(linear.B, 0.0));
        Expect(mesh.SetMeshSectionColors(0, [half, half, half], true).Error == null);
        let encoded = mesh.MeshSectionColors(0)[0] ?? return;
        Expect(Near(encoded.R, 1.0) && Near(encoded.G, 0.73725) && Near(encoded.A, 1.0));

        let far = vec2(3.0, 4.0);
        Expect(mesh.SetMeshSectionUvs(0, 1, [far * 1.0, far, far]).Error == null);
        Expect(mesh.SetMeshSectionUvs(0, 2, [far * 2.0, far, far]).Error == null);
        Expect(mesh.SetMeshSectionUvs(0, 3, [far * 3.0, far, far]).Error == null);
        let second = mesh.MeshSectionUvs(0, 1)[0] ?? return;
        let third = mesh.MeshSectionUvs(0, 2)[0] ?? return;
        let fourth = mesh.MeshSectionUvs(0, 3)[0] ?? return;
        let start = mesh.MeshSectionUvs(0, 0)[0] ?? return;
        Expect(Near(second.X, 3.0) && Near(third.X, 6.0) && Near(fourth.X, 9.0) && Near(start.X, 0.0));

        let side = ProceduralMeshTangent(Direction: vec3(0.0, 1.0, 0.0), FlipBitangent: true);
        Expect(mesh.SetMeshSectionTangents(0, [side, side, side]).Error == null);
        let tangent = mesh.MeshSectionTangents(0)[2] ?? return;
        Expect(Near(tangent.Direction.Y, 1.0) && tangent.FlipBitangent);

        Expect(mesh.IsMeshSectionVisible(0) && !mesh.IsMeshSectionVisible(5));
        Expect(mesh.SetMeshSectionVisible(0, false).Error == null && !mesh.IsMeshSectionVisible(0));
        Expect(mesh.UsesComplexAsSimpleCollision());
        mesh.SetUseComplexAsSimpleCollision(false);
        Expect(!mesh.UsesComplexAsSimpleCollision());
    }
}

class SectionRejects : Checker {
    on Start() {
        let mesh = Target ?? return;
        let one = vec3(0.0, 0.0, 1.0);
        Expect(mesh.CreateMeshSection(0, Corners(0.0), [0, 1, -1], [], [], false).Error == Error.InvalidArgument);
        Expect(mesh.CreateMeshSection(0, Corners(0.0), [0, 1], [], [], false).Error == Error.InvalidArgument);
        Expect(mesh.CreateMeshSection(0, Corners(0.0), [0, 1, 2], [one], [], false).Error == Error.InvalidArgument);
        Expect(mesh.CreateMeshSection(-1, Corners(0.0), [0, 1, 2], [], [], false).Error == Error.InvalidArgument);
        Expect(mesh.NumSections() == 0);

        Expect(mesh.UpdateMeshSection(0, Corners(0.0), [], []).Error == Error.NotFound);
        Expect(mesh.RecalculateMeshSectionTangents(0).Error == Error.NotFound);
        Expect(mesh.ClearMeshSection(0).Error == Error.NotFound);
        _ = mesh.CreateMeshSection(0, Corners(0.0), [0, 1, 2], [], [], false);
        Expect(mesh.SetMeshSectionUvs(0, 4, []).Error == Error.InvalidArgument);
        Expect(mesh.SetMeshSectionUvs(0, -1, []).Error == Error.InvalidArgument);
        Expect(mesh.SetMeshSectionTangents(0, [ProceduralMeshTangent()]).Error == Error.InvalidArgument);
        Expect(mesh.AddCollisionConvexMesh(Corners(0.0)).Error == Error.InvalidArgument);
    }
}

class TangentMaker : Checker {
    on Start() {
        let mesh = Target ?? return;
        let wall = [vec3(0.0, 0.0, 0.0), vec3(0.0, 100.0, 0.0), vec3(0.0, 0.0, 100.0)];
        let uvs = [vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(0.0, 1.0)];
        _ = mesh.CreateMeshSection(0, wall, [0, 1, 2], [], uvs, false);
        Expect(mesh.RecalculateMeshSectionTangents(0).Error == null);
        let normal = mesh.MeshSectionNormals(0)[0] ?? return;
        Expect(normal.X * normal.X > 0.99);
        let tangent = mesh.MeshSectionTangents(0)[0] ?? return;
        Expect(tangent.Direction.Y > 0.99);
        // 위치와 UV는 그대로다.
        let place = mesh.MeshSectionPositions(0)[2] ?? return;
        let uv = mesh.MeshSectionUvs(0, 0)[1] ?? return;
        Expect(Near(place.Z, 100.0) && Near(uv.X, 1.0));
    }
}

class ShapeMaker : Checker {
    on Start() {
        let mesh = Target ?? return;
        let shapes = World.System<ProceduralMeshSystem>();
        Expect(shapes.CreateBox(mesh, 0, vec3(10.0, 20.0, 30.0), true).Error == null);
        Expect(mesh.MeshSectionPositions(0).Count == 24 && mesh.MeshSectionIndices(0).Count == 36);
        Expect(mesh.MeshSectionTangents(0).Count == 24);
        Expect(shapes.CreateGrid(mesh, 1, 3, 2, 50.0, false).Error == null);
        Expect(mesh.MeshSectionPositions(1).Count == 6 && mesh.MeshSectionIndices(1).Count == 12);
        Expect(shapes.CreateSplitGrid(mesh, 2, 3, 2, 50.0, false).Error == null);
        Expect(mesh.MeshSectionPositions(2).Count == 8 && mesh.MeshSectionIndices(2).Count == 12);
        let center = mesh.MeshSectionUvs(2, 1)[0] ?? return;
        // 칸 (0, 0)의 가운데다. 칸 수로 나누지 않고 점 수로 나눈다(UE와 같다).
        Expect(Near(center.X, 0.5 / 3.0) && Near(center.Y, 0.25));

        let forward = shapes.GridTriangles(3, 2, false);
        let backward = shapes.GridTriangles(3, 2, true);
        Expect(forward.Count == 12 && backward.Count == 12);
        Expect(forward[1] == backward[2] && forward[2] == backward[1]);
        Expect(shapes.GridTriangles(1, 5, false).Count == 0);

        Expect(shapes.CreateBox(null, 0, vec3(1.0, 1.0, 1.0), true).Error == Error.InvalidArgument);
        Expect(shapes.CreateBox(mesh, 0, vec3(-1.0, 1.0, 1.0), true).Error == Error.InvalidArgument);
        Expect(shapes.CreateGrid(mesh, 0, -1, 2, 50.0, true).Error == Error.InvalidArgument);
        Expect(mesh.MeshSectionPositions(0).Count == 24);
    }
}

class Slicer : Checker {
    var Rock: Soft<MaterialBase>? = null;
    var OtherHalf: ProceduralMeshComponent? = null;

    on Start() {
        let mesh = Target ?? return;
        let shapes = World.System<ProceduralMeshSystem>();
        _ = shapes.CreateBox(mesh, 0, vec3(50.0, 50.0, 50.0), true);
        let up = vec3(0.0, 0.0, 1.0);

        // 비껴가는 평면은 아무것도 바꾸지 않는다.
        Expect(shapes.Slice(mesh, vec3(0.0, 0.0, -90.0), up, true, ProceduralMeshCapOption.CreateNewSection, Rock) == null);
        Expect(mesh.NumSections() == 1);

        let piece = shapes.Slice(mesh, vec3(0.0, 0.0, 10.0), up, true, ProceduralMeshCapOption.CreateNewSection, Rock) ?? return;
        OtherHalf = piece;
        Expect(piece != mesh);
        Expect(mesh.NumSections() == 2 && piece.NumSections() == 2);
        var lowest = 1000.0;
        for (point in mesh.MeshSectionPositions(0)) {
            lowest = Math.Min(lowest, point.Z);
        }

        Expect(Near(lowest, 10.0));

        // 남는 조각만 필요하면 새 컴포넌트를 만들지 않는다.
        Expect(shapes.Slice(mesh, vec3(0.0, 0.0, 30.0), up, false, ProceduralMeshCapOption.NoCap, null) == null);
        Expect(mesh.NumSections() == 2 && mesh.MeshSectionPositions(1).Count == 0);
    }
}

class BadSlicer : Checker {
    on Start() {
        let mesh = Target ?? return;
        let shapes = World.System<ProceduralMeshSystem>();
        _ = shapes.CreateBox(mesh, 0, vec3(50.0, 50.0, 50.0), true);
        let zero = vec3(0.0, 0.0, 0.0);
        Expect(shapes.Slice(null, zero, vec3(0.0, 0.0, 1.0), true, ProceduralMeshCapOption.NoCap, null) == null);
        Expect(shapes.Slice(mesh, zero, zero, true, ProceduralMeshCapOption.NoCap, null) == null);
        Expect(shapes.GridTriangles(-1, 2, false).Count == 0);
        Expect(mesh.NumSections() == 1 && mesh.MeshSectionPositions(0).Count == 24);
    }
}

class ConvexMaker : Checker {
    on Start() {
        let mesh = Target ?? return;
        var points = Corners(0.0);
        points.Add(vec3(0.0, 0.0, 100.0));
        Expect(mesh.AddCollisionConvexMesh(points).Error == null);
        Expect(mesh.AddCollisionConvexMesh(points).Error == null);
    }
}

class Copier : Checker {
    var Source: StaticMeshComponent? = null;

    on Start() {
        let mesh = Target ?? return;
        let shapes = World.System<ProceduralMeshSystem>();
        Expect(shapes.CopyFromStaticMesh(null, 0, mesh, true).Error == Error.InvalidArgument);
        Expect(shapes.CopyFromStaticMesh(Source, 0, null, true).Error == Error.InvalidArgument);
        Expect(shapes.CopyFromStaticMesh(Source, -1, mesh, true).Error == Error.InvalidArgument);
        // 원본에 메시가 없다.
        Expect(shapes.CopyFromStaticMesh(Source, 0, mesh, true).Error == Error.NotFound);
    }
}

class Painter : Checker {
    var Rock: Soft<MaterialBase>? = null;

    on Start() {
        let mesh = Target ?? return;
        Expect(mesh.SetMaterial(1, Rock).Error == null);
        Expect(mesh.SetMaterial(-1, Rock).Error == Error.InvalidArgument);
    }
}
)spark";

constexpr StringView Names[] = {
    "Checker",       "Checker.Target",   "Checker.Checks", "Checker.Failed", "SectionMaker",
    "SectionEditor", "SectionRejects",   "TangentMaker",   "ShapeMaker",     "Slicer",
    "Slicer.Rock",   "Slicer.OtherHalf", "BadSlicer",      "ConvexMaker",    "Copier",
    "Copier.Source", "Painter",          "Painter.Rock"};

constexpr NamedProgram MeshProgram{Text, Names};

// component의 slot에 있는 override가 id인지다.
bool OverrideIs(World& world, ObjectHandle component, int32 slot, const Guid& id) noexcept {
    bool same = false;
    const auto read =
        world.With<ProceduralMeshComponent>(component, [&](ProceduralMeshComponent& mesh) noexcept {
            const SoftObjectRef<MaterialBase>* material = mesh.OverrideMaterial(slot);
            same = material != nullptr && material->asset.value == id;
        });
    return read && same;
}

} // namespace

// 구간을 만들고 읽고 비운다. 정점과 번호가 C++과 같은 차례로 오간다.
TEST(ProceduralMeshScript_MakesAndReadsSections) {
    ScriptedMesh scene(MeshProgram);
    REQUIRE(scene.ready);
    CHECK(scene.Passes("SectionMaker", 14));
    CHECK(scene.warnings.Count() == 0);
}

// 있는 배열만 바꾼다. 색은 정점의 8 bit로 담기고 UV는 채널마다 따로다.
TEST(ProceduralMeshScript_UpdatesOneStreamAtATime) {
    ScriptedMesh scene(MeshProgram);
    REQUIRE(scene.ready);
    CHECK(scene.Passes("SectionEditor", 16));
    CHECK(scene.warnings.Count() == 0);
}

// 잘못된 번호·길이·구간은 C++과 같은 오류이고 값을 바꾸지 않는다.
TEST(ProceduralMeshScript_RejectsBadArguments) {
    ScriptedMesh scene(MeshProgram);
    REQUIRE(scene.ready);
    CHECK(scene.Passes("SectionRejects", 12));
}

TEST(ProceduralMeshScript_RecalculatesTangents) {
    ScriptedMesh scene(MeshProgram);
    REQUIRE(scene.ready);
    CHECK(scene.Passes("TangentMaker", 4));
}

TEST(ProceduralMeshScript_BuildsShapes) {
    ScriptedMesh scene(MeshProgram);
    REQUIRE(scene.ready);
    CHECK(scene.Passes("ShapeMaker", 15));
    CHECK(scene.warnings.Count() == 0);
}

// 자른 면의 머티리얼이 두 조각의 새 구간에 들어간다.
TEST(ProceduralMeshScript_SlicesWithACapMaterial) {
    ScriptedMesh scene(MeshProgram);
    REQUIRE(scene.ready);
    const ObjectHandle slicer = scene.Run("Slicer", [&](ObjectHandle actor) noexcept {
        return scene.SetSoft(actor, "Slicer.Rock", RockId);
    });
    REQUIRE(!slicer.IsNull());
    CHECK(scene.Passed(slicer, 7));
    CHECK(scene.warnings.Count() == 0);

    ObjectHandle piece;
    REQUIRE(scene.ReadObject(slicer, "Slicer.OtherHalf", piece));
    CHECK(OverrideIs(*scene.world, piece, 1, RockId));
    CHECK(OverrideIs(*scene.world, scene.component, 1, RockId));
}

// 실패한 자르기와 격자는 빈 값이고 까닭을 Warning으로 남긴다.
TEST(ProceduralMeshScript_WarnsWhenAValueCannotBeMade) {
    ScriptedMesh scene(MeshProgram);
    REQUIRE(scene.ready);
    CHECK(scene.Passes("BadSlicer", 4));
    CHECK(scene.warnings.Count() == 3);
}

TEST(ProceduralMeshScript_AddsCollisionConvexes) {
    ScriptedMesh scene(MeshProgram);
    REQUIRE(scene.ready);
    CHECK(scene.Passes("ConvexMaker", 2));
    CHECK(scene.world->With<ProceduralMeshComponent>(
        scene.component, [](ProceduralMeshComponent& mesh) noexcept {
            CHECK(mesh.CollisionConvexMeshes().Size() == 2);
        }));
}

TEST(ProceduralMeshScript_CopyReportsMissingSources) {
    ScriptedMesh scene(MeshProgram);
    REQUIRE(scene.ready);
    const ObjectHandle copier = scene.Run("Copier", [&](ObjectHandle actor) noexcept {
        return scene.SetObject(actor, "Copier.Source", scene.staticMesh);
    });
    REQUIRE(!copier.IsNull());
    CHECK(scene.Passed(copier, 4));
}

TEST(ProceduralMeshScript_SetsAMaterial) {
    ScriptedMesh scene(MeshProgram);
    REQUIRE(scene.ready);
    const ObjectHandle painter = scene.Run("Painter", [&](ObjectHandle actor) noexcept {
        return scene.SetSoft(actor, "Painter.Rock", RockId);
    });
    REQUIRE(!painter.IsNull());
    CHECK(scene.Passed(painter, 2));
    CHECK(OverrideIs(*scene.world, scene.component, 1, RockId));
}

} // namespace procedural_mesh_script_tests_file
