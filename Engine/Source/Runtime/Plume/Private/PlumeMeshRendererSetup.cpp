#include <Plume/PlumeMeshRendererSetup.h>

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
#include <Platform/Fatal.h>
#include <Plume/PlumeMeshEntry.h>
#include <Plume/PlumeMeshLayout.h>
#include <Plume/PlumeMeshRendererProperties.h>
#include <Plume/PlumeParameterBindings.h>
#include <Plume/PlumeResolvedParameterBinding.h>
#include <Plume/PlumeTypeId.h>
#include <Plume/PlumeUserNamespace.h>

#include "PlumeLog.h"

namespace rocks {

namespace {

// 길이가 이 값 이하인 고정 축 대신 쓰는 축이다(UE NRM:136–139 — FVector3f Normalize(SMALL_NUMBER)는
// 제곱 길이 1e-8 이하를 0으로 본다).
constexpr Vec3 MeshDefaultLockedAxis = Vec3(0.0f, 0.0f, 1.0f);
constexpr float MeshLockedAxisMinLength = 1.0e-4f;

// 메시 원소 하나를 복사한다(UE 생성자 NRM:96–139). 메시 binding은 "User." 이름만 받는다.
// 오류: PlumeResolveParameterBinding 오류, OutOfMemory.
Result<void> MeshCopyEntry(const PlumeMeshRendererMesh& source, usize element, uint32 rendererIndex,
                           StringView emitterName, StringView label,
                           PlumeMeshEntrySettings& out) noexcept {
    out.mesh = source.mesh.Handle();
    PlumeResolvedParameterBinding resolved(out.meshUser.GetAllocator());
    if (auto made =
            PlumeResolveParameterBinding(source.meshParameterBinding, emitterName, resolved);
        !made) {
        return made;
    }

    if (resolved.bound) {
        if (resolved.name.View().StartsWith(PlumeUserPrefix, StringComparison::IgnoreAsciiCase)) {
            if (auto assigned = out.meshUser.TryAssign(resolved.name.View()); !assigned) {
                return assigned;
            }
        } else {
            Log::Warning(LogPlume,
                         "Plume mesh renderer {Index} of {Label} mesh {Mesh} parameter binding "
                         "{Name} is not a User parameter; it is ignored",
                         rendererIndex, label, element, resolved.name.View());
        }
    }

    out.scale = Vec3(source.scale);
    out.rotation = Quat(source.rotation.ToQuaternion());
    out.pivotOffset = Vec3(source.pivotOffset);
    out.pivotOffsetSpace = source.pivotOffsetSpace;
    out.lodMode = source.lodMode;
    out.lodLevel = source.lodLevel;
    out.lodBias = source.lodBias;
    out.lodDistanceFactor = source.lodDistanceFactor;
    out.useLodRange = source.useLodRange;
    out.lodRange = source.lodRange;
    return Result<void>::Success();
}

// 메시 원소·덮어쓰기 목록을 복사한다. 덮어쓰기 User 이름은 names로 읽는다(None이면 빈 이름).
// 오류는 MeshCopyEntry와 같고, names.Acquire 오류를 더한다.
Result<void> MeshCopyLists(const PlumeMeshRendererProperties& renderer, uint32 rendererIndex,
                           StringView emitterName, StringView label, NamePool& names,
                           PlumeMeshRendererSettings& out) noexcept {
    if (auto reserved = out.meshes.TryReserve(renderer.meshes.Size()); !reserved) {
        return reserved;
    }

    for (usize element = 0; element < renderer.meshes.Size(); ++element) {
        auto added = out.meshes.TryEmplaceBack(out.meshes.GetAllocator());
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        if (auto copied = MeshCopyEntry(renderer.meshes[element], element, rendererIndex,
                                        emitterName, label, *added.Value());
            !copied) {
            return copied;
        }
    }

    if (auto reserved = out.overrides.TryReserve(renderer.overrideMaterials.Size()); !reserved) {
        return reserved;
    }

    for (usize element = 0; element < renderer.overrideMaterials.Size(); ++element) {
        const PlumeMeshMaterialOverride& source = renderer.overrideMaterials[element];
        auto added = out.overrides.TryEmplaceBack(out.overrides.GetAllocator());
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        added.Value()->material = source.explicitMaterial.Handle();
        const Name user = source.userParamBinding.name;
        if (user.IsNone()) {
            continue;
        }

        auto lease = names.Acquire(user);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        if (auto assigned = added.Value()->materialUser.TryAssign(lease.Value().View());
            !assigned) {
            return assigned;
        }
    }

    if (auto reserved = out.staticSwitchMaterials.TryReserve(renderer.staticSwitchMaterials.Size());
        !reserved) {
        return reserved;
    }

    for (usize element = 0; element < renderer.staticSwitchMaterials.Size(); ++element) {
        const PlumeMeshStaticSwitchMaterial& source = renderer.staticSwitchMaterials[element];
        (void)out.staticSwitchMaterials.TryPushBack(
            PlumeMeshMaterialSwap{source.original.Handle(), source.replacement.Handle()});
    }

    return Result<void>::Success();
}

// layout 매개변수 목록에서 slot의 값이다(없으면 nullptr).
const PlumeRendererParameterValue* MeshParameterAt(const PlumeMeshLayout& layout,
                                                   Span<const PlumeRendererParameterValue> values,
                                                   uint32 slot) noexcept {
    const Span<const PlumeRendererParameterBinding> bindings = layout.ParameterBindings();
    for (usize index = 0; index < bindings.Size(); ++index) {
        if (bindings[index].slot == slot) {
            return &values[index];
        }
    }

    return nullptr;
}

} // namespace

Result<void> PlumeMakeMeshRendererSettings(const PlumeMeshRendererProperties& renderer,
                                           uint32 rendererIndex, StringView emitterName,
                                           StringView label, NamePool& names,
                                           PlumeMeshRendererSettings& out) noexcept {
    out.meshes.Clear();
    out.overrides.Clear();
    out.staticSwitchMaterials.Clear();
    if (auto copied = MeshCopyLists(renderer, rendererIndex, emitterName, label, names, out);
        !copied) {
        out.meshes.Clear();
        out.overrides.Clear();
        out.staticSwitchMaterials.Clear();
        return copied;
    }

    if (!renderer.meshesBinding.name.IsEmpty()) {
        Log::Warning(LogPlume,
                     "Plume mesh renderer {Index} of {Label} mesh array port binding {Name} is not "
                     "supported until PU15; it is ignored",
                     rendererIndex, label, renderer.meshesBinding.name.View());
    }

    auto axis = Vec3(renderer.lockedAxis).TryNormalize(MeshLockedAxisMinLength);
    if (!axis) {
        Log::Warning(LogPlume,
                     "Plume mesh renderer {Index} of {Label} has a zero locked axis; (0, 0, 1) is "
                     "used",
                     rendererIndex, label);
    }

    out.lockedAxis = axis ? axis.Value() : MeshDefaultLockedAxis;
    out.enableMaterialOverrides = renderer.enableMaterialOverrides;
    out.rendererVisibility = renderer.rendererVisibility;
    out.sourceMode = renderer.sourceMode;
    out.facingMode = renderer.facingMode;
    out.lockedAxisEnable = renderer.lockedAxisEnable;
    out.lockedAxisSpace = renderer.lockedAxisSpace;
    out.sortMode = renderer.sortMode;
    out.sortOnlyWhenTranslucent = renderer.sortOnlyWhenTranslucent;
    out.sortPrecision = renderer.sortPrecision;
    out.gpuTranslucentLatency = renderer.gpuTranslucentLatency;
    out.subImageSize = Vec2(renderer.subImageSize);
    out.subImageBlend = renderer.subImageBlend;
    out.enableFrustumCulling = renderer.enableFrustumCulling;
    out.enableCameraDistanceCulling = renderer.enableCameraDistanceCulling;
    out.minCameraDistance = renderer.minCameraDistance;
    out.maxCameraDistance = renderer.maxCameraDistance;
    out.castShadows = renderer.castShadows;
#if ROCKS_WITH_EDITOR_DATA
    out.includeInHitProxy = renderer.includeInHitProxy;
#else
    out.includeInHitProxy = true;
#endif
    out.motionVectorSetting = renderer.motionVectorSetting;
    out.meshBoundsScale = Vec3(renderer.meshBoundsScale);
    return Result<void>::Success();
}

bool PlumeMeshRendererHasMesh(const PlumeMeshRendererSettings& settings) noexcept {
    for (const PlumeMeshEntrySettings& entry : settings.meshes) {
        if (!entry.mesh.IsNull() || !entry.meshUser.IsEmpty()) {
            return true;
        }
    }

    return false;
}

Result<void> PlumeMeshUserObjectBindings(const PlumeMeshRendererSettings& settings,
                                         Array<PlumeUserObjectBinding>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(settings.meshes.Size() + settings.overrides.Size());
        !reserved) {
        return reserved;
    }

