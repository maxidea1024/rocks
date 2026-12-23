#include "BakeMaterialContextEval.h"

#include "BakeMaterialEvalCommon.h"
#include "BakeMaterialValues.h"
#include "BakeSupplyCanvas.h"
#include "BakeSupplyGeometry.h"

#include <MaterialCompiler/MaterialIrValue.h>
#include <MaterialSchema/MaterialContextValue.h>
#include <MaterialSchema/MaterialDoubleSplit.h>
#include <MaterialSchema/MaterialConstantProgram.h>
#include <Platform/PlatformMath.h>

namespace rocks::bake_material_context_eval {

namespace {

using bake_material::BakeMaterialBatch;
using bake_material::BakeMaterialSlot;
using bake_material::BakeSupplyInstance;

// 값 하나의 최대 원소 수다(Float4x4).
constexpr uint32 MaxElements = 16;
constexpr uint32 VectorComponents = 3;
constexpr uint32 MatrixSide = 4;

uint32 LaneCount(const BakeMaterialBatch& batch, BakeMaterialSlot out) noexcept {
    return out.wide ? batch.laneCount : 1;
}

// values를 형 type의 칸에 쓴다(Double은 tile·offset, Bool은 0·1).
void Write(material::IrType type, const double* values, uint32* words) noexcept {
    const uint32 elements = bake_material::EvalElements(type);
    for (uint32 element = 0; element < elements; ++element) {
        const double value = values[element];
        switch (type.scalar) {
        case material::IrScalar::Float:
            words[element] = bake_material::EvalBits(static_cast<float>(value));
            break;
        case material::IrScalar::Double: {
            const material::MaterialDoubleParts parts = material::SplitMaterialDouble(value);
            words[element * bake_material::EvalDoubleWords] = bake_material::EvalBits(parts.tile);
            words[element * bake_material::EvalDoubleWords + 1] =
                bake_material::EvalBits(parts.offset);
            break;
        }
        case material::IrScalar::Bool:
            words[element] = value != 0.0 ? 1 : 0;
            break;
        default:
            // 정수 문맥 값의 굽기 값은 모두 0이다.
            words[element] = 0;
            break;
        }
    }
}

void WriteVector(material::IrType type, const Vec3d& value, uint32* words) noexcept {
    const double values[MaxElements] = {value.x, value.y, value.z};
    Write(type, values, words);
}

// 칸 하나를 성분 components개로 읽는다. 폭이 성분 수의 두 배면 Double(tile·offset)이다. 폭이 맞지
// 않으면 거짓이다.
bool Read(const BakeMaterialSlot& slot, uint32 lane, uint32 components, double* values) noexcept {
    const uint32* words = slot.Lane(lane);
    if (slot.width == components) {
        for (uint32 component = 0; component < components; ++component) {
            values[component] = bake_material::EvalFloat(words[component]);
        }

        return true;
    }

    if (slot.width != components * bake_material::EvalDoubleWords) {
        return false;
    }

    for (uint32 component = 0; component < components; ++component) {
        const uint32* parts = words + component * bake_material::EvalDoubleWords;
        const double tile = bake_material::EvalFloat(parts[0]);
        values[component] =
            tile * material::MaterialDoubleTileSize + bake_material::EvalFloat(parts[1]);
    }

    return true;
}

// 첫 인자를 벡터로 읽는다. 인자가 없거나 폭이 다르면 거짓이다.
bool ReadVector(Span<const BakeMaterialSlot> arguments, uint32 lane, Vec3d& out) noexcept {
    double values[VectorComponents] = {};
    if (arguments.IsEmpty() || !Read(arguments[0], lane, VectorComponents, values)) {
        return false;
    }

    out = Vec3d(values[0], values[1], values[2]);
    return true;
}

// world bounds 반 크기다(MaterialPassSupply.rsh MaterialPassWorldBoundsExtent).
Vec3d WorldBoundsExtent(const BakeSupplyInstance& instance) noexcept {
    const Mat4d& matrix = instance.localToWorld;
    return (matrix.GetScaledAxis(0) * instance.boundsExtent.x).GetAbs() +
           (matrix.GetScaledAxis(1) * instance.boundsExtent.y).GetAbs() +
           (matrix.GetScaledAxis(2) * instance.boundsExtent.z).GetAbs();
}

// world 구 반지름이다(MaterialPassSupply.rsh MaterialPassWorldSphereRadius).
double WorldSphereRadius(const BakeSupplyInstance& instance) noexcept {
    const Vec3d x = instance.localToWorld.GetScaledAxis(0);
    const Vec3d y = instance.localToWorld.GetScaledAxis(1);
    const Vec3d z = instance.localToWorld.GetScaledAxis(2);
    const Vec3d squared = x * x + y * y + z * z;
    const double scaled =
        instance.sphereRadius * platform::PlatformMath::Sqrt(squared.MaxComponent());
    const double diagonal = WorldBoundsExtent(instance).Length();
    return scaled < diagonal ? scaled : diagonal;
}

// 인자 0에 function(Vec3d) → Vec3d를 적용해 칸마다 쓴다.
template <typename Function>
Result<void> MapVector(const material::IrValue& value, Span<const BakeMaterialSlot> arguments,
                       const BakeMaterialBatch& batch, BakeMaterialSlot out,
                       Function function) noexcept {
    const uint32 lanes = LaneCount(batch, out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        Vec3d input;
        if (!ReadVector(arguments, lane, input)) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        WriteVector(value.type, function(input), out.Lane(lane));
    }

    return Result<void>::Success();
}

// 모든 칸에 같은 값을 쓴다.
void Broadcast(const material::IrValue& value, const double* values, const BakeMaterialBatch& batch,
               BakeMaterialSlot out) noexcept {
    const uint32 lanes = LaneCount(batch, out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        Write(value.type, values, out.Lane(lane));
    }
}

} // namespace

} // namespace rocks::bake_material_context_eval

