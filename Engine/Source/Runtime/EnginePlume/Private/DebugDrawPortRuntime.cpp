#include "DebugDrawPortRuntime.h"

#include "DebugDrawPortInstanceData.h"
#include "DebugDrawPortLines.h"
#include "DebugDrawPortNames.h"
#include "DebugDrawPortPersistent.h"
#include "EnginePlumeLog.h"
#include "EnginePlumeVariables.h"
#include "PlumeDebugLineSource.h"

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Base/PlacementNew.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Plume/PlumeCompileTagLookup.h>
#include <Plume/PlumeCompiledSpecifierData.h>
#include <Plume/PlumeLimits.h>
#include <Plume/PlumePortBindInfo.h>
#include <Plume/PlumePortInstanceContext.h>
#include <Plume/PlumeSystemInstance.h>
#include <PlumeVm/PlumeVmExternal.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <World/World.h>

// DebugDrawPort 실행 객체와 VM 함수다(Docs/Design/Plume/09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md
// 9.19.5–9.19.8절 — UE NiagaraDataInterfaceDebugDraw.cpp DrawDebug·PerInstanceTick·
// PerInstanceTickPostSimulate·GetVMExternalFunction).
namespace rocks {

namespace {

namespace debug_names = debug_draw_port;

// 원·구 칸 범위(UE VM 앞 clamp)다.
constexpr int32 RoundMinSegments = 4;
constexpr int32 RoundMaxSegments = 16;
// 사각형 칸 범위(UE VM 앞 clamp — AddRectangle이 다시 clamp한다)다.
constexpr int32 RectangleVmMinSegments = 1;
constexpr int32 RectangleVmMaxSegments = 16;
#if ROCKS_DEBUG_DRAWING
// 묶음 색을 batcher 색으로 바꿀 때 쓴다(BatcherColor — 디버그 그리기가 있는 빌드만).
constexpr float ColorByteScale = 255.0f;
constexpr uint32 ColorByteMask = 0xFFu;
constexpr uint32 RedShift = 24;
constexpr uint32 GreenShift = 16;
constexpr uint32 BlueShift = 8;
#endif

#if ROCKS_DEBUG_DRAWING
DebugDrawPortInstanceData& DebugDrawStateOf(const PlumeVmExternalContext& context) noexcept {
    return *static_cast<DebugDrawPortInstanceData*>(context.UserData());
}
#endif

int32 ClampInt(int32 value, int32 minimum, int32 maximum) noexcept {
    return value < minimum ? minimum : (value < maximum ? value : maximum);
}

// 행 하나의 입력을 서명 차례로 읽는다(UE FNDIInputParam::GetAndAdvance).
class DebugDrawRowReader {
public:
    DebugDrawRowReader(const PlumeVmExternalContext& context, int32 row) noexcept
        : context_(context), row_(row) {
    }

    float Float() noexcept {
        return context_.InputFloat(cursor_++, row_);
    }

    int32 Int() noexcept {
        return context_.InputInt(cursor_++, row_);
    }

    // VM bool은 0이 아니면 참이다(UE FNiagaraBool).
    bool Bool() noexcept {
        return Int() != 0;
    }

    Vec2 Vector2() noexcept {
        const float x = Float();
        const float y = Float();
        return Vec2(x, y);
    }

    Vec3 Vector3() noexcept {
        const float x = Float();
        const float y = Float();
        const float z = Float();
        return Vec3(x, y, z);
    }

    Quat Rotation() noexcept {
        const float x = Float();
        const float y = Float();
        const float z = Float();
        const float w = Float();
        return Quat(x, y, z, w);
    }

