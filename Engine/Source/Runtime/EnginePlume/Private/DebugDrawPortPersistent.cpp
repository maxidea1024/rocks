#include "DebugDrawPortPersistent.h"

#include "DebugDrawPortInstanceData.h"
#include "DebugDrawPortLines.h"
#include "EnginePlumeLog.h"

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeCompileTagLookup.h>
#include <Plume/PlumeCompiledEmitterData.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeLibraryEnums.h>
#include <Plume/PlumeLimits.h>
#include <Plume/PlumePortInstanceContext.h>
#include <Plume/PlumeSystemInstance.h>
#include <Plume/PlumeTypeId.h>
#include <Plume/PlumeTypeRegistry.h>
#include <Platform/Memory.h>

// DebugDrawPort 지속
// 도형이다(Docs/Design/Plume/09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md 9.19.7절 — UE
// NiagaraDataInterfaceDebugDraw.cpp 427–1419의 찾기·좌표 공간·그리기 기본값 그대로).
namespace rocks::debug_draw_persistent {

namespace {

// PlumeCoordinateSpace 값이다(UE ENiagaraCoordinateSpace).
constexpr int32 SpaceSimulation = 0;
constexpr int32 SpaceWorld = 1;
constexpr int32 SpaceLocal = 2;
// PlumeOrientationAxis 값이다(UE ENiagaraOrientationAxis).
constexpr int32 OrientationX = 0;
constexpr int32 OrientationY = 1;
constexpr int32 OrientationZ = 2;
// 형식 스크립트 차례의 시스템 스크립트 수다(PlumeCompiledScriptAt).
constexpr int32 SystemScriptCount = 2;
constexpr int32 ParticleScriptCount = 2;
constexpr float FullTurnDegrees = 360.0f;

// 도형별 매개변수 이름이다(UE ParamNames 차례 — HandlePersistentShapes 1150–1400). 아래 그리기는 이
// 번호로 읽는다.
constexpr StringView LineParams[] = {"StartLocation", "StartLocationCoordinateSpace", "EndLocation",
                                     "EndLocationCoordinateSpace", "Color"};
constexpr StringView RectangleParams[] = {"Center",
                                          "CenterCoordinateSpace",
                                          "Offset",
                                          "OffsetCoordinateSpace",
                                          "Extents",
                                          "HalfExtents",
                                          "XAxis",
                                          "YAxis",
                                          "AxisVectorsCoordinateSpace",
                                          "NumXSegments",
                                          "NumYSegments",
                                          "UnboundedPlane",
                                          "Color"};
constexpr StringView CircleParams[] = {"Center",      "CenterCoordinateSpace",
                                       "Offset",      "OffsetCoordinateSpace",
                                       "Radius",      "XAxis",
                                       "YAxis",       "AxisVectorsCoordinateSpace",
                                       "NumSegments", "Color"};
// Box만 서명 입력 차례와 다르다(UE 1230–1234).
constexpr StringView BoxParams[] = {"Center",
                                    "CenterCoordinateSpace",
                                    "Offset",
                                    "OffsetCoordinateSpace",
                                    "RotationAxis",
                                    "RotationNormalizedAngle",
                                    "RotationCoordinateSpace",
                                    "Extents",
                                    "HalfExtents",
                                    "Color"};
constexpr StringView SphereParams[] = {"Center",
                                       "Center Coordinate Space",
                                       "Offset From Center",
                                       "Offset Coordinate Space",
                                       "Radius",
                                       "Radius Coordinate Space",
                                       "Hemisphere X",
                                       "Hemisphere Y",
                                       "Hemisphere Z",
                                       "Sphere Orientation Axis",
                                       "RotationCoordinateSpace",
                                       "Additional Rotation",
                                       "NonUniform Scale",
                                       "Num Segments",
                                       "Color"};
constexpr StringView CylinderParams[] = {"Center",
                                         "CenterCoordinateSpace",
                                         "Offset",
                                         "OffsetCoordinateSpace",
                                         "Radius",
                                         "Height",
                                         "IsHalfHeight",
                                         "Hemisphere X",
                                         "Hemisphere Y",
                                         "Orientation Axis",
                                         "OrientationAxisCoordinateSpace",
                                         "NonUniform Scale",
                                         "Num Radius Segments",
                                         "Num Height Segments",
                                         "Color"};
constexpr StringView ConeParams[] = {"Center",
                                     "CenterCoordinateSpace",
                                     "Offset",
                                     "OffsetCoordinateSpace",
                                     "Angle",
                                     "Length",
                                     "Orientation Axis",
                                     "OrientationAxisCoordinateSpace",
                                     "NonUniform Scale",
                                     "Num Radius Segments",
                                     "Num Height Segments",
                                     "Color"};
constexpr StringView TorusParams[] = {"Center",
                                      "CenterCoordinateSpace",
                                      "Offset",
                                      "OffsetCoordinateSpace",
                                      "MajorRadius",
                                      "MinorRadius",
                                      "Orientation Axis",
                                      "OrientationAxisCoordinateSpace",
                                      "NonUniform Scale",
                                      "MajorRadiusSegments",
                                      "MinorRadiusSegments",
                                      "Color"};
constexpr StringView CoordinateSystemParams[] = {
    "Center",   "CenterCoordinateSpace",   "Offset", "OffsetCoordinateSpace",
    "Rotation", "RotationCoordinateSpace", "Scale"};
constexpr StringView Grid2DParams[] = {"Center",    "CenterCoordinateSpace",
                                       "Offset",    "OffsetCoordinateSpace",
                                       "Rotation",  "RotationCoordinateSpace",
                                       "Extents",   "NumCellsX",
                                       "NumCellsY", "Color"};
constexpr StringView Grid3DParams[] = {"Center",    "CenterCoordinateSpace",
                                       "Offset",    "OffsetCoordinateSpace",
                                       "Rotation",  "RotationCoordinateSpace",
                                       "Extents",   "NumCellsX",
                                       "NumCellsY", "NumCellsZ",
                                       "Color"};

// 유효 검사 태그 하나다(이름 번호와 찾는 타입 — UE bIsValid 식).
struct DebugDrawValidTag {
    uint32 param = 0;
    PlumeTypeId type;
};

struct DebugDrawShapeParams {
    Span<const StringView> names;
    DebugDrawValidTag valid[3];
    uint32 validCount = 0;
};

DebugDrawShapeParams ShapeParams(DebugDrawShape shape) noexcept {
    const DebugDrawValidTag center{0, PlumeTypes::Vec3};
    switch (shape) {
    case DebugDrawShape::Line:
        return {LineParams, {{0, PlumeTypes::Vec3}, {2, PlumeTypes::Vec3}, {}}, 2};
    case DebugDrawShape::Rectangle:
        return {RectangleParams, {center, {4, PlumeTypes::Vec2}, {}}, 2};
    case DebugDrawShape::Circle:
        return {CircleParams, {center, {4, PlumeTypes::Float}, {}}, 2};
    case DebugDrawShape::Box:
        return {BoxParams, {center, {7, PlumeTypes::Vec3}, {}}, 2};
    case DebugDrawShape::Sphere:
        return {SphereParams, {center, {4, PlumeTypes::Float}, {}}, 2};
    case DebugDrawShape::Cylinder:
        return {CylinderParams, {center, {4, PlumeTypes::Float}, {}}, 2};
    case DebugDrawShape::Cone:
        // UE는 4번(Angle)을 "Radius"라 부르며 float로 찾는다.
        return {ConeParams, {center, {4, PlumeTypes::Float}, {}}, 2};
    case DebugDrawShape::Torus:
        return {TorusParams, {center, {4, PlumeTypes::Float}, {5, PlumeTypes::Float}}, 3};
    case DebugDrawShape::CoordinateSystem:
        return {CoordinateSystemParams, {center, {}, {}}, 1};
    case DebugDrawShape::Grid2D:
        return {Grid2DParams, {center, {}, {}}, 1};
    case DebugDrawShape::Grid3D:
        return {Grid3DParams, {center, {}, {}}, 1};
    }

    return {};
}

// 태그 이름 `<key>.<param>`을 만든다.
Result<void> AppendParamNames(const String& key, Span<const StringView> params,
                              Array<String>& names) noexcept {
    if (auto reserved = names.TryReserve(params.Size()); !reserved) {
        return reserved;
    }

    for (const StringView param : params) {
        String name(names.GetAllocator());
        if (auto appended = name.TryAppend(key.View()); !appended) {
            return appended;
        }

        if (auto appended = name.TryAppend("."); !appended) {
            return appended;
        }

        if (auto appended = name.TryAppend(param); !appended) {
            return appended;
        }

        // 용량을 잡았으므로 실패하지 않는다.
        (void)names.TryPushBack(Move(name));
    }

    return Result<void>::Success();
}

bool HasTag(const PlumeCompiledSystemData& data, const PlumeCompiledScriptData& script,
            const PlumeParameterStore& users, StringView name, PlumeTypeId type) noexcept {
    // 찾기만 한다(값은 버린다). 크기는 타입 값 크기여야 한다(태그 타입은 모두 16 byte 이하).
    constexpr usize MaxTagBytes = 16;
    uint8 scratch[MaxTagBytes] = {};
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    if (layout == nullptr || layout->valueBytes > MaxTagBytes) {
        return false;
    }

    auto found = PlumeFindCompileTag(data, script, name, type, &users,
                                     Span<uint8>(scratch, layout->valueBytes));
    return found && found.Value();
}

// 형식 스크립트 차례로 (번호, 스크립트, 로컬)을 부른다(PlumeCompiledScriptAt 차례 — 9.19.7절 1).
template <class Visit>
bool ForEachScript(const PlumeCompiledSystemData& data, const PlumeSystemInstance& instance,
                   Visit&& visit) noexcept {
    if (!visit(0, data.systemSpawn, false) || !visit(1, data.systemUpdate, false)) {
        return false;
    }

    int32 index = SystemScriptCount;
    for (usize slot = 0; slot < data.emitters.Size(); ++slot) {
        const PlumeCompiledEmitterData& emitter = data.emitters[slot];
        const bool local =
            slot < instance.EmitterCount() && instance.Emitter(slot).Frame().localSpace;
        if (emitter.enabled) {
            if (!visit(index, emitter.particleSpawn, local) ||
                !visit(index + 1, emitter.particleUpdate, local)) {
                return false;
            }

            index += ParticleScriptCount;
        }

        for (const PlumeCompiledScriptData& handler : emitter.eventHandlerScripts) {
            if (!visit(index, handler, local)) {
                return false;
            }

            ++index;
        }

        // 단계 스크립트는 처리기 뒤다(형식 14 — 08.32.9.1절).
        for (const PlumeCompiledScriptData& stage : emitter.simStageScripts) {
            if (!visit(index, stage, local)) {
                return false;
            }

            ++index;
        }
    }

    return true;
}

// 찾은 도형 하나의 그리기다(UE FDebugPrim_PersistentShape::Draw*).
class DebugDrawShapeDrawer {
public:
    DebugDrawShapeDrawer(DebugDrawPortInstanceData& state, const PlumePortInstanceContext& context,
                         const PlumeCompiledScriptData& script, const DebugDrawPortShape& shape,
                         PlumeTypeId spaceType, PlumeTypeId axisType) noexcept
        : state_(state), data_(*context.compiled), script_(script), shape_(shape),
          users_(context.instance->Users()), spaceType_(spaceType), axisType_(axisType) {
        // 시뮬레이션 변환은 소유자 변환에서 tile 원점을 뺀 것이다(UE GetWorldTransform — 9.19.7절).
        simulation_ = context.instance->GetTransform();
        simulation_.translation -=
            Vec3d(context.instance->LwcTile()) * static_cast<double>(PlumeLwcTileSize);
    }

