#include <Base/Compiler.h>

#include <Plume/PlumeMeshRendererProperties.h>

#include "PlumeLog.h"
#include "PlumeRendererAttributeNames.h"

#include <Core/Math/MathUtility.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>
#include <Plume/PlumeRendererBoundsInput.h>
#include <Plume/PlumeRendererBoundsNames.h>

namespace rocks {

namespace {

// UE 기본 binding 이름(이름공간 없음 — 암시 Particles)과 타입 등록표 이름이다(UE InitBindings·
// NiagaraModule 속성 정의).
constexpr StringView MeshTypePosition = "position";
constexpr StringView MeshTypeColor = "color";
constexpr StringView MeshTypeVec3 = "vec3";
constexpr StringView MeshTypeVec4 = "vec4";
constexpr StringView MeshTypeQuat = "quat";
constexpr StringView MeshTypeFloat = "float";
constexpr StringView MeshTypeInt = "int";
constexpr StringView MeshPositionRoot = "Position";
constexpr StringView MeshColorRoot = "Color";
constexpr StringView MeshVelocityRoot = "Velocity";
constexpr StringView MeshOrientationRoot = "MeshOrientation";
constexpr StringView MeshScaleRoot = "Scale";
constexpr StringView MeshSubImageIndexRoot = "SubImageIndex";
constexpr StringView MeshDynamicMaterialParameterRoot = "DynamicMaterialParameter";
constexpr StringView MeshDynamicMaterialParameter1Root = "DynamicMaterialParameter1";
constexpr StringView MeshDynamicMaterialParameter2Root = "DynamicMaterialParameter2";
constexpr StringView MeshDynamicMaterialParameter3Root = "DynamicMaterialParameter3";
constexpr StringView MeshMaterialRandomRoot = "MaterialRandom";
constexpr StringView MeshAgeRoot = "Age";
constexpr StringView MeshNormalizedAgeRoot = "NormalizedAge";
constexpr StringView MeshCameraOffsetRoot = "CameraOffset";
constexpr StringView MeshVisibilityTagRoot = "VisibilityTag";
constexpr StringView MeshIndexRoot = "MeshIndex";
#if ROCKS_WITH_EDITOR_DATA
// 메시 flipbook 접미 형식 기본값이다(UE FlipbookSuffixFormat).
constexpr StringView MeshFlipbookSuffixFormat = "_{frame_number}";
#endif

// 메시 경계를 모으는 중간 상자다(UE FBox LocalBounds — Init 상태는 valid 거짓).
struct MeshBoundsBox {
    Vec3d min = Vec3d::Zero();
    Vec3d max = Vec3d::Zero();
    bool valid = false;