    LinearColor Color() noexcept {
        const float r = Float();
        const float g = Float();
        const float b = Float();
        const float a = Float();
        return LinearColor(r, g, b, a);
    }

private:
    const PlumeVmExternalContext& context_;
    int32 row_;
    uint32 cursor_ = 0;
};

// 즉시 함수 하나의 행 그리기다. Execute는 행마다 먼저 읽고, 거짓인 행도 나머지 입력을 읽는다.
template <void (*DrawRow)(DebugDrawPortInstanceData&, DebugDrawRowReader&, bool)>
ErrorCode DrawRows(const PlumeVmExternalContext& context) noexcept {
#if ROCKS_DEBUG_DRAWING
    if (engine_plume_variables::DebugDrawEnabledVar.GetOrDefault() == 0) {
        return ErrorCode::None;
    }

    DebugDrawPortInstanceData& state = DebugDrawStateOf(context);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        DebugDrawRowReader reader(context, row);
        const bool execute = reader.Bool();
        DrawRow(state, reader, execute);
    }
#else
    (void)context;
#endif
    return ErrorCode::None;
}

void LineRow(DebugDrawPortInstanceData& state, DebugDrawRowReader& in, bool execute) noexcept {
    const Vec3 start = in.Vector3();
    const Vec3 end = in.Vector3();
    const LinearColor color = in.Color();
    if (execute) {
        debug_draw_lines::AddLine(state, start, end, color);
    }
}

void RectangleRow(DebugDrawPortInstanceData& state, DebugDrawRowReader& in, bool execute) noexcept {
    const Vec3 center = in.Vector3();
    const Vec3 xAxis = in.Vector3();
    const Vec3 yAxis = in.Vector3();
    const Vec2 extents = in.Vector2();
    const int32 segmentsX = ClampInt(in.Int(), RectangleVmMinSegments, RectangleVmMaxSegments);
    const int32 segmentsY = ClampInt(in.Int(), RectangleVmMinSegments, RectangleVmMaxSegments);
    const LinearColor color = in.Color();
    const bool unbounded = in.Bool();
    if (execute) {
        debug_draw_lines::AddRectangle(state, center, xAxis, yAxis, extents, segmentsX, segmentsY,
                                       color, unbounded);
    }
}

void CircleRow(DebugDrawPortInstanceData& state, DebugDrawRowReader& in, bool execute) noexcept {
    const Vec3 center = in.Vector3();
    const Vec3 xAxis = in.Vector3();
    const Vec3 yAxis = in.Vector3();
    const float radius = in.Float();
    const int32 segments = ClampInt(in.Int(), RoundMinSegments, RoundMaxSegments);
    const LinearColor color = in.Color();
    if (execute) {
        debug_draw_lines::AddCircle(state, center, xAxis, yAxis, radius, segments, color);
    }
}

void BoxRow(DebugDrawPortInstanceData& state, DebugDrawRowReader& in, bool execute) noexcept {
    const Vec3 center = in.Vector3();
    const Quat rotation = in.Rotation();
    const Vec3 extents = in.Vector3();
    const LinearColor color = in.Color();
    if (execute) {
        debug_draw_lines::AddBox(state, center, rotation, extents, Quat::Identity(), Vec3::One(),
                                 color);
    }
}

void SphereRow(DebugDrawPortInstanceData& state, DebugDrawRowReader& in, bool execute) noexcept {
    const Vec3 center = in.Vector3();
    const float radius = in.Float();
    const int32 segments = ClampInt(in.Int(), RoundMinSegments, RoundMaxSegments);
    const LinearColor color = in.Color();
    if (execute) {
        debug_draw_lines::AddSphere(state, center, Vec3(radius, radius, radius), Quat::Identity(),
                                    Quat::Identity(), Vec3::One(), segments, true, true, true,
                                    color);
    }
}

void CylinderRow(DebugDrawPortInstanceData& state, DebugDrawRowReader& in, bool execute) noexcept {
    const Vec3 center = in.Vector3();
    const Vec3 axis = in.Vector3();
    const float height = in.Float();
    const float radius = in.Float();
    const int32 heightSegments = in.Int();
    const int32 radiusSegments = in.Int();
    const LinearColor color = in.Color();
    if (execute) {
        // UE AddCylinder(축): FindBetweenNormals(위, 축), 온 원기둥·크기 1·세로 가운데.
        const Quat rotation = debug_draw_lines::FindBetweenNormals(Vec3(0.0f, 0.0f, 1.0f), axis);
        debug_draw_lines::AddCylinder(state, center, rotation, height, radius, heightSegments,
                                      radiusSegments, color, false, false, Vec3::One(), true);
    }
}

void ConeRow(DebugDrawPortInstanceData& state, DebugDrawRowReader& in, bool execute) noexcept {
    const Vec3 center = in.Vector3();
    const Vec3 axis = in.Vector3();
    const float height = in.Float();
    const float radiusTop = in.Float();
    const float radiusBottom = in.Float();
    const int32 heightSegments = in.Int();
    const int32 radiusSegments = in.Int();
    const LinearColor color = in.Color();
    if (execute) {
        // UE AddCone(축): FindBetweenVectors(위, 축), 크기 1·세로 가운데.
        const Quat rotation = debug_draw_lines::FindBetweenVectors(Vec3(0.0f, 0.0f, 1.0f), axis);
        debug_draw_lines::AddCone(state, center, rotation, height, radiusTop, radiusBottom,
                                  heightSegments, radiusSegments, color, Vec3::One(), true);
    }
}

void TorusRow(DebugDrawPortInstanceData& state, DebugDrawRowReader& in, bool execute) noexcept {
    const Vec3 center = in.Vector3();
    const Vec3 axis = in.Vector3();
    const float majorRadius = in.Float();
    const float minorRadius = in.Float();
    const int32 majorSegments = in.Int();
    const int32 minorSegments = in.Int();
    const LinearColor color = in.Color();
    if (execute) {
        debug_draw_lines::AddTorus(state, center, axis, majorRadius, minorRadius, majorSegments,
                                   minorSegments, color);
    }
}

void CoordinateSystemRow(DebugDrawPortInstanceData& state, DebugDrawRowReader& in,
                         bool execute) noexcept {
    const Vec3 location = in.Vector3();
    const Quat rotation = in.Rotation();
    const float scale = in.Float();
    if (execute) {
        debug_draw_lines::AddCoordinateSystem(state, location, rotation, scale);
    }
}

void Grid2DRow(DebugDrawPortInstanceData& state, DebugDrawRowReader& in, bool execute) noexcept {
    const Vec3 center = in.Vector3();
    const Quat rotation = in.Rotation();
    const Vec2 extents = in.Vector2();
    const int32 cellsX = in.Int();
    const int32 cellsY = in.Int();
    const LinearColor color = in.Color();
    if (execute && cellsX > 0 && cellsY > 0) {
        debug_draw_lines::AddGrid2D(state, center, rotation, extents, cellsX, cellsY, color);
    }
}

void Grid3DRow(DebugDrawPortInstanceData& state, DebugDrawRowReader& in, bool execute) noexcept {
    const Vec3 center = in.Vector3();
    const Quat rotation = in.Rotation();
    const Vec3 extents = in.Vector3();
    const int32 cellsX = in.Int();
    const int32 cellsY = in.Int();
    const int32 cellsZ = in.Int();
    const LinearColor color = in.Color();
    if (execute && cellsX > 0 && cellsY > 0 && cellsZ > 0) {
        debug_draw_lines::AddGrid3D(state, center, rotation, extents, cellsX, cellsY, cellsZ,
                                    color);
    }
}

// 지속 함수 VM이다(UE DrawDebugPersistent — 아무것도 하지 않는다. 그리기는 뒤 tick).
ErrorCode DrawNothingRows(const PlumeVmExternalContext& context) noexcept {
    (void)context;
    return ErrorCode::None;
}

struct DebugDrawImmediateShape {
    StringView name;
    uint32 inputs;
    PlumeVmExternalFunction function;
};

constexpr DebugDrawImmediateShape DebugDrawImmediateShapes[] = {
    {debug_names::DrawLine, debug_names::LineInputs, &DrawRows<&LineRow>},
    {debug_names::DrawRectangle, debug_names::RectangleInputs, &DrawRows<&RectangleRow>},
    {debug_names::DrawCircle, debug_names::CircleInputs, &DrawRows<&CircleRow>},
    {debug_names::DrawBox, debug_names::BoxInputs, &DrawRows<&BoxRow>},
    {debug_names::DrawSphere, debug_names::SphereInputs, &DrawRows<&SphereRow>},
    {debug_names::DrawCylinder, debug_names::CylinderInputs, &DrawRows<&CylinderRow>},
    {debug_names::DrawCone, debug_names::ConeInputs, &DrawRows<&ConeRow>},
    {debug_names::DrawTorus, debug_names::TorusInputs, &DrawRows<&TorusRow>},
    {debug_names::DrawCoordinateSystem, debug_names::CoordinateSystemInputs,
     &DrawRows<&CoordinateSystemRow>},
    {debug_names::DrawGrid2D, debug_names::Grid2DInputs, &DrawRows<&Grid2DRow>},
    {debug_names::DrawGrid3D, debug_names::Grid3DInputs, &DrawRows<&Grid3DRow>},
};

struct DebugDrawPersistentShape {
    StringView name;
    uint32 inputs;
    DebugDrawShape shape;
};

constexpr DebugDrawPersistentShape DebugDrawPersistentShapes[] = {
    {debug_names::DrawLinePersistent, debug_names::LinePersistentInputs, DebugDrawShape::Line},
    {debug_names::DrawRectanglePersistent, debug_names::RectanglePersistentInputs,
     DebugDrawShape::Rectangle},
    {debug_names::DrawCirclePersistent, debug_names::CirclePersistentInputs,
     DebugDrawShape::Circle},
    {debug_names::DrawBoxPersistent, debug_names::BoxPersistentInputs, DebugDrawShape::Box},
    {debug_names::DrawSpherePersistent, debug_names::SpherePersistentInputs,
     DebugDrawShape::Sphere},
    {debug_names::DrawCylinderPersistent, debug_names::CylinderPersistentInputs,
     DebugDrawShape::Cylinder},
    {debug_names::DrawConePersistent, debug_names::ConePersistentInputs, DebugDrawShape::Cone},
    {debug_names::DrawTorusPersistent, debug_names::TorusPersistentInputs, DebugDrawShape::Torus},
    {debug_names::DrawCoordinateSystemPersistent, debug_names::CoordinateSystemPersistentInputs,
     DebugDrawShape::CoordinateSystem},
    {debug_names::DrawGrid2DPersistent, debug_names::Grid2DPersistentInputs,
     DebugDrawShape::Grid2D},
    {debug_names::DrawGrid3DPersistent, debug_names::Grid3DPersistentInputs,
     DebugDrawShape::Grid3D},
};

// 지속 함수 specifier가 Identifier·CompilerTagKey 둘(차례 상관없음)이면 key 값을 돌려준다(아니면
// null).
const String* PersistentKey(Span<const PlumeCompiledSpecifierData> specifiers) noexcept {
    constexpr usize PersistentSpecifierCount = 2;
    if (specifiers.Size() != PersistentSpecifierCount) {
        return nullptr;
    }

    const String* key = nullptr;
    bool identifier = false;
    for (const PlumeCompiledSpecifierData& specifier : specifiers) {
        if (specifier.key.View() == PlumeCompilerTagKeySpecifier) {
            key = &specifier.value;
        } else if (specifier.key.View() == debug_names::IdentifierSpecifier) {
            identifier = true;
        }
    }

    return identifier ? key : nullptr;
}

// UE AddNamedPersistentShape: 같은 (key, 도형)이 없으면 더하고 다시 찾게 한다.
Result<void> AddShapeKey(DebugDrawPortInstanceData& state, DebugDrawShape shape,
                         StringView key) noexcept {
    for (const DebugDrawPortShapeKey& existing : state.shapeKeys) {
        if (existing.shape == shape && existing.key.View() == key) {
            return Result<void>::Success();
        }
    }

    DebugDrawPortShapeKey added(state.shapeKeys.GetAllocator());
    added.shape = shape;
    if (auto copied = added.key.TryAppend(key); !copied) {
        return copied;
    }

    if (auto pushed = state.shapeKeys.TryPushBack(Move(added)); !pushed) {
        return pushed;
    }

    state.resolvedShapes = false;
    return Result<void>::Success();
}

#if ROCKS_DEBUG_DRAWING
void WarnNoWorld(DebugDrawPortInstanceData& state) noexcept {
    if (state.warnedNoWorld) {
        return;
    }

    state.warnedNoWorld = true;
    Log::Warning(LogEnginePlume,
                 "Plume port DebugDrawPort of system {System} has no World; its functions return "
                 "defaults",
                 state.instance->SystemName());
}

void WarnNoLineBatch(DebugDrawPortInstanceData& state) noexcept {
    if (state.warnedNoLineBatch) {
        return;
    }

    state.warnedNoLineBatch = true;
    Log::Warning(LogEnginePlume,
                 "Plume port DebugDrawPort of system {System} found no LineBatchSubsystem; debug "
                 "lines are not drawn",
                 state.instance->SystemName());
}

void WarnNonFinite(DebugDrawPortInstanceData& state) noexcept {
    if (state.warnedNonFinite) {
        return;
    }

    state.warnedNonFinite = true;
    Log::Warning(LogEnginePlume,
                 "Plume port DebugDrawPort of system {System} skipped debug lines with non-finite "
                 "points",
                 state.instance->SystemName());
}

bool FiniteLine(const Vec3d& start, const Vec3d& end) noexcept {
    return start.IsFinite() && end.IsFinite();
}

// UE 묶음 색(선형 8비트)을 batcher 색(sRGB 8비트)으로 바꾼다(9.19.8절).
Color BatcherColor(uint32 packed) noexcept {
    const auto channel = [packed](uint32 shift) noexcept {
        return static_cast<float>((packed >> shift) & ColorByteMask) / ColorByteScale;
    };
    return LinearColor(channel(RedShift), channel(GreenShift), channel(BlueShift), channel(0))
        .ToSRGB();
}

// 모은 선을 World 좌표로 바꿔 World 공급자에 넘긴다(9.19.8절). World·LineBatch가 없는 tick은 넘긴
// 선을 비운다(등록이 남아 있어도 지난 프레임 선이 남지 않는다).
void Submit(DebugDrawPortInstanceData& state, const PlumePortInstanceContext& context) noexcept {
    const PlumeWorldSubsystem* plume = PlumeWorldSubsystem::FromInstance(*context.instance);
    if (plume == nullptr) {
        state.submitted.Clear();
        WarnNoWorld(state);
        return;
    }

    World* world = plume->GetWorld();
    LineBatchSubsystem* lineBatch =
        world != nullptr ? world->GetSubsystem<LineBatchSubsystem>() : nullptr;
    PlumeDebugLineSource* source = plume->DebugLines();
    if (lineBatch == nullptr || source == nullptr) {
        state.submitted.Clear();
        WarnNoLineBatch(state);
        return;
    }

    if (state.source != source) {
        // 다른 World로 옮겨 온 인스턴스는 옛 공급자에서 먼저 뺀다.
        if (state.source != nullptr) {
            state.source->Unregister(state.submitted);
            state.source = nullptr;
        }

        if (auto registered = source->Register(*lineBatch, state.submitted); !registered) {
            state.submitted.Clear();
            debug_draw_lines::WarnOutOfMemory(state);
            return;
        }

        state.source = source;
    }

    state.submitted.Clear();
    if (auto reserved = state.submitted.TryReserve(state.lines.Size()); !reserved) {
        debug_draw_lines::WarnOutOfMemory(state);
        return;
    }

    // 시뮬레이션 좌표 + tile 원점 = World 위치(PlumeLwcTile 규칙의 거꾸로).
    const Vec3d tileOrigin =
        Vec3d(context.instance->LwcTile()) * static_cast<double>(PlumeLwcTileSize);
    for (const DebugDrawPortLine& line : state.lines) {
        BatchedLine batched;
        batched.start = tileOrigin + Vec3d(line.start.x, line.start.y, line.start.z);
        batched.end = tileOrigin + Vec3d(line.end.x, line.end.y, line.end.z);
        if (!FiniteLine(batched.start, batched.end)) {
            WarnNonFinite(state);
            continue;
        }

        batched.color = BatcherColor(line.color);
        batched.depthGroup = DebugDepthGroup::World;
        // 용량을 잡았으므로 실패하지 않는다.
        (void)state.submitted.TryPushBack(batched);
    }
}
#endif

} // namespace