    void Draw() noexcept {
        switch (shape_.shape) {
        case DebugDrawShape::Line:
            DrawLine();
            break;
        case DebugDrawShape::Rectangle:
            DrawRectangle();
            break;
        case DebugDrawShape::Circle:
            DrawCircle();
            break;
        case DebugDrawShape::Box:
            DrawBox();
            break;
        case DebugDrawShape::Sphere:
            DrawSphere();
            break;
        case DebugDrawShape::Cylinder:
            DrawCylinder();
            break;
        case DebugDrawShape::Cone:
            DrawCone();
            break;
        case DebugDrawShape::Torus:
            DrawTorus();
            break;
        case DebugDrawShape::CoordinateSystem:
            DrawCoordinateSystem();
            break;
        case DebugDrawShape::Grid2D:
            DrawGrid2D();
            break;
        case DebugDrawShape::Grid3D:
            DrawGrid3D();
            break;
        }
    }

private:
    // 공간 태그다(UE TOptional<ENiagaraCoordinateSpace>).
    struct SpaceTag {
        bool set = false;
        int32 value = SpaceSimulation;
    };

    // 이름 번호 param의 태그를 type으로 찾아 out(count개 4 byte 성분)에 쓴다. 없으면 out은
    // 그대로다.
    bool Read(uint32 param, PlumeTypeId type, void* out, usize bytes) noexcept {
        auto found = PlumeFindCompileTag(data_, script_, shape_.names[param].View(), type, &users_,
                                         Span<uint8>(static_cast<uint8*>(out), bytes));
        return found && found.Value();
    }

