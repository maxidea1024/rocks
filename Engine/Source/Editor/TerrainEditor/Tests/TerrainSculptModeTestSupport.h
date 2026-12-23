#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <EditorViewport/Modes/EditorModeCall.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/StructRecord.h>
#include <Terrain/EditLayers/TerrainStandardLayer.generated.h>
#include <Terrain/EditLayers/TerrainStandardLayer.h>
#include <Terrain/TerrainSettings.generated.h>
#include <Terrain/TerrainSettings.h>
#include <TerrainEditor/TerrainEditorChangeSink.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainEditor/Tools/TerrainToolDocument.h>
#include <TerrainEditor/Tools/TerrainToolSettings.generated.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <TerrainTools/Display/TerrainWorldDisplay.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TestSupport/Test.h>

#include "TerrainEditModeTestSupport.h"

// Sculpt 탭을 켠 지형 편집 모드의 장면이다(Docs/Design/Terrain 8.9.3절, 8.9.4절). 도구의 누름과 붓
// 종류의 시험이 함께 쓴다.
namespace rocks::test::terrain_editor::sculpt_mode_support {

using namespace edit_mode_support;

// 시험 붓의 반경(cm)이다. 정점 사이가 100 cm라 3 정점이다.
inline constexpr float SculptTestRadius = 300.0f;
inline constexpr IntVec2 SculptTestVertex{3, 3};
// TerrainToolSettings::applyWithoutMovingSculpt의 id다(TerrainEditor.rocksids.json).
inline constexpr Guid SculptTestWithoutMovingField{0x860cbf15e7e444e8ull, 0xa417c67982a14777ull};
// TerrainToolSettings::brushComponentIncludesBorder와 brushTexture의 id다.
inline constexpr Guid SculptTestBorderField{0x1b052dd8f15a465aull, 0xa5f8add2416511c7ull};
inline constexpr Guid SculptTestTextureField{0xeaea80e4fb9b4869ull, 0x952654abdd71e100ull};

struct SculptModeScene : ModeScene {
    using ModeScene::ModeScene;

    // Sculpt 도구와 작은 붓으로 시작한다.
    bool StartSculpt(AssetEnv& env) noexcept {
        return Start(env) && Mode()->SetToolMode(TerrainToolMode::Sculpt) &&
               Set([](TerrainSculptValues& values) noexcept {
                   values.brushRadius = SculptTestRadius;
               }) &&
               Settle();
    }

    TransactionHistory& Level() noexcept {
        return tools.setup.History();
    }

    TransactionHistory& Settings() noexcept {
        return Mode()->Settings().History();
    }

    TerrainSculptValues Values() noexcept {
        auto borrow = Mode()->Settings().Read();
        CHECK(borrow);
        auto settings =
            borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
        CHECK(settings);
        return settings ? settings.Value()->sculpt : TerrainSculptValues{};
    }

    TerrainPaintValues PaintValues() noexcept {
        auto borrow = Mode()->Settings().Read();
        CHECK(borrow);
        auto settings =
            borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
        CHECK(settings);
        return settings ? settings.Value()->paint : TerrainPaintValues{};
    }

    template <class Change>
    bool SetPaint(Change&& change) noexcept {
        TerrainPaintValues values = PaintValues();
        change(values);
        return Mode()->Settings().SetPaint(values, "Test").IsOk();
    }

    int32 ComponentBrush() noexcept {
        auto borrow = Mode()->Settings().Read();
        CHECK(borrow);
        auto settings =
            borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
        return settings ? settings.Value()->brushComponentSize : 0;
    }

    template <class Change>
    bool Set(Change&& change) noexcept {
        TerrainSculptValues values = Values();
        change(values);
        return Mode()->Settings().SetSculpt(values, "Test").IsOk();
    }

    TerrainBrushImageValues ImageValues() noexcept {
        auto borrow = Mode()->Settings().Read();
        CHECK(borrow);
        auto settings =
            borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
        CHECK(settings);
        return settings ? settings.Value()->brushImage : TerrainBrushImageValues{};
    }

    template <class Change>
    bool SetImage(Change&& change) noexcept {
        TerrainBrushImageValues values = ImageValues();
        change(values);
        return Mode()->Settings().SetBrushImage(values, "Test").IsOk();
    }