DebugDrawPortRuntime::DebugDrawPortRuntime(Allocator& allocator,
                                           uint32 overrideMaxLineInstances) noexcept
    : allocator_(&allocator), overrideMaxLineInstances_(overrideMaxLineInstances) {
}

Result<void>
DebugDrawPortRuntime::InitInstance(void* data,
                                   const PlumePortInstanceContext& context) const noexcept {
    DebugDrawPortInstanceData* state = ConstructAt<DebugDrawPortInstanceData>(data, *allocator_);
    state->instance = context.instance;
    return Result<void>::Success();
}

void DebugDrawPortRuntime::DestroyInstance(void* data,
                                           const PlumePortInstanceContext& context) const noexcept {
    (void)context;
    auto* state = static_cast<DebugDrawPortInstanceData*>(data);
    if (state->source != nullptr) {
        state->source->Unregister(state->submitted);
    }

    DestroyAt(state);
}

bool DebugDrawPortRuntime::TickInstance(void* data, const PlumePortInstanceContext& context,
                                        float deltaSeconds) const noexcept {
    (void)context;
    (void)deltaSeconds;
    auto& state = *static_cast<DebugDrawPortInstanceData*>(data);
    state.lines.Clear();
    // UE 3053–3061: 상한은 int32 최대를 넘지 않는다.
    constexpr uint32 MaxLineLimit = static_cast<uint32>(NumericLimits<int32>::Max());
    state.maxLines = math::Min(overrideMaxLineInstances_, MaxLineLimit);
    return false;
}

