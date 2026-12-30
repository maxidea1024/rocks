#pragma once

#include "../Private/Collision/MeshCollisionEditing.h"
#include "MeshDetailsTestSupport.h"
#include "MeshImportFlowTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Mesh/Common/MeshSectionInfo.h>
#include <MeshTools/Import/MeshLodImport.h>
#include <PhysicsAssets/SimpleCollision.h>

// 정적 메시 충돌 편집 시험의 공용 재료다(Docs/Design/MeshEditor 16.4절 — MeshCollisionEditingTests·
// MeshCollisionCommandsTests·ConvexDecompositionTabTests).
namespace mesh_collision_test {

using namespace rocks;
using namespace mesh_details_test;
using editor::MeshCollisionEditing;
using mesh_import_flow_test::RecordingWindow;

// 닫힌 상자의 모서리와 삼각형이다. 비트 0·1·2가 X·Y·Z의 + 쪽이다.
inline constexpr uint32 BoxFaces[] = {1, 7, 3, 1, 5, 7, 0, 2, 6, 0, 6, 4, 2, 3, 7, 2, 7, 6,
                                      0, 5, 1, 0, 4, 5, 4, 7, 5, 4, 6, 7, 0, 1, 3, 0, 3, 2};

// Box 메시의 LOD 0을 상자 둘로 바꾼다: 묶음 0은 원점의 100×60×40, 묶음 1은 X 200의 같은 상자다. 첫
// 묶음만 충돌을 켠다(secondCollides면 둘 다).
inline bool PutBoxes(Scene& scene, bool secondCollides) noexcept {
    MeshSource source(scene.allocator);
    Vec3 points[16];
    uint32 corners[2 * (sizeof(BoxFaces) / sizeof(BoxFaces[0]))];
    PolygonSpec polygons[24];
    usize polygon = 0;
    for (uint32 box = 0; box < 2; ++box) {
        for (uint32 corner = 0; corner < 8; ++corner) {
            points[box * 8 + corner] =
                Vec3((corner & 1u) != 0 ? 100.0f : 0.0f, (corner & 2u) != 0 ? 60.0f : 0.0f,
                     (corner & 4u) != 0 ? 40.0f : 0.0f) +
                Vec3(200.0f * static_cast<float>(box), 0.0f, 0.0f);
        }

        for (usize face = 0; face < 12; ++face, ++polygon) {
            for (usize corner = 0; corner < 3; ++corner) {
                corners[polygon * 3 + corner] = box * 8 + BoxFaces[face * 3 + corner];
            }

            polygons[polygon] = {Span<const uint32>(corners + polygon * 3, 3), box};
        }
    }

    const StringView groups[] = {"Red", "Green"};
    MeshSourceData data(scene.allocator);
    if (!BuildPolygonMesh(source, points, polygons, 2, false) || !SlotNames(source, groups) ||
        !StageMeshSource(scene.assets.session.Packages(), FixedId(BoxId), source, scene.env.names,
                         data)) {
        return false;
    }

    const StringView fields[] = {"sourceLods", "sectionInfo"};
    return scene.EditBox(fields, [&](StaticMesh& mesh) noexcept {
        mesh.sourceLods[0].source = Move(data);
        mesh.sectionInfo.Clear();
        for (uint32 section = 0; section < 2; ++section) {
            MeshSectionInfoEntry entry;
            entry.section = section;
            entry.info.materialIndex = static_cast<int32>(section);
            entry.info.enableCollision = section == 0 || secondCollides;
            CHECK(mesh.sectionInfo.TryPushBack(entry));
        }
    });
}

// Box 메시의 충돌 편집이다.
struct CollisionBench {
    CollisionBench() noexcept : window(scene.allocator, ""), editing(scene.allocator) {
        ready = scene.ready && PutBoxes(scene, true) &&
                editing
                    .Start({.document = scene.boxDoc,
                            .commands = &scene.commands,
                            .mesh = scene.box,
                            .assets = &scene.assets.session,
                            .window = &window})
                    .IsOk();
        MarkRecords();
    }

    ~CollisionBench() noexcept {
        editing.Release();
    }

    usize UndoCount() noexcept {
        return scene.boxDoc->History().UndoCount();
    }

    void MarkRecords() noexcept {
        records = ready ? UndoCount() : 0;
    }

    // 기록이 하나 늘었고 제목이 title인지다. 센 수를 새로 잡는다.
    bool Recorded(StringView title) noexcept {
        const bool added = UndoCount() == records + 1;
        records = UndoCount();
        return added && scene.boxDoc->History().NextUndoTitle() == title;
    }

    bool Unchanged() noexcept {
        return UndoCount() == records;
    }

    bool Undo() noexcept {
        const bool undone = scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess();
        records = UndoCount();
        return undone;
    }

    // 종류마다의 형상 수다(구, 상자, 캡슐, convex).
    bool Counts(usize spheres, usize boxes, usize capsules, usize convexes) noexcept {
        return scene.ReadBox([&](const StaticMesh& mesh) noexcept {
            const SimpleCollision& shapes = mesh.simpleCollision;
            return shapes.spheres.Size() == spheres && shapes.boxes.Size() == boxes &&
                   shapes.capsules.Size() == capsules && shapes.convexes.Size() == convexes;
        });
    }

    // 고른 것이 차례까지 shapes와 같은지다.
    bool Selected(Span<const CollisionShapeRef> shapes) noexcept {
        const Span<const CollisionShapeRef> selected = editing.State().Selected();
        if (selected.Size() != shapes.Size()) {
            return false;
        }

        for (usize index = 0; index < shapes.Size(); ++index) {
            if (!(selected[index] == shapes[index])) {
                return false;
            }
        }

        return true;
    }

    bool Select(Span<const CollisionShapeRef> shapes) noexcept {
        Array<CollisionShapeRef> next(scene.allocator);
        const bool copied = next.TryAppend(shapes).IsOk();
        editing.State().Select(Move(next));
        return copied;
    }

    Scene scene;
    RecordingWindow window;
    MeshCollisionEditing editing;
    usize records = 0;
    bool ready = false;
};

} // namespace mesh_collision_test
