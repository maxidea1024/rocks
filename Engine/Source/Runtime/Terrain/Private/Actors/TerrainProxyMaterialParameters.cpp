// 지형 proxy의 실행 중 머티리얼 값(Docs/Design/Terrain 14.7.4절 — UE
// ALandscapeProxy::SetLandscapeMaterial…ParameterValue,
// L/Private/LandscapeBlueprintSupport.cpp:47–97).
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainWorldSubsystem.h>

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <World/World.h>

namespace rocks {

namespace {

bool HasSameMaterialParameterValue(const TerrainMaterialParameterValue& left,
                                   const TerrainMaterialParameterValue& right) noexcept {
    return left.kind == right.kind && left.scalar == right.scalar &&
           left.vector.r == right.vector.r && left.vector.g == right.vector.g &&
           left.vector.b == right.vector.b && left.vector.a == right.vector.a &&
           left.texture == right.texture;
}

} // namespace

Result<void> TerrainProxy::SetTerrainMaterialScalarParameterValue(Name parameter,
                                                                  float value) noexcept {
    return SetMaterialParameter(TerrainMaterialParameterValue::Scalar(parameter, value));
}

Result<void>
TerrainProxy::SetTerrainMaterialVectorParameterValue(Name parameter,
                                                     const LinearColor& value) noexcept {
    return SetMaterialParameter(TerrainMaterialParameterValue::Vector(parameter, value));
}

Result<void> TerrainProxy::SetTerrainMaterialTextureParameterValue(Name parameter,
                                                                   AssetId texture) noexcept {
    return SetMaterialParameter(TerrainMaterialParameterValue::Texture(parameter, texture));
}

Result<void>
TerrainProxy::SetMaterialParameter(const TerrainMaterialParameterValue& value) noexcept {
    if (!useDynamicMaterialInstance) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (!value.parameter.IsValid() || value.parameter.IsNone()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 값을 받기 전에 실패할 수 있는 것을 모두 한다.
    Array<ObjectHandle> components(TerrainAllocator());
    if (auto collected = TerrainComponents(components); !collected) {
        return collected;
    }

    TerrainMaterialParameterValue* stored = nullptr;
    for (TerrainMaterialParameterValue& existing : materialParameters_) {
        if (existing.parameter == value.parameter) {
            stored = &existing;
            break;
        }
    }

    // 이름의 종류가 바뀌면 그리고 있는 instance에는 넣지 않는다. 머티리얼이 새 종류를 받지 않으면
    // 앞 값이 그대로 남기 때문이다.
    const bool sameKind = stored == nullptr || stored->kind == value.kind;
    const bool sameValue = stored != nullptr && HasSameMaterialParameterValue(*stored, value);
    const uint64 previous = materialParameterRevision_;
    if (stored == nullptr) {
        if (auto added = materialParameters_.TryPushBack(value); !added) {
            return added;
        }
    } else {
        *stored = value;
    }

    if (!sameValue) {
        ++materialParameterRevision_;
    }

    World& world = GetWorld();
    for (const ObjectHandle component : components) {
        (void)world.With<TerrainComponent>(component, [&](TerrainComponent& target) noexcept {
            if (sameKind && !sameValue) {
                target.ApplyMaterialParameter(value, previous, materialParameterRevision_);
            } else {
                target.SyncMaterialParameters(materialParameterRevision_);
            }
        });
    }

    if (auto* subsystem = sameValue ? nullptr : world.GetSubsystem<TerrainWorldSubsystem>()) {
        subsystem->ProxyMaterialParameterChanged(Handle(), value, sameKind, previous,
                                                 materialParameterRevision_);
    }

    return Result<void>::Success();
}

Result<void> TerrainProxy::ClearTerrainMaterialParameterValues() noexcept {
    if (materialParameters_.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<ObjectHandle> components(TerrainAllocator());
    if (auto collected = TerrainComponents(components); !collected) {
        return collected;
    }

    // 번호가 달라지므로 다시 보내기가 instance를 값 없이 새로 만든다.
    materialParameters_.Clear();
    ++materialParameterRevision_;
    World& world = GetWorld();
    for (const ObjectHandle component : components) {
        (void)world.With<TerrainComponent>(
            component, [](TerrainComponent& target) noexcept { target.ResendRenderValues(); });
    }

    return Result<void>::Success();
}

} // namespace rocks