    bool ReadVec3(uint32 param, Vec3& value) noexcept {
        float components[3] = {value.x, value.y, value.z};
        if (!Read(param, PlumeTypes::Vec3, components, sizeof(components))) {
            return false;
        }

        value = Vec3(components[0], components[1], components[2]);
        return true;
    }

    bool ReadVec2(uint32 param, Vec2& value) noexcept {
        float components[2] = {value.x, value.y};
        if (!Read(param, PlumeTypes::Vec2, components, sizeof(components))) {
            return false;
        }

        value = Vec2(components[0], components[1]);
        return true;
    }

    bool ReadFloat(uint32 param, float& value) noexcept {
        return Read(param, PlumeTypes::Float, &value, sizeof(value));
    }

    bool ReadInt(uint32 param, int32& value) noexcept {
        return Read(param, PlumeTypes::Int, &value, sizeof(value));
    }

    // 4 byte bool이다. 0이 아니면 참이다(UE FNiagaraBool::GetValue — PUD339).
    bool ReadBool(uint32 param, bool& value) noexcept {
        int32 bits = 0;
        if (!Read(param, PlumeTypes::Bool, &bits, sizeof(bits))) {
            return false;
        }

        value = bits != 0;
        return true;
    }

    bool ReadColor(uint32 param, LinearColor& value) noexcept {
        float components[4] = {value.r, value.g, value.b, value.a};
        if (!Read(param, PlumeTypes::Color, components, sizeof(components))) {
            return false;
        }

        value = LinearColor(components[0], components[1], components[2], components[3]);
        return true;
    }

    bool ReadQuat(uint32 param, Quat& value) noexcept {
        float components[4] = {value.x, value.y, value.z, value.w};
        if (!Read(param, PlumeTypes::Quat, components, sizeof(components))) {
            return false;
        }

        value = Quat(components[0], components[1], components[2], components[3]);
        return true;
    }