namespace rocks::bake_material {

Result<void> FillTypeDefault(const material::MaterialContextValue& context,
                             const material::IrValue& value, Span<const BakeMaterialSlot> arguments,
                             const BakeMaterialBatch& batch, BakeMaterialSlot out) noexcept {
    using namespace bake_material_context_eval;
    if (context.defaultArgument != material::NoDefaultArgument) {
        return FillArgument(value, arguments, static_cast<usize>(context.defaultArgument), batch,
                            out);
    }

    double values[MaxElements] = {};
    if (value.type.IsMatrix()) {
        for (uint32 row = 0; row < value.type.rows; ++row) {
            values[row * value.type.components + row] = 1.0;
        }
    } else {
        for (uint32 component = 0; component < material::MaxMaterialPinDefaultComponents;
             ++component) {
            values[component] = context.defaultValue.values[component];
        }
    }

    Broadcast(value, values, batch, out);
    return Result<void>::Success();
}

void FillConstant(const BakeContextRule& rule, const material::IrValue& value,
                  const BakeMaterialBatch& batch, BakeMaterialSlot out) noexcept {
    using namespace bake_material_context_eval;
    double values[MaxElements] = {};
    for (uint32 component = 0; component < BakeContextComponents; ++component) {
        values[component] = rule.constant[component];
    }

    Broadcast(value, values, batch, out);
}

Result<void> FillArgument(const material::IrValue& value, Span<const BakeMaterialSlot> arguments,
                          usize index, const BakeMaterialBatch& batch,
                          BakeMaterialSlot out) noexcept {
    using namespace bake_material_context_eval;
    if (index >= arguments.Size()) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    const BakeMaterialSlot& argument = arguments[index];
    const uint32 lanes = LaneCount(batch, out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        // 같은 폭이면 bit를 그대로 옮긴다(Double은 tile·offset 쌍을 다시 나누지 않는다). 폭만
        // 보므로 Float2 인자와 Double1 결과처럼 폭이 같고 형이 다른 짝은 가리지 못한다(통과·
        // defaultArgument 값에는 그런 짝이 없다 — 성분 수가 늘 같다).
        if (argument.width == out.width) {
            for (uint32 word = 0; word < out.width; ++word) {
                out.Lane(lane)[word] = argument.Lane(lane)[word];
            }

            continue;
        }

        double values[MaxElements] = {};
        if (!Read(argument, lane, EvalElements(value.type), values)) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        Write(value.type, values, out.Lane(lane));
    }

    return Result<void>::Success();
}

Result<void> FillGeometry(const BakeSupplyState& state, BakeContextField field,
                          const material::IrValue& value, Span<const BakeMaterialSlot> arguments,
                          const BakeMaterialBatch& batch, BakeMaterialSlot out) noexcept {
    using namespace bake_material_context_eval;
    const uint32 lanes = LaneCount(batch, out);
    const bool texCoord = field == BakeContextField::TexCoord;
    if (texCoord) {
        // 격자 묶음의 픽셀 단계 TexCoord는 평가기가 CustomizedUv 보간으로 채운다(14.9.2절 IG4a2b).
        const bool pixel =
            batch.kind == BakeMaterialBatchKind::Grid && batch.corner >= BakeMaterialCorners;
        if (pixel || arguments.IsEmpty() || arguments[0].width != 1) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (state.space == BakeSupplySpace::Material) {
        // 재질 공간의 기하 값은 캔버스 꼭짓점 UV(채널 0)뿐이다.
        if (!texCoord) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (uint32 lane = 0; lane < lanes; ++lane) {
            if (arguments[0].Lane(lane)[0] != 0) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            const Vec2 uv = BakeCanvasUvs[TriangleOf(state, lane)][batch.corner];
            const double values[MaxElements] = {uv.x, uv.y};
            Write(value.type, values, out.Lane(lane));
        }

        return Result<void>::Success();
    }

    const BakeSupplyMesh& mesh = *state.mesh;
    const Mat4d& localToWorld = state.instance->localToWorld;
    const BakeNoScaleAxes axes = NoScaleAxesOf(*state.instance);
    const auto normalOf = [&mesh](uint32 vertex) noexcept { return mesh.normals[vertex]; };
    const auto positionOf = [&mesh](uint32 vertex) noexcept { return mesh.positions[vertex]; };
    for (uint32 lane = 0; lane < lanes; ++lane) {
        BakeSupplySample sample;
        if (!SampleOf(state, batch, lane, sample)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        uint32* result = out.Lane(lane);
        switch (field) {
        case BakeContextField::TexCoord:
        case BakeContextField::LightmapUv: {
            const uint32 channel = texCoord ? arguments[0].Lane(lane)[0] : mesh.lightmapChannel;
            const Vec2 uv = sample.Evaluate([&mesh, channel](uint32 vertex) noexcept {
                return MeshTexCoord(mesh, channel, vertex);
            });
            const double values[MaxElements] = {uv.x, uv.y};
            Write(value.type, values, result);
            break;
        }
        case BakeContextField::VertexColor: {
            // 정점 색이 없으면 흰색이다(UE LocalVertexFactory 기본 색 stream).
            const Vec4 color = sample.Evaluate([&mesh](uint32 vertex) noexcept {
                return mesh.colors.IsEmpty() ? Vec4(1.0f, 1.0f, 1.0f, 1.0f) : mesh.colors[vertex];
            });
            const double values[MaxElements] = {color.x, color.y, color.z, color.w};
            Write(value.type, values, result);
            break;
        }
        case BakeContextField::LocalPosition:
            WriteVector(value.type, Vec3d(sample.Evaluate(positionOf)), result);
            break;
        case BakeContextField::LocalNormal:
            WriteVector(value.type, Vec3d(sample.Evaluate(normalOf)), result);
            break;
        case BakeContextField::WorldPosition:
            WriteVector(value.type, localToWorld.TransformPoint(Vec3d(sample.Evaluate(positionOf))),
                        result);
            break;
        case BakeContextField::VertexNormal:
            WriteVector(value.type, Vec3d(SurfaceBasis(state, axes, sample).normal), result);
            break;
        case BakeContextField::VertexTangent:
            WriteVector(value.type, Vec3d(SurfaceBasis(state, axes, sample).tangent), result);
            break;
        case BakeContextField::TangentSign: {
            const double values[MaxElements] = {SurfaceBasis(state, axes, sample).sign};
            Write(value.type, values, result);
            break;
        }
        case BakeContextField::TangentToWorld: {
            const BakeSurfaceBasis basis = SurfaceBasis(state, axes, sample);
            const Vec3 binormal = basis.Binormal();
            const double values[MaxElements] = {basis.tangent.x, basis.tangent.y, basis.tangent.z,
                                                binormal.x,      binormal.y,      binormal.z,
                                                basis.normal.x,  basis.normal.y,  basis.normal.z};
            Write(value.type, values, result);
            break;
        }
        case BakeContextField::TangentVectorToWorld:
        case BakeContextField::TangentNormalToWorld:
        case BakeContextField::WorldVectorToTangent: {
            Vec3d input;
            if (!ReadVector(arguments, lane, input)) {
                return Result<void>::Failure(ErrorCode::TypeMismatch);
            }

            const BakeSurfaceBasis basis = SurfaceBasis(state, axes, sample);
            const Vec3d tangent(basis.tangent);
            const Vec3d binormal(basis.Binormal());
            const Vec3d normal(basis.normal);
            if (field == BakeContextField::WorldVectorToTangent) {
                // mul(M, v) — 행마다 내적(MaterialPassTransformWorldVectorToTangent).
                WriteVector(value.type,
                            Vec3d(Dot(tangent, input), Dot(binormal, input), Dot(normal, input)),
                            result);
                break;
            }

            // mul(v, M)이고 법선은 정규화한다(길이 0이면 0 벡터 — 유한한 고정값).
            const Vec3d world = tangent * input.x + binormal * input.y + normal * input.z;
            WriteVector(value.type,
                        field == BakeContextField::TangentNormalToWorld
                            ? world.NormalizedOr(Vec3d::Zero())
                            : world,
                        result);
            break;
        }
        default:
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

Result<void> FillPrimitive(const BakeSupplyState& state, BakeContextField field,
                           const material::IrValue& value, Span<const BakeMaterialSlot> arguments,
                           const BakeMaterialBatch& batch, BakeMaterialSlot out) noexcept {
    using namespace bake_material_context_eval;
    const BakeSupplyInstance& instance = *state.instance;
    const Mat4d& toWorld = instance.localToWorld;
    const Mat4d& toLocal = instance.worldToLocal;
    Vec3d vector = Vec3d::Zero();
    switch (field) {
    case BakeContextField::LocalPositionToWorld:
        return MapVector(value, arguments, batch, out, [&toWorld](const Vec3d& input) noexcept {
            return toWorld.TransformPoint(input);
        });
    case BakeContextField::LocalVectorToWorld:
        return MapVector(value, arguments, batch, out, [&toWorld](const Vec3d& input) noexcept {
            return toWorld.TransformVector(input);
        });
    case BakeContextField::WorldPositionToLocal:
        return MapVector(value, arguments, batch, out, [&toLocal](const Vec3d& input) noexcept {
            return toLocal.TransformPoint(input);
        });
    case BakeContextField::WorldVectorToLocal:
        return MapVector(value, arguments, batch, out, [&toLocal](const Vec3d& input) noexcept {
            return toLocal.TransformVector(input);
        });
    case BakeContextField::LocalToWorld:
    case BakeContextField::WorldToLocal: {
        const Mat4d& matrix = field == BakeContextField::LocalToWorld ? toWorld : toLocal;
        static_assert(MatrixSide * MatrixSide == MaxElements);
        if (EvalElements(value.type) != MaxElements) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        Broadcast(value, matrix.m, batch, out);
        return Result<void>::Success();
    }
    case BakeContextField::ObjectRadius:
        vector.x = WorldSphereRadius(instance);
        break;
    case BakeContextField::ObjectPosition:
        // world bounds 중심이다(MaterialPassRelativeBoundsCenter — Actor 위치가 아니다).
        vector = toWorld.TransformPoint(instance.boundsCenter);
        break;
    case BakeContextField::ActorPosition:
        vector = instance.actorPosition;
        break;
    case BakeContextField::ObjectBounds:
        vector = WorldBoundsExtent(instance);
        break;
    case BakeContextField::ObjectOrientation:
        vector = toWorld.GetScaledAxis(2).NormalizedOr(Vec3d::Zero());
        break;
    case BakeContextField::LocalBoundsHalf:
        vector = instance.boundsExtent;
        break;
    case BakeContextField::LocalBoundsFull:
        vector = instance.boundsExtent * 2.0;
        break;
    case BakeContextField::LocalBoundsMin:
        vector = instance.boundsCenter - instance.boundsExtent;
        break;
    case BakeContextField::LocalBoundsMax:
        vector = instance.boundsCenter + instance.boundsExtent;
        break;
    default:
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const double values[MaxElements] = {vector.x, vector.y, vector.z};
    Broadcast(value, values, batch, out);
    return Result<void>::Success();
}

Result<void> FillView(const BakeSupplyState& state, BakeContextField field,
                      const material::IrValue& value, const BakeMaterialBatch& batch,
                      BakeMaterialSlot out) noexcept {
    using namespace bake_material_context_eval;
    using shader::ShaderCapabilityTier;
    const BakeSupplyView& view = *state.view;
    const double side = GridSideOf(state, batch);
    const uint32 lanes = LaneCount(batch, out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        double values[MaxElements] = {};
        switch (field) {
        case BakeContextField::ViewSize:
            values[0] = side;
            values[1] = side;
            break;
        case BakeContextField::SceneTexelSize:
            values[0] = 1.0 / side;
            values[1] = 1.0 / side;
            break;
        case BakeContextField::PixelPosition:
        case BakeContextField::SvPosition:
        case BakeContextField::ViewportUv:
        case BakeContextField::ScreenPosition: {
            const Vec2d position = GridPositionOf(state, batch, lane);
            const double u = position.x / side;
            const double v = position.y / side;
            if (field == BakeContextField::ViewportUv) {
                values[0] = u;
                values[1] = v;
            } else if (field == BakeContextField::ScreenPosition) {
                // 정사영 clip 위치다(UE SvPositionToScreenPosition, w = 1).
                values[0] = 2.0 * u - 1.0;
                values[1] = 1.0 - 2.0 * v;
                values[3] = 1.0;
            } else {
                values[0] = position.x;
                values[1] = position.y;
                values[3] = 1.0;
            }

            break;
        }
        case BakeContextField::RenderPathDeferred:
            values[0] = view.deferred ? 1.0 : 0.0;
            break;
        case BakeContextField::RenderPathForwardPlus:
            values[0] = view.deferred ? 0.0 : 1.0;
            break;
        case BakeContextField::CapabilityTierSm5:
            values[0] = view.capabilityTier == ShaderCapabilityTier::Sm5 ? 1.0 : 0.0;
            break;
        case BakeContextField::CapabilityTierSm6:
            values[0] = view.capabilityTier == ShaderCapabilityTier::Sm6 ? 1.0 : 0.0;
            break;
        default:
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        Write(value.type, values, out.Lane(lane));
    }

    return Result<void>::Success();
}

Result<void> FillCloud(const BakeCloudPlace& place, BakeContextField field,
                       const material::IrValue& value, Span<const BakeMaterialSlot> arguments,
                       const BakeMaterialBatch& batch, BakeMaterialSlot out) noexcept {
    using namespace bake_material_context_eval;
    if (field == BakeContextField::CloudTangentNormal) {
        // normalize(mul(v, M))이고 M은 단위 행렬이다.
        return MapVector(value, arguments, batch, out, [](const Vec3d& input) noexcept {
            return input.NormalizedOr(Vec3d::Zero());
        });
    }

    if (field == BakeContextField::CloudPeriodicOrigin) {
        // frac(−관측 위치 / s) × s다(MaterialPassSupply.rsh MaterialPassPeriodicWorldOriginOf).
        const auto wrap = [](double offset, double scale) noexcept {
            const double ratio = offset / scale;
            return (ratio - platform::PlatformMath::Floor(ratio)) * scale;
        };

        const Vec3d camera = place.cameraCm;
        return MapVector(value, arguments, batch, out, [&](const Vec3d& scale) noexcept {
            return Vec3d(wrap(-camera.x, scale.x), wrap(-camera.y, scale.y),
                         wrap(-camera.z, scale.z));
        });
    }

    const uint32 lanes = LaneCount(batch, out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        const render::VolumetricCloudMediumPoint& point = place.points[lane];
        const Vec3d translated = point.worldCm - place.cameraCm;
        double values[MaxElements] = {};
        const auto put = [&values](const Vec3d& vector) noexcept {
            values[0] = vector.x;
            values[1] = vector.y;
            values[2] = vector.z;
        };

        switch (field) {
        case BakeContextField::CloudWorldPosition:
            put(point.worldCm);
            break;
        case BakeContextField::CloudTranslatedPosition:
            put(translated);
            break;
        case BakeContextField::CloudCameraVector:
            put((-translated).NormalizedOr(Vec3d::Zero()));
            break;
        case BakeContextField::CloudReflectionVector:
            put(translated.NormalizedOr(Vec3d::Zero()));
            break;
        case BakeContextField::CloudAltitude:
            values[0] = point.altitudeCm;
            break;
        case BakeContextField::CloudAltitudeInLayer:
            values[0] = point.altitudeInLayerCm;
            break;
        case BakeContextField::CloudNormAltitude:
            values[0] = point.normAltitude;
            break;
        case BakeContextField::CloudShadowDistance:
            values[0] = point.shadowDistanceCm;
            break;
        case BakeContextField::CloudConservativeDensity: {
            const Vec4 density = place.conservativeDensity.IsEmpty()
                                     ? Vec4(1.0f, 1.0f, 1.0f, 1.0f)
                                     : place.conservativeDensity[lane];
            values[0] = density.x;
            values[1] = density.y;
            values[2] = density.z;
            values[3] = density.w;
            break;
        }
        case BakeContextField::CloudSkippingRadius:
            values[0] = point.skippingRadiusCm;
            break;
        case BakeContextField::CloudCameraPosition:
            put(place.cameraCm);
            break;
        case BakeContextField::CloudPreViewTranslation:
            put(-place.cameraCm);
            break;
        default:
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        Write(value.type, values, out.Lane(lane));
    }

    return Result<void>::Success();
}

Result<void> FillCollection(const BakeMaterialValues& values, const material::IrValue& value,
                            BakeMaterialSlot out) noexcept {
    if (out.width != EvalWidth(value.type)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    const Guid asset{value.immediate[0], value.immediate[1]};
    const uint64 index = value.immediate[2];
    for (const BakeMaterialCollection& collection : values.collections) {
        if (!(collection.asset == asset)) {
            continue;
        }

        if (index >= collection.vectorCount) {
            break;
        }

        const Vec4& vector =
            values.collectionVectors[collection.firstVector + static_cast<usize>(index)];
        const float components[] = {vector.x, vector.y, vector.z, vector.w};
        uint32* words = out.Lane(0);
        for (uint32 component = 0; component < value.type.components; ++component) {
            words[component] = EvalBits(components[component]);
        }

        return Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks::bake_material