    bool SetWithoutMoving(bool applies) noexcept {
        return SetBool(SculptTestWithoutMovingField, applies);
    }

    bool SetIncludesBorder(bool includes) noexcept {
        return SetBool(SculptTestBorderField, includes);
    }

    bool SetTexture(const AssetId& texture) noexcept {
        FieldValue value(TerrainAllocator());
        value.kind = ValueKind::SoftObjectReference;
        value.guid = texture.value;
        return SetField(SculptTestTextureField, value);
    }

    bool SetBool(const Guid& field, bool isOn) noexcept {
        FieldValue value(TerrainAllocator());
        value.kind = ValueKind::Bool;
        value.boolean = isOn;
        return SetField(field, value);
    }

    bool SetField(const Guid& field, const FieldValue& value) noexcept {
        const PathStep step{field};
        return SetField(Span<const PathStep>(&step, 1), value);
    }

    // 패널의 칸과 같은 명령으로 바꾼다. steps는 TerrainToolSettings에서 시작하는 경로다.
    bool SetField(Span<const PathStep> steps, const FieldValue& value) noexcept {
        TerrainToolDocument& settings = Mode()->Settings();
        const ObjectHandle target = settings.Settings();
        editor::CommandHeader header;
        header.requestId = ++requests;
        header.document = settings.Document().Id();
        return settings.Commands()
            .SetProperty(header, Span<const ObjectHandle>(&target, 1), PropertyPath{steps}, value)
            .IsSuccess();
    }

    // 정점의 병합 높이다. 0보다 크거나 같은 정점만 본다.
    int32 Height(IntVec2 vertex = SculptTestVertex) noexcept {
        Array<PartsValues> parts(TerrainAllocator());
        CHECK(PartsRead(tools.setup.GetWorld(), tools.guid, parts));
        const IntVec2 key(vertex.x / PartsQuads, vertex.y / PartsQuads);
        const usize at = static_cast<usize>(vertex.y % PartsQuads) * PartsVerts +
                         static_cast<usize>(vertex.x % PartsQuads);
        for (const PartsValues& part : parts) {
            if (part.key == key && at < part.heights.Size()) {
                return part.heights[at];
            }
        }

        CHECK(false);
        return 0;
    }

    void Tick(double seconds) noexcept {
        EditorModeCall call(modes);
        call.Mode()->Tick(*view, seconds);
    }

    EditorViewportPointer ShiftAt(IntVec2 key) noexcept {
        EditorViewportPointer pointer = At(key);
        pointer.modifiers.shift = true;
        return pointer;
    }

    // 붓 크기를 바꾸는 끌기의 포인터다. moved는 누른 자리에서 움직인 픽셀이다.
    EditorViewportPointer SizingAt(Vec2d moved = Vec2d()) noexcept {
        EditorViewportPointer pointer = At(IntVec2(1, 0));
        pointer.pixel = pointer.pixel + moved;
        pointer.button = EditorViewportButton::Right;
        pointer.modifiers.control = true;
        pointer.modifiers.alt = true;
        return pointer;
    }

    ObjectHandle Owner() noexcept {
        return PartsInfo(tools.setup.GetWorld(), tools.guid)->Owner();
    }

    // 맨 위에 layer를 더한다(레벨의 undo 하나). 실패하면 null이다.
    Guid AddLayer() noexcept {
        World& world = tools.setup.GetWorld();
        TerrainSettings settings(TerrainAllocator());
        editor::TransactionScope scope(Level(), "Create Layer");
        TerrainEditorChangeSink sink(Level(), world);
        if (!scope.IsOpen() || !sink.BeginOperation()) {
            return Guid{};
        }

        auto made = CreateTerrainEditLayer(world, Owner(), ObjectTypeIdOf<TerrainStandardLayer>(),
                                           Name{}, settings, sink);
        sink.EndOperation();
        return made ? made.Value() : Guid{};
    }

    const TerrainWorldDisplay::Inputs& Shown() noexcept {
        return tools.target->Display()->CurrentInputs();
    }

    bool HasNoLogs() noexcept {
        return tools.setup.EditorErrors() == 0 && tools.setup.EditorWarnings() == 0;
    }

    uint64 requests = 1000;
};

} // namespace rocks::test::terrain_editor::sculpt_mode_support

#endif // ROCKS_WITH_EDITOR_DATA