    SpaceTag ReadSpace(uint32 param) noexcept {
        SpaceTag space;
        space.set = Read(param, spaceType_, &space.value, sizeof(space.value));
        return space;
    }

    // UE GetConcreteSource: 공간 태그가 없으면 Simulation, Simulation은 스크립트 공간, 값 태그가
    // 없으면 Local이다.
    int32 ConcreteSource(bool valueSet, const SpaceTag& space) const noexcept {
        int32 concrete = space.set ? space.value : SpaceSimulation;
        if (concrete == SpaceSimulation) {
            concrete = shape_.simSpaceIsLocal ? SpaceLocal : SpaceWorld;
        }

        return valueSet ? concrete : SpaceLocal;
    }

    // 원천·목적 공간(UE는 Local↔World만 바꾸고 나머지는 "Unknown space!" 경고 뒤 그대로 둔다)을
    // 정한다. 바꿀 것이 없으면 0, Local → World면 1, World → Local이면 −1이다.
    int32 Direction(bool valueSet, const SpaceTag& source, int32 destination) noexcept {
        const int32 from = ConcreteSource(valueSet, source);
        const int32 to = ConcreteSource(true, SpaceTag{true, destination});
        if (from == to) {
            return 0;
        }

        if (from == SpaceLocal && to == SpaceWorld) {
            return 1;
        }

        if (from == SpaceWorld && to == SpaceLocal) {
            return -1;
        }

        if (!state_.warnedUnknownSpace) {
            state_.warnedUnknownSpace = true;
            Log::Warning(LogEnginePlume,
                         "Plume port DebugDrawPort of system {System} found an unknown coordinate "
                         "space ({Value}); the value is not transformed",
                         state_.instance->SystemName(), source.value);
        }

        return 0;
    }

    static Vec3d Widen(const Vec3& value) noexcept {
        return Vec3d(value.x, value.y, value.z);
    }

    static Vec3 Narrow(const Vec3d& value) noexcept {
        return Vec3(static_cast<float>(value.x), static_cast<float>(value.y),
                    static_cast<float>(value.z));
    }

    void TransformPosition(bool valueSet, Vec3& point, const SpaceTag& source,
                           int32 destination) noexcept {
        const int32 direction = Direction(valueSet, source, destination);
        if (direction > 0) {
            point = Narrow(simulation_.TransformPoint(Widen(point)));
        } else if (direction < 0) {
            // UE InverseTransformPosition: R⁻¹(p − t) · SafeScaleReciprocal(s).
            point =
                Narrow(simulation_.rotation.UnrotateVector(Widen(point) - simulation_.translation) *
                       detail::SafeScaleReciprocal(simulation_.scale));
        }
    }

    void TransformVector(bool valueSet, Vec3& vector, const SpaceTag& source,
                         int32 destination) noexcept {
        const int32 direction = Direction(valueSet, source, destination);
        if (direction > 0) {
            vector = Narrow(simulation_.TransformVector(Widen(vector)));
        } else if (direction < 0) {
            vector = Narrow(simulation_.rotation.UnrotateVector(Widen(vector)) *
                            detail::SafeScaleReciprocal(simulation_.scale));
        }
    }

    void ScaleVector(Vec3& vector, const SpaceTag& source, int32 destination) noexcept {
        const int32 direction = Direction(true, source, destination);
        const Vec3 scale = Narrow(simulation_.scale);
        if (direction > 0) {
            vector = scale * vector;
        } else if (direction < 0) {
            vector = vector / scale;
        }
    }

    // UE GetWorldTransform().Rotator().Quaternion()과 그 GetInverse()다(rotator를 거친다).
    Quat WorldRotation(bool inverse) const noexcept {
        auto rotator = Rotator<double>::TryFromQuaternion(simulation_.rotation);
        const Rotator<double> value = rotator ? rotator.Value() : Rotator<double>();
        Quatd rotation = value.ToQuaternion();
        if (inverse) {
            auto inverted = Rotator<double>::TryFromQuaternion(rotation.Conjugate());
            rotation = (inverted ? inverted.Value() : Rotator<double>()).ToQuaternion();
        }

        return Quat(rotation);
    }

    void TransformQuat(bool valueSet, Quat& rotation, const SpaceTag& source,
                       int32 destination) noexcept {
        const int32 direction = Direction(valueSet, source, destination);
        if (direction != 0) {
            rotation = WorldRotation(direction < 0) * rotation;
        }
    }

    // 반쪽 크기 태그가 참이거나 없으면 참이다(UE (Half.IsSet() && Half) || !Half.IsSet()).
    bool HalveExtents(uint32 param) noexcept {
        bool half = false;
        return !ReadBool(param, half) || half;
    }

    void DrawLine() noexcept {
        Vec3 start = Vec3::Zero();
        Vec3 end = Vec3::Zero();
        LinearColor color = LinearColor::Red();
        const bool startSet = ReadVec3(0, start);
        const SpaceTag startSpace = ReadSpace(1);
        const bool endSet = ReadVec3(2, end);
        const SpaceTag endSpace = ReadSpace(3);
        (void)ReadColor(4, color);
        TransformPosition(startSet, start, startSpace, SpaceSimulation);
        TransformPosition(endSet, end, endSpace, SpaceSimulation);
        // UE FVector3f != (NaN 성분이면 다름).
        if (start.x != end.x || start.y != end.y || start.z != end.z) {
            debug_draw_lines::AddLine(state_, start, end, color);
        }
    }