    for (const PlumeMeshEntrySettings& entry : settings.meshes) {
        (void)out.TryPushBack(
            PlumeUserObjectBinding{entry.meshUser.View(), PlumeTypes::StaticMesh});
    }

    for (const PlumeMeshOverrideSettings& entry : settings.overrides) {
        (void)out.TryPushBack(
            PlumeUserObjectBinding{entry.materialUser.View(), PlumeTypes::Material});
    }

    return Result<void>::Success();
}

usize PlumeMeshUserObjectIndex(const PlumeMeshRendererSettings& settings,
                               PlumeMeshUserObjectKind kind, usize index) noexcept {
    return kind == PlumeMeshUserObjectKind::Mesh ? index : settings.meshes.Size() + index;
}

PlumeMeshEmitterFilterResult
PlumeMeshEmitterFilter(const PlumeMeshRendererSettings& settings, const PlumeMeshLayout& layout,
                       Span<const PlumeRendererParameterValue> parameters) noexcept {
    if (parameters.Size() != layout.ParameterBindings().Size()) {
        platform::Fatal("Plume mesh emitter filter values differ from the layout parameter count");
    }

    PlumeMeshEmitterFilterResult result;
    const PlumeRendererParameterValue* tag =
        MeshParameterAt(layout, parameters, PlumeMeshLayout::VisibilityTagParameterSlot);
    if (tag != nullptr && tag->state != PlumeRendererParameterState::Default) {
        // UE는 uint32 != int32 비교라 부호 없는 변환이다(NRM:387–391).
        const int32 value = tag->state == PlumeRendererParameterState::Zero ? 0 : tag->integer;
        result.visible = static_cast<uint32>(value) == settings.rendererVisibility;
    }

    const PlumeRendererParameterValue* index =
        MeshParameterAt(layout, parameters, PlumeMeshLayout::MeshIndexParameterSlot);
    if (index != nullptr && index->state != PlumeRendererParameterState::Default) {
        result.meshIndex = index->state == PlumeRendererParameterState::Zero ? 0 : index->integer;
    }

    return result;
}

PlumeMeshPivotOffsetResult PlumeMeshPivotOffset(const PlumeMeshEntry& entry, bool localSpace,
                                                const Transform& localToWorld) noexcept {
    PlumeMeshPivotOffsetResult result;
    result.offset = entry.pivotOffset;
    switch (entry.pivotOffsetSpace) {
    case PlumeMeshPivotOffsetSpace::Mesh:
        result.meshSpace = true;
        return result;
    case PlumeMeshPivotOffsetSpace::Local:
        break;
    case PlumeMeshPivotOffsetSpace::Simulation:
        if (localSpace) {
            break;
        }

        result.meshSpace = false;
        return result;
    case PlumeMeshPivotOffsetSpace::World:
        result.meshSpace = false;
        return result;
    default:
        platform::Fatal("Plume mesh pivot offset space has an unknown value");
    }

    result.meshSpace = false;
    result.offset = Vec3(localToWorld.TransformVector(Vec3d(entry.pivotOffset)));
    return result;
}

} // namespace rocks
