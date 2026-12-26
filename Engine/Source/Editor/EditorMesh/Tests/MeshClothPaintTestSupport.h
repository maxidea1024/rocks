#pragma once

#include "../Private/Clothing/ClothingState.h"
#include "../Private/Clothing/Paint/ClothPainter.h"
#include "MeshClothTestSupport.h"

#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorMesh/ClothPaintSettings.h>

// 천 칠하기 시험의 공용 장면이다(Docs/Design/MeshEditor 14.7–14.8절 — MeshClothPainterTests.cpp·
// MeshClothPaintDrawTests.cpp).
namespace mesh_cloth_paint_test {

using namespace mesh_cloth_test;
using editor::ClothGradientPoint;
using editor::ClothingState;
using editor::ClothPainter;
using editor::ClothPaintMesh;
using editor::ClothPaintPointer;
using editor::ClothPaintSettings;
using editor::ClothPaintTool;

// 한 변에 정점 셋, 간격 10 cm인 판이다. 정점 번호 = y × 3 + x다.
constexpr uint32 GridSide = 3;
constexpr uint32 GridVertices = GridSide * GridSide;
constexpr float GridStep = 10.0f;
constexpr uint32 GridCenter = 4;
constexpr float GridValue = 5.0f;

inline bool MakeGrid(ClothingLod& lod) noexcept {
    Allocator& allocator = lod.simMesh.positions.GetAllocator();
    Array<Vec3> positions(allocator);
    Array<Vec3> normals(allocator);
    Array<uint32> indices(allocator);
    bool made = true;
    for (uint32 vertex = 0; vertex < GridVertices; ++vertex) {
        const float x = static_cast<float>(vertex % GridSide) * GridStep;
        const float y = static_cast<float>(vertex / GridSide) * GridStep;
        made = made && positions.TryPushBack(Vec3(x, y, 0)).IsOk() &&
               normals.TryPushBack(Vec3(0, 0, 1)).IsOk();
    }

    for (uint32 y = 0; y + 1 < GridSide; ++y) {
        for (uint32 x = 0; x + 1 < GridSide; ++x) {
            const uint32 first = y * GridSide + x;
            const uint32 corners[] = {
                first,           first + 1, first + GridSide, first + 1, first + GridSide + 1,
                first + GridSide};
            for (const uint32 corner : corners) {
                made = made && indices.TryPushBack(corner).IsOk();
            }
        }
    }

    lod.simMesh.positions = Move(positions);
    lod.simMesh.normals = Move(normals);
    lod.simMesh.indices = Move(indices);
    for (ClothWeightMap& mask : lod.weightMaps) {
        const float value = mask.values.IsEmpty() ? 0.0f : mask.values[0];
        mask.values.Clear();
        for (uint32 vertex = 0; vertex < GridVertices; ++vertex) {
            made = made && mask.values.TryPushBack(value).IsOk();
        }
    }

    return made;
}

// Cloak LOD 0이 판이고 그 첫 마스크 "Reach"(값 5)를 고른 칠하기다.
struct PainterBench {
    PainterBench() noexcept
        : window(scene.allocator, ""), state(scene.allocator), painter(scene.allocator) {
        bool grid = false;
        ready = scene.ready && AddCloths(scene, true) &&
                scene.EditBody(ClothFields,
                               [&](SkeletalMesh& mesh) noexcept {
                                   grid = MakeGrid(mesh.clothing[0].lods[0]);
                               }) &&
                grid &&
                state
                    .Start({.document = scene.bodyDoc,
                            .commands = &scene.commands,
                            .mesh = scene.body,
                            .window = &window})
                    .IsOk();
        settings.radius = 1.0f;
        settings.falloff = 1.0f;
        if (ready) {
            state.SelectCloth(0);
            painter.Start(state);
            Use(ClothPaintTool::Brush);
        }
    }

    ~PainterBench() noexcept {
        painter.Stop();
        state.Release();
    }

    void Use(ClothPaintTool tool) noexcept {
        painter.Sync(tool);
        records = Records();
    }

    usize Records() noexcept {
        return scene.bodyDoc->History().UndoCount();
    }

    // Use 뒤로 기록이 count개 늘었는지다.
    bool Recorded(usize count) noexcept {
        return Records() == records + count;
    }

    bool Undo() noexcept {
        const bool undone = scene.commands.Undo(scene.Header(scene.bodyDoc)).IsSuccess();
        painter.Sync(painter.Tool());
        return undone;
    }

    // vertex를 위(+Z)에서 똑바로 내려다보는 포인터다.
    static ClothPaintPointer At(uint32 vertex) noexcept {
        ClothPaintPointer pointer;
        pointer.origin = Vec3d(static_cast<double>(vertex % GridSide) * GridStep,
                               static_cast<double>(vertex / GridSide) * GridStep, 100.0);
        pointer.direction = Vec3d(0.0, 0.0, -1.0);
        pointer.viewPosition = pointer.origin;
        return pointer;
    }

    static ClothPaintPointer Outside() noexcept {
        ClothPaintPointer pointer = At(0);
        pointer.origin = Vec3d(-50.0, -50.0, 100.0);
        return pointer;
    }

    // 누르고 바로 떼는 획이다.
    bool Click(const ClothPaintPointer& pointer) noexcept {
        return painter.BeginStroke(settings, pointer) && painter.EndStroke();
    }

    bool Shown(uint32 vertex, float value) const noexcept {
        return vertex < painter.Values().Size() &&
               math::Abs(painter.Values()[vertex] - value) < 1.0e-3f;
    }

    // 문서에 있는 mask의 값이다.
    float Stored(uint32 vertex, uint32 mask = 0) noexcept {
        float value = -1.0f;
        CHECK(scene.ReadBody([&](const SkeletalMesh& mesh) noexcept {
            value = mesh.clothing[0].lods[0].weightMaps[mask].values[vertex];
            return true;
        }));
        return value;
    }

    Scene scene;
    RecordingWindow window;
    ClothingState state;
    ClothPainter painter;
    ClothPaintSettings settings;
    usize records = 0;
    bool ready = false;
};

} // namespace mesh_cloth_paint_test