bool DebugDrawPortRuntime::TickInstancePostSimulate(void* data,
                                                    const PlumePortInstanceContext& context,
                                                    float deltaSeconds) const noexcept {
    (void)deltaSeconds;
#if ROCKS_DEBUG_DRAWING
    auto& state = *static_cast<DebugDrawPortInstanceData*>(data);
    if (engine_plume_variables::DebugDrawEnabledVar.GetOrDefault() != 0) {
        debug_draw_persistent::Resolve(state, context);
        debug_draw_persistent::Draw(state, context);
    }

    // CVar가 0이어도 넘긴다(지난 선이 지워진다 — UE도 빈 버퍼를 넘긴다).
    Submit(state, context);
#else
    (void)data;
    (void)context;
#endif
    return false;
}

Result<PlumeVmBoundExternal> DebugDrawPortRuntime::Bind(const PlumePortBindInfo& info,
                                                        void* data) const noexcept {
    using BindResult = Result<PlumeVmBoundExternal>;
    if (data == nullptr || info.functionVersion != debug_names::FunctionVersion ||
        info.outputCount != 0) {
        return BindResult::Failure(ErrorCode::NotFound);
    }

    if (info.specifiers.IsEmpty()) {
        for (const DebugDrawImmediateShape& shape : DebugDrawImmediateShapes) {
            if (info.function == shape.name && info.inputCount == shape.inputs) {
                return BindResult::Success(PlumeVmBoundExternal{shape.function, data});
            }
        }

        return BindResult::Failure(ErrorCode::NotFound);
    }

    const String* key = PersistentKey(info.specifiers);
    if (key == nullptr || key->IsEmpty()) {
        // 빈 key는 UE도 함수를 두지 않는다(결합 실패 — 컴파일은 빈 key를 만들지 않는다).
        return BindResult::Failure(ErrorCode::NotFound);
    }

    auto& state = *static_cast<DebugDrawPortInstanceData*>(data);
    for (const DebugDrawPersistentShape& shape : DebugDrawPersistentShapes) {
        if (info.function == shape.name && info.inputCount == shape.inputs) {
            if (auto added = AddShapeKey(state, shape.shape, key->View()); !added) {
                return BindResult::Failure(added.Error());
            }

            return BindResult::Success(PlumeVmBoundExternal{&DrawNothingRows, data});
        }
    }

    return BindResult::Failure(ErrorCode::NotFound);
}

} // namespace rocks