    void DrawRectangle() noexcept {
        Vec3 center = Vec3::Zero();
        Vec3 offset = Vec3::Zero();
        Vec2 extents(10.0f, 10.0f);
        Vec3 xAxis(1.0f, 0.0f, 0.0f);
        Vec3 yAxis(0.0f, 1.0f, 0.0f);
        int32 segmentsX = 1;
        int32 segmentsY = 1;
        bool unbounded = false;
        LinearColor color = LinearColor::Green();
        const bool centerSet = ReadVec3(0, center);
        const SpaceTag centerSpace = ReadSpace(1);
        const bool offsetSet = ReadVec3(2, offset);
        const SpaceTag offsetSpace = ReadSpace(3);
        const bool extentsSet = ReadVec2(4, extents);
        const bool halve = HalveExtents(5);
        const bool xSet = ReadVec3(6, xAxis);
        const bool ySet = ReadVec3(7, yAxis);
        const SpaceTag axisSpace = ReadSpace(8);
        (void)ReadInt(9, segmentsX);
        (void)ReadInt(10, segmentsY);
        (void)ReadBool(11, unbounded);
        (void)ReadColor(12, color);
        TransformPosition(centerSet, center, centerSpace, SpaceSimulation);
        TransformVector(offsetSet, offset, offsetSpace, SpaceSimulation);
        TransformVector(xSet, xAxis, axisSpace, SpaceSimulation);
        TransformVector(ySet, yAxis, axisSpace, SpaceSimulation);
        if (halve) {
            extents = Vec2(extents.x * 0.5f, extents.y * 0.5f);
        }

        if (extentsSet) {
            debug_draw_lines::AddRectangle(state_, center + offset, xAxis, yAxis, extents,
                                           segmentsX, segmentsY, color, unbounded);
        }
    }

    void DrawCircle() noexcept {
        Vec3 center = Vec3::Zero();
        Vec3 offset = Vec3::Zero();
        float radius = 10.0f;
        Vec3 xAxis(1.0f, 0.0f, 0.0f);
        Vec3 yAxis(0.0f, 1.0f, 0.0f);
        int32 segments = 1;
        LinearColor color = LinearColor::Green();
        const bool centerSet = ReadVec3(0, center);
        const SpaceTag centerSpace = ReadSpace(1);
        const bool offsetSet = ReadVec3(2, offset);
        const SpaceTag offsetSpace = ReadSpace(3);
        const bool radiusSet = ReadFloat(4, radius);
        const bool xSet = ReadVec3(5, xAxis);
        const bool ySet = ReadVec3(6, yAxis);
        const SpaceTag axisSpace = ReadSpace(7);
        (void)ReadInt(8, segments);
        (void)ReadColor(9, color);
        TransformPosition(centerSet, center, centerSpace, SpaceSimulation);
        TransformVector(offsetSet, offset, offsetSpace, SpaceSimulation);
        TransformVector(xSet, xAxis, axisSpace, SpaceSimulation);
        TransformVector(ySet, yAxis, axisSpace, SpaceSimulation);
        if (radiusSet) {
            debug_draw_lines::AddCircle(state_, center + offset, xAxis, yAxis, radius, segments,
                                        color);
        }
    }

    void DrawBox() noexcept {
        Vec3 center = Vec3::Zero();
        Vec3 offset = Vec3::Zero();
        Vec3 rotationAxis(0.0f, 0.0f, 1.0f);
        float normalizedAngle = 0.0f;
        Vec3 extents(10.0f, 10.0f, 10.0f);
        LinearColor color = LinearColor::Green();
        const bool centerSet = ReadVec3(0, center);
        const SpaceTag centerSpace = ReadSpace(1);
        const bool offsetSet = ReadVec3(2, offset);
        const SpaceTag offsetSpace = ReadSpace(3);
        (void)ReadVec3(4, rotationAxis);
        (void)ReadFloat(5, normalizedAngle);
        const SpaceTag rotationSpace = ReadSpace(6);
        const bool extentsSet = ReadVec3(7, extents);
        const bool halve = HalveExtents(8);
        (void)ReadColor(9, color);
        TransformPosition(centerSet, center, centerSpace, SpaceSimulation);
        TransformVector(offsetSet, offset, offsetSpace, SpaceSimulation);
        // UE FQuat4f(축, 각): 반각 sin·cos를 축에 곱한다(축은 정규화하지 않는다).
        float sine = 0.0f;
        float cosine = 0.0f;
        math::SinCos(0.5f * math::DegreesToRadians(normalizedAngle * FullTurnDegrees), sine,
                     cosine);
        const Quat rotation(sine * rotationAxis.x, sine * rotationAxis.y, sine * rotationAxis.z,
                            cosine);
        Quat worldRotation = Quat::Identity();
        TransformQuat(true, worldRotation, rotationSpace, SpaceWorld);
        Vec3 worldScale = Vec3::One();
        ScaleVector(worldScale, rotationSpace, SpaceWorld);
        if (halve) {
            extents /= 2.0f;
        }

        if (extentsSet) {
            Vec3 point = center + offset;
            TransformPosition(true, point, SpaceTag{true, SpaceSimulation}, SpaceWorld);
            debug_draw_lines::AddBox(state_, point, rotation, extents, worldRotation, worldScale,
                                     color);
        }
    }