    void Add(const Vec3d& low, const Vec3d& high) noexcept {
        if (!valid) {
            min = low;
            max = high;
            valid = true;
            return;
        }

        min = Vec3d(math::Min(min.x, low.x), math::Min(min.y, low.y), math::Min(min.z, low.z));
        max = Vec3d(math::Max(max.x, high.x), math::Max(max.y, high.y), math::Max(max.z, high.z));
    }
};

// 성분마다 큰 쪽이다(UE ComponentMax).
Vec3d MeshComponentMax(const Vec3d& left, const Vec3d& right) noexcept {
    return Vec3d(math::Max(left.x, right.x), math::Max(left.y, right.y),
                 math::Max(left.z, right.z));
}

// 성분 절댓값이다(UE GetAbs).
Vec3d MeshAbs(const Vec3d& value) noexcept {
    return Vec3d(math::Abs(value.x), math::Abs(value.y), math::Abs(value.z));
}

// 상자 한 축에 배율을 곱하고 음수면 min·max를 바꾼다(PUD221 — UE는 뒤집힌 상자를 그대로 합친다).
void MeshScaleAxis(double& low, double& high, double scale) noexcept {
    const double a = low * scale;
    const double b = high * scale;
    low = math::Min(a, b);
    high = math::Max(a, b);
}

// 찾지 못한 메시를 경고한다. warned가 있으면 메시마다 한 번이다(PUD220).
Result<void> MeshWarnMissing(const PlumeRendererBoundsInput& input,
                             const ObjectRef<StaticMesh>& mesh,
                             PlumeMeshBoundsStatus status) noexcept {
    const ObjectHandle handle = mesh.Handle();
    if (input.warnedMeshes != nullptr) {
        for (const ObjectHandle warned : *input.warnedMeshes) {
            if (warned == handle) {
                return Result<void>::Success();
            }
        }

        if (auto pushed = input.warnedMeshes->TryPushBack(handle); !pushed) {
            return pushed;
        }
    }

    if (status == PlumeMeshBoundsStatus::NoRenderData) {
        Log::Warning(LogPlume,
                     "Plume mesh renderer {Renderer} mesh {Slot}:{Generation} has no render data; "
                     "the mesh is left out of the emitter bounds",
                     input.label, handle.slot, handle.generation);
    } else {
        Log::Warning(LogPlume,
                     "Plume mesh renderer {Renderer} mesh {Slot}:{Generation} was not found; the "
                     "mesh is left out of the emitter bounds",
                     input.label, handle.slot, handle.generation);
    }

    return Result<void>::Success();
}

} // namespace

PlumeMeshRendererMesh::PlumeMeshRendererMesh(Allocator& allocator) noexcept
    : meshParameterBinding(allocator)
#if ROCKS_WITH_EDITOR_DATA
      ,
      lodLevelBinding(allocator, MeshTypeInt), lodBiasBinding(allocator, MeshTypeInt)
#endif
{
}

PlumeMeshRendererProperties::PlumeMeshRendererProperties(Allocator& allocator) noexcept
    : PlumeRendererProperties(allocator), meshes(allocator), meshesBinding(allocator),
      overrideMaterials(allocator), materialParameters(allocator), staticSwitchMaterials(allocator),
      positionBinding(allocator, MeshPositionRoot, MeshTypePosition),
      colorBinding(allocator, MeshColorRoot, MeshTypeColor),
      velocityBinding(allocator, MeshVelocityRoot, MeshTypeVec3),
      meshOrientationBinding(allocator, MeshOrientationRoot, MeshTypeQuat),
      scaleBinding(allocator, MeshScaleRoot, MeshTypeVec3),
      subImageIndexBinding(allocator, MeshSubImageIndexRoot, MeshTypeFloat),
      dynamicMaterialBinding(allocator, MeshDynamicMaterialParameterRoot, MeshTypeVec4),
      dynamicMaterial1Binding(allocator, MeshDynamicMaterialParameter1Root, MeshTypeVec4),
      dynamicMaterial2Binding(allocator, MeshDynamicMaterialParameter2Root, MeshTypeVec4),
      dynamicMaterial3Binding(allocator, MeshDynamicMaterialParameter3Root, MeshTypeVec4),
      materialRandomBinding(allocator, MeshMaterialRandomRoot, MeshTypeFloat),
      customSortingBinding(allocator, MeshAgeRoot, MeshTypeFloat),
      normalizedAgeBinding(allocator, MeshNormalizedAgeRoot, MeshTypeFloat),
      cameraOffsetBinding(allocator, MeshCameraOffsetRoot, MeshTypeFloat),
      rendererVisibilityTagBinding(allocator, MeshVisibilityTagRoot, MeshTypeInt),
      meshIndexBinding(allocator, MeshIndexRoot, MeshTypeInt)
#if ROCKS_WITH_EDITOR_DATA
      ,
      flipbookSuffixFormat(allocator)
#endif
{
#if ROCKS_WITH_EDITOR_DATA
    if (!flipbookSuffixFormat.TryAssign(MeshFlipbookSuffixFormat)) {
        platform::Fatal("PlumeMeshRendererProperties flipbook suffix could not be allocated");
    }
#endif
}

Result<void>
PlumeMeshRendererProperties::InitNewRendererDefaults(ObjectRegistry& registry,
                                                     const ObjectAccessContext& access) noexcept {
    if (!meshes.IsEmpty()) {
        return Result<void>::Success();
    }

    auto added = registry.AddElement(access, Handle(), meshes);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    return Result<void>::Success();
}

PlumeRendererSourceMode PlumeMeshRendererProperties::SourceMode() const noexcept {
    return sourceMode;
}

const PlumeMeshRendererProperties* PlumeMeshRendererProperties::AsMesh() const noexcept {
    return this;
}

Result<bool>
PlumeMeshRendererProperties::MakeBoundsCalculator(const PlumeRendererBoundsInput& input,
                                                  PlumeBoundsCalculator& out,
                                                  PlumeRendererBoundsNames& names) const noexcept {
    (void)names;
    if (sourceMode == PlumeRendererSourceMode::Emitter) {
        return Result<bool>::Success(false);
    }

    MeshBoundsBox local;
    Vec3d maxLocalOffset = Vec3d::Zero();
    Vec3d maxWorldOffset = Vec3d::Zero();
    for (usize index = 0; index < meshes.Size(); ++index) {
        const PlumeMeshRendererMesh& entry = meshes[index];
        // 메시 binding만 있는 원소는 객체가 실행 중에 정해져 경계에 넣지 않는다(UE와 같다).
        if (entry.mesh.Handle().IsNull()) {
            continue;
        }

        if (input.meshBounds == nullptr) {
            Log::Error(LogPlume,
                       "Plume mesh renderer {Renderer} has meshes but no mesh bounds lookup",
                       input.label);
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        const PlumeMeshBoundsResult found = input.meshBounds->Find(entry.mesh);
        if (found.status == PlumeMeshBoundsStatus::Failed) {
            Log::Error(LogPlume,
                       "Plume mesh renderer {Renderer} mesh bounds lookup failed ({Error})",
                       input.label, ErrorCodeName(found.error));
            return Result<bool>::Failure(found.error);
        }

        if (found.status != PlumeMeshBoundsStatus::Found) {
            if (auto warned = MeshWarnMissing(input, entry.mesh, found.status); !warned) {
                return Result<bool>::Failure(warned.Error());
            }

            continue;
        }

        Vec3d low = found.box.min;
        Vec3d high = found.box.max;
        MeshScaleAxis(low.x, high.x, entry.scale.x);
        MeshScaleAxis(low.y, high.y, entry.scale.y);
        MeshScaleAxis(low.z, high.z, entry.scale.z);
        switch (entry.pivotOffsetSpace) {
        case PlumeMeshPivotOffsetSpace::Mesh:
            low = low + entry.pivotOffset;
            high = high + entry.pivotOffset;
            break;
        case PlumeMeshPivotOffsetSpace::World:
            maxWorldOffset = MeshComponentMax(maxWorldOffset, MeshAbs(entry.pivotOffset));
            break;
        case PlumeMeshPivotOffsetSpace::Local:
            maxLocalOffset = MeshComponentMax(maxLocalOffset, MeshAbs(entry.pivotOffset));
            break;
        case PlumeMeshPivotOffsetSpace::Simulation: {
            Vec3d& offset = input.localSpace ? maxLocalOffset : maxWorldOffset;
            offset = MeshComponentMax(offset, MeshAbs(entry.pivotOffset));
            break;
        }
        }

        local.Add(low, high);
    }

    // UE TODO 그대로: 메시를 실행 중에 알 수 있는 배열 binding이면 단위 상자다.
    if (!local.valid && !meshesBinding.name.IsEmpty()) {
        local.Add(Vec3d::One(), Vec3d::One());
    }

    if (!local.valid) {
        return Result<bool>::Success(false);
    }

    out = PlumeBoundsCalculator();
    out.kind = PlumeBoundsCalculatorKind::Mesh;
    out.meshExtents = MeshComponentMax(MeshAbs(local.max), MeshAbs(local.min));
    out.maxLocalMeshOffset = maxLocalOffset;
    out.maxWorldMeshOffset = maxWorldOffset;
    return Result<bool>::Success(true);
}

const PlumeAttributeBinding*
PlumeMeshRendererProperties::PreviousSource(usize index) const noexcept {
    const PlumeAttributeBinding* sources[PreviousBindingCount] = {
        &positionBinding, &scaleBinding, &meshOrientationBinding, &cameraOffsetBinding,
        &velocityBinding};
    return index < PreviousBindingCount ? sources[index] : nullptr;
}

Result<void>
PlumeMeshRendererProperties::CollectBoundAttributes(const PlumeRendererBindingContext& context,
                                                    Array<String>& out) const noexcept {
    if (auto base = PlumeRendererProperties::CollectBoundAttributes(context, out); !base) {
        return base;
    }

    const StringView emitter = context.sourceEmitterName;
    const PlumeAttributeBinding* bindings[] = {&positionBinding,
                                               &colorBinding,
                                               &velocityBinding,
                                               &meshOrientationBinding,
                                               &scaleBinding,
                                               &subImageIndexBinding,
                                               &dynamicMaterialBinding,
                                               &dynamicMaterial1Binding,
                                               &dynamicMaterial2Binding,
                                               &dynamicMaterial3Binding,
                                               &materialRandomBinding,
                                               &customSortingBinding,
                                               &normalizedAgeBinding,
                                               &cameraOffsetBinding,
                                               &rendererVisibilityTagBinding,
                                               &meshIndexBinding};
    for (const PlumeAttributeBinding* binding : bindings) {
        if (auto added = PlumeAddBoundAttribute(*binding, sourceMode, emitter, out); !added) {
            return added;
        }
    }

    if (NeedsPreciseMotionVectors(context)) {
        for (usize index = 0; index < PreviousBindingCount; ++index) {
            if (auto added =
                    PlumeAddPreviousAttribute(*PreviousSource(index), sourceMode, emitter, out);
                !added) {
                return added;
            }
        }
    }

    // 메시·메시 배열 binding과 덮어쓰기 머티리얼 User binding은 입자 이름이 아니어서 모으지 않는다
    // (10.14.3절 — 다듬기 씨앗에 영향이 없다).
    return PlumeAddMaterialAttributeNames(materialParameters, emitter, out);
}

Result<void>
PlumeMeshRendererProperties::CollectPreviousAttributes(const PlumeRendererBindingContext& context,
                                                       Array<String>& out) const noexcept {
    if (!NeedsPreciseMotionVectors(context)) {
        return Result<void>::Success();
    }

    for (usize index = 0; index < PreviousBindingCount; ++index) {
        if (auto added = PlumeAddPreviousAttribute(*PreviousSource(index), sourceMode,
                                                   context.sourceEmitterName, out);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
