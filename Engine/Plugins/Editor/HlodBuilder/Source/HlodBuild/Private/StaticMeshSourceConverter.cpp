#include <HlodBuild/StaticMeshSourceConverter.h>

#include "HlodResetFields.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogCategory.h>
#include <Core/Math/Transform.h>
#include <Object/ObjectRegistry.h>
#include <World/World.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks {

namespace {

constexpr LogCategory LogHlodBuild{"HlodBuild"};

// 인스턴스 하나를 더한다. 0 scale이나 비유한 값처럼 그려지지 않는 것은 뺀다. custom은 그 인스턴스의
// 값이다.
Result<void> AddInstance(const Mat4d& world, Span<const float> custom, HlodSource& out) noexcept {
    const auto transform = Transform::TryFromMatrix(world);
    if (!transform && transform.Error() != ErrorCode::Unsupported) {
        return Result<void>::Success();
    }

    // shear가 있으면 Transform으로 나타낼 수 없어 다른 것과 묶지 못한다.
    out.canInstance = out.canInstance && transform.IsOk();
    if (auto added = out.instances.TryPushBack(world); !added) {
        return added;
    }

    return out.customData.TryAppend(custom);
}

Result<void> AddInstances(const InstancedStaticMeshComponent& component, HlodSource& out) noexcept {
    const Mat4d placed = component.WorldMatrix();
    const Span<const float> custom = component.PerInstanceSmCustomData().View();
    const usize floats = static_cast<usize>(component.NumCustomDataFloats());
    out.customFloats = component.NumCustomDataFloats();
    usize index = 0;
    for (const InstancedStaticMeshInstanceData& data : component.PerInstanceSmData()) {
        const Span<const float> own = custom.Slice(index * floats, floats);
        if (auto added = AddInstance(data.transform.ToMatrix() * placed, own, out); !added) {
            return added;
        }

        ++index;
    }

    return Result<void>::Success();
}

// 슬롯마다 override, 메시 슬롯 순으로 고른다.
Result<void> ChooseMaterials(const StaticMeshComponent& component, Span<const AssetId> slots,
                             Array<AssetId>& out) noexcept {
    for (usize slot = 0; slot < slots.Size(); ++slot) {
        const SoftObjectRef<MaterialBase>* chosen =
            component.OverrideMaterial(static_cast<int32>(slot));
        const AssetId material =
            chosen != nullptr && !chosen->IsNull() ? chosen->asset : slots[slot];
        if (auto added = out.TryPushBack(material); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> StaticMeshSourceConverter::Begin(const HlodSourceContext& context) noexcept {
    auto made = UniquePtr<Session>::TryMake(context.allocator, context.allocator, context.packages);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const bool bends = type_ == GeneratedType<SplineMeshComponent>::Id();
    Array<StringView> reset(context.allocator);
    if (auto added = reset.TryAppend(hlod_build::HlodResetFields()); !added) {
        return added;
    }

    if (auto added = reset.TryAppend(bends ? hlod_build::HlodSplineResetFields()
                                           : hlod_build::HlodInstanceResetFields());
        !added) {
        return added;
    }

    mesh_batch::ComponentRecordOptions options;
    options.target = bends ? type_ : GeneratedType<InstancedStaticMeshComponent>::Id();
    options.acceptsDerived = true;
    options.resetFields = reset.View();
    options.dropsReferences = true;
    if (auto opened = made.Value()->recorder.Open(context.world, options); !opened) {
        return opened;
    }

    session_ = Move(made.Value());
    return Result<void>::Success();
}

void StaticMeshSourceConverter::End() noexcept {
    session_.Reset();
}

Result<bool> StaticMeshSourceConverter::Convert(const HlodSourceContext& context,
                                                ObjectHandle component, HlodSource& out) noexcept {
    World& world = context.world;
    auto type = world.Objects().AcquireType(world.Access(), component);
    if (!type) {
        return Result<bool>::Failure(type.Error());
    }

    out.instanced = type.Value().IsNativeA(NativeTypeKey<InstancedStaticMeshComponent>());
    out.canInstance = type_ != GeneratedType<SplineMeshComponent>::Id();
    auto read = world.With<StaticMeshComponent>(
        component, [&](StaticMeshComponent& value) noexcept -> Result<void> {
            out.mesh = value.GetStaticMesh().asset;
            out.drawnInMainPass = value.RendersInMainPass() &&
                                  !value.IsVisibleInSceneCaptureOnly() && !value.IsOnlyOwnerSee() &&
                                  !value.IsHoldout();
            return out.mesh.IsNull() || out.instanced
                       ? Result<void>::Success()
                       : AddInstance(value.WorldMatrix(), Span<const float>{}, out);
        });
    if (!read) {
        return Result<bool>::Failure(read.Error());
    }

    if (out.mesh.IsNull()) {
        return Result<bool>::Success(false);
    }

    if (out.instanced) {
        auto added = world.With<InstancedStaticMeshComponent>(
            component, [&](InstancedStaticMeshComponent& value) noexcept {
                out.randomSeed = value.EffectiveRandomSeed();
                return AddInstances(value, out);
            });
        if (!added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    if (out.instances.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    // 메시를 여는 동안에는 Component를 빌리지 않는다.
    if (auto opened = session_->meshes.Read(out.mesh); !opened) {
        Log::Error(LogHlodBuild,
                   "Mesh {Mesh} of component {Component} could not be read for HLOD: {Error}",
                   out.mesh.value, out.component.View(), ErrorCodeName(opened.Error()));
        return Result<bool>::Failure(opened.Error());
    }

    read = world.With<StaticMeshComponent>(
        component, [&](StaticMeshComponent& value) noexcept -> Result<void> {
            ComponentBounds bounds;
            if (!value.TryWorldBoundsFromAssets(session_->meshes, bounds)) {
                bounds = value.Bounds();
            }

            out.bounds =
                Box<double>(bounds.origin - bounds.boxExtent, bounds.origin + bounds.boxExtent);
            return ChooseMaterials(value, session_->meshes.SlotMaterials(out.mesh), out.materials);
        });
    if (!read) {
        return Result<bool>::Failure(read.Error());
    }

    mesh_batch::ComponentRecord record(context.allocator);
    if (auto encoded = session_->recorder.Encode(component, {}, record); !encoded) {
        return Result<bool>::Failure(encoded.Error());
    }

    out.settings = Move(record.bytes);
    out.standsAlone = record.standsAlone;
    return Result<bool>::Success(true);
}

} // namespace rocks