    void DrawSphere() noexcept {
        Vec3 center = Vec3::Zero();
        Vec3 offset = Vec3::Zero();
        float radius = 1.0f;
        bool hemiX = true;
        bool hemiY = true;
        bool hemiZ = true;
        Vec3 orientationAxis(1.0f, 0.0f, 0.0f);
        Quat additionalRotation = Quat::Identity();
        Vec3 nonUniformScale = Vec3::One();
        int32 segments = 36;
        LinearColor color = LinearColor::Green();
        const bool centerSet = ReadVec3(0, center);
        const SpaceTag centerSpace = ReadSpace(1);
        const bool offsetSet = ReadVec3(2, offset);
        const SpaceTag offsetSpace = ReadSpace(3);
        const bool radiusSet = ReadFloat(4, radius);
        const SpaceTag radiusSpace = ReadSpace(5);
        (void)ReadBool(6, hemiX);
        (void)ReadBool(7, hemiY);
        (void)ReadBool(8, hemiZ);
        (void)ReadVec3(9, orientationAxis);
        // RotationCoordinateSpace(10)는 UE도 읽지만 쓰지 않는다.
        (void)ReadSpace(10);
        (void)ReadQuat(11, additionalRotation);
        (void)ReadVec3(12, nonUniformScale);
        (void)ReadInt(13, segments);
        (void)ReadColor(14, color);
        const Vec3 radii = nonUniformScale * Vec3(radius, radius, radius);
        TransformPosition(centerSet, center, centerSpace, SpaceSimulation);
        TransformVector(offsetSet, offset, offsetSpace, SpaceSimulation);
        const Quat axisRotation =
            debug_draw_lines::FindBetweenVectors(Vec3(1.0f, 0.0f, 0.0f), orientationAxis) *
            additionalRotation;
        // world 회전·크기의 원천은 Radius Coordinate Space다(UE 812–814).
        Quat worldRotation = Quat::Identity();
        TransformQuat(true, worldRotation, radiusSpace, SpaceWorld);
        Vec3 worldScale = Vec3::One();
        ScaleVector(worldScale, radiusSpace, SpaceWorld);
        if (radiusSet) {
            Vec3 point = center + offset;
            TransformPosition(true, point, SpaceTag{true, SpaceSimulation}, SpaceWorld);
            debug_draw_lines::AddSphere(state_, point, radii, axisRotation, worldRotation,
                                        worldScale, segments, hemiX, hemiY, hemiZ, color);
        }
    }

    void DrawCylinder() noexcept {
        Vec3 center = Vec3::Zero();
        Vec3 offset = Vec3::Zero();
        float radius = 10.0f;
        float height = 5.0f;
        bool halfHeight = false;
        bool hemiX = false;
        bool hemiY = false;
        int32 axis = OrientationZ;
        Vec3 nonUniformScale = Vec3::One();
        int32 radiusSegments = 16;
        int32 heightSegments = 1;
        LinearColor color = LinearColor::Green();
        const bool centerSet = ReadVec3(0, center);
        const SpaceTag centerSpace = ReadSpace(1);
        const bool offsetSet = ReadVec3(2, offset);
        const SpaceTag offsetSpace = ReadSpace(3);
        const bool radiusSet = ReadFloat(4, radius);
        (void)ReadFloat(5, height);
        (void)ReadBool(6, halfHeight);
        (void)ReadBool(7, hemiX);
        (void)ReadBool(8, hemiY);
        (void)Read(9, axisType_, &axis, sizeof(axis));
        const SpaceTag axisSpace = ReadSpace(10);
        (void)ReadVec3(11, nonUniformScale);
        (void)ReadInt(12, radiusSegments);
        (void)ReadInt(13, heightSegments);
        (void)ReadColor(14, color);
        TransformPosition(centerSet, center, centerSpace, SpaceWorld);
        TransformVector(offsetSet, offset, offsetSpace, SpaceWorld);
        Quat worldRotation =
            axis == OrientationX   ? Rotator<float>(0.0f, 90.0f, -90.0f).ToQuaternion()
            : axis == OrientationY ? Rotator<float>(0.0f, 0.0f, -90.0f).ToQuaternion()
                                   : Quat::Identity();
        TransformQuat(true, worldRotation, axisSpace, SpaceWorld);
        if (halfHeight) {
            height *= 2.0f;
        }

        if (radiusSet) {
            debug_draw_lines::AddCylinder(state_, center + offset, worldRotation, height, radius,
                                          heightSegments, radiusSegments, color, hemiX, hemiY,
                                          nonUniformScale, true);
        }
    }

    void DrawCone() noexcept {
        Vec3 center = Vec3::Zero();
        Vec3 offset = Vec3::Zero();
        float angle = 25.0f;
        float length = 10.0f;
        Vec3 orientationAxis(0.0f, 0.0f, 1.0f);
        Vec3 nonUniformScale = Vec3::One();
        int32 radiusSegments = 16;
        int32 heightSegments = 1;
        LinearColor color = LinearColor::Green();
        const bool centerSet = ReadVec3(0, center);
        const SpaceTag centerSpace = ReadSpace(1);
        const bool offsetSet = ReadVec3(2, offset);
        const SpaceTag offsetSpace = ReadSpace(3);
        const bool angleSet = ReadFloat(4, angle);
        const bool lengthSet = ReadFloat(5, length);
        (void)ReadVec3(6, orientationAxis);
        const SpaceTag axisSpace = ReadSpace(7);
        (void)ReadVec3(8, nonUniformScale);
        (void)ReadInt(9, radiusSegments);
        (void)ReadInt(10, heightSegments);
        (void)ReadColor(11, color);
        TransformPosition(centerSet, center, centerSpace, SpaceWorld);
        TransformVector(offsetSet, offset, offsetSpace, SpaceWorld);
        Quat worldRotation =
            debug_draw_lines::FindBetweenNormals(Vec3(0.0f, 0.0f, 1.0f), orientationAxis);
        TransformQuat(true, worldRotation, axisSpace, SpaceWorld);
        // UE가 계산하는 반 길이 offset(HalfOffset)은 쓰이지 않는다. 꼭짓점이 가운데에 온다(928).
        const float radius = length * math::Tan(math::DegreesToRadians(angle));
        if (lengthSet || angleSet) {
            debug_draw_lines::AddCone(state_, center + offset, worldRotation, length, radius, 0.0f,
                                      heightSegments, radiusSegments, color, nonUniformScale,
                                      false);
        }
    }

    void DrawTorus() noexcept {
        Vec3 center = Vec3::Zero();
        Vec3 offset = Vec3::Zero();
        float majorRadius = 25.0f;
        float minorRadius = 5.0f;
        Vec3 orientationAxis(0.0f, 0.0f, 1.0f);
        int32 majorSegments = 16;
        int32 minorSegments = 8;
        LinearColor color = LinearColor::Green();
        const bool centerSet = ReadVec3(0, center);
        const SpaceTag centerSpace = ReadSpace(1);
        const bool offsetSet = ReadVec3(2, offset);
        const SpaceTag offsetSpace = ReadSpace(3);
        const bool majorSet = ReadFloat(4, majorRadius);
        const bool minorSet = ReadFloat(5, minorRadius);
        (void)ReadVec3(6, orientationAxis);
        const SpaceTag axisSpace = ReadSpace(7);
        // NonUniform Scale(8)은 UE도 읽지만 쓰지 않는다.
        Vec3 nonUniformScale = Vec3::One();
        (void)ReadVec3(8, nonUniformScale);
        // 칸 수는 UE가 float 타입으로 찾는다(태그는 int라 늘 못 찾는다 — 9.19.7절). 찾으면 4 byte를
        // 그대로 int로 읽는다(UE GetValue<int32>).
        (void)Read(9, PlumeTypes::Float, &majorSegments, sizeof(majorSegments));
        (void)Read(10, PlumeTypes::Float, &minorSegments, sizeof(minorSegments));
        (void)ReadColor(11, color);
        TransformPosition(centerSet, center, centerSpace, SpaceWorld);
        TransformVector(offsetSet, offset, offsetSpace, SpaceWorld);
        Quat worldRotation = Quat::Identity();
        TransformQuat(true, worldRotation, axisSpace, SpaceWorld);
        orientationAxis = worldRotation.RotateVector(orientationAxis);
        if (minorSet || majorSet) {
            debug_draw_lines::AddTorus(state_, center + offset, orientationAxis, majorRadius,
                                       minorRadius, majorSegments, minorSegments, color);
        }
    }

    void DrawCoordinateSystem() noexcept {
        Vec3 center = Vec3::Zero();
        Vec3 offset = Vec3::Zero();
        Quat rotation = Quat::Identity();
        float scale = 1.0f;
        const bool centerSet = ReadVec3(0, center);
        const SpaceTag centerSpace = ReadSpace(1);
        const bool offsetSet = ReadVec3(2, offset);
        const SpaceTag offsetSpace = ReadSpace(3);
        const bool rotationSet = ReadQuat(4, rotation);
        const SpaceTag rotationSpace = ReadSpace(5);
        const bool scaleSet = ReadFloat(6, scale);
        TransformPosition(centerSet, center, centerSpace, SpaceSimulation);
        TransformVector(offsetSet, offset, offsetSpace, SpaceSimulation);
        TransformQuat(rotationSet, rotation, rotationSpace, SpaceSimulation);
        if (scaleSet) {
            debug_draw_lines::AddCoordinateSystem(state_, center + offset, rotation, scale);
        }
    }

    // Grid2D·Grid3D 공통 앞부분이다(가운데·offset·회전).
    void ReadGridFrame(Vec3& point, Quat& rotation) noexcept {
        Vec3 center = Vec3::Zero();
        Vec3 offset = Vec3::Zero();
        const bool centerSet = ReadVec3(0, center);
        const SpaceTag centerSpace = ReadSpace(1);
        const bool offsetSet = ReadVec3(2, offset);
        const SpaceTag offsetSpace = ReadSpace(3);
        const bool rotationSet = ReadQuat(4, rotation);
        const SpaceTag rotationSpace = ReadSpace(5);
        TransformPosition(centerSet, center, centerSpace, SpaceSimulation);
        TransformVector(offsetSet, offset, offsetSpace, SpaceSimulation);
        TransformQuat(rotationSet, rotation, rotationSpace, SpaceSimulation);
        point = center + offset;
    }

    void DrawGrid2D() noexcept {
        Vec2 extents(10.0f, 10.0f);
        int32 cellsX = 10;
        int32 cellsY = 10;
        LinearColor color = LinearColor::Green();
        Vec3 point;
        Quat rotation = Quat::Identity();
        const bool extentsSet = ReadVec2(6, extents);
        (void)ReadInt(7, cellsX);
        (void)ReadInt(8, cellsY);
        (void)ReadColor(9, color);
        ReadGridFrame(point, rotation);
        // 칸 > 0 검사가 없다(UE 1036 — 칸 0은 NaN 선, 넘기기에서 빠진다).
        if (extentsSet) {
            debug_draw_lines::AddGrid2D(state_, point, rotation, extents, cellsX, cellsY, color);
        }
    }

    void DrawGrid3D() noexcept {
        Vec3 extents(10.0f, 10.0f, 10.0f);
        int32 cellsX = 10;
        int32 cellsY = 10;
        int32 cellsZ = 10;
        LinearColor color = LinearColor::Green();
        Vec3 point;
        Quat rotation = Quat::Identity();
        const bool extentsSet = ReadVec3(6, extents);
        (void)ReadInt(7, cellsX);
        (void)ReadInt(8, cellsY);
        (void)ReadInt(9, cellsZ);
        (void)ReadColor(10, color);
        ReadGridFrame(point, rotation);
        if (extentsSet) {
            debug_draw_lines::AddGrid3D(state_, point, rotation, extents, cellsX, cellsY, cellsZ,
                                        color);
        }
    }

    DebugDrawPortInstanceData& state_;
    const PlumeCompiledSystemData& data_;
    const PlumeCompiledScriptData& script_;
    const DebugDrawPortShape& shape_;
    const PlumeParameterStore& users_;
    PlumeTypeId spaceType_;
    PlumeTypeId axisType_;
    Transform simulation_;
};

} // namespace

void Resolve(DebugDrawPortInstanceData& state, const PlumePortInstanceContext& context) noexcept {
    if (state.resolvedShapes || state.shapeKeys.IsEmpty() || context.compiled == nullptr) {
        return;
    }

    state.shapes.Clear();
    state.resolvedShapes = true;
    const PlumeCompiledSystemData& data = *context.compiled;
    const PlumeParameterStore& users = context.instance->Users();
    bool failed = false;
    for (const DebugDrawPortShapeKey& key : state.shapeKeys) {
        const DebugDrawShapeParams params = ShapeParams(key.shape);
        const bool visited = ForEachScript(
            data, *context.instance,
            [&](int32 index, const PlumeCompiledScriptData& script, bool local) noexcept {
                DebugDrawPortShape shape(state.shapes.GetAllocator());
                if (auto names = AppendParamNames(key.key, params.names, shape.names); !names) {
                    failed = true;
                    return false;
                }

                bool valid = false;
                for (uint32 tag = 0; tag < params.validCount && !valid; ++tag) {
                    const DebugDrawValidTag& check = params.valid[tag];
                    valid =
                        HasTag(data, script, users, shape.names[check.param].View(), check.type);
                }

                if (!valid) {
                    return true;
                }

                shape.shape = key.shape;
                shape.script = index;
                shape.simSpaceIsLocal = local;
                if (auto pushed = state.shapes.TryPushBack(Move(shape)); !pushed) {
                    failed = true;
                    return false;
                }

                return true;
            });
        if (!visited || failed) {
            // 이번 초기화에서는 지속 도형이 없다(9.19.7절 3).
            state.shapes.Clear();
            debug_draw_lines::WarnOutOfMemory(state);
            return;
        }
    }
}

void Draw(DebugDrawPortInstanceData& state, const PlumePortInstanceContext& context) noexcept {
    if (state.shapes.IsEmpty() || context.compiled == nullptr) {
        return;
    }

    auto spaceType = PlumeTypeRegistry::Find(PlumeCoordinateSpaceTypeName);
    auto axisType = PlumeTypeRegistry::Find(PlumeOrientationAxisTypeName);
    if (!spaceType || !axisType) {
        // 라이브러리 enum은 엔진 타입 등록이 올린다. 없으면 서술 등록부터 실패했다.
        return;
    }

    for (const DebugDrawPortShape& shape : state.shapes) {
        const PlumeCompiledScriptData* script =
            PlumeCompiledScriptAt(*context.compiled, shape.script);
        if (script == nullptr) {
            continue;
        }

        DebugDrawShapeDrawer drawer(state, context, *script, shape, spaceType.Value(),
                                    axisType.Value());
        drawer.Draw();
    }
}

} // namespace rocks::debug_draw_persistent
