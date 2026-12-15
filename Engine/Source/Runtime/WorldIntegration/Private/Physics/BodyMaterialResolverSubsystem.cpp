#include <Core/Diagnostics/Log.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Meta/GeneratedType.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <World/Component.generated.h>
#include <World/Physics/BodyMaterialResolver.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/WorldLog.h>
#include <WorldIntegration/Physics/BodyMaterialResolverSubsystem.h>

// body 물리 재질 해석 접점 구현이다(Docs/Design/PhysicsModule 7.1.31절 PH7a2).
namespace rocks {

namespace {

constexpr LogCategory LogBodyMaterialLoad{"WorldIntegration.BodyMaterialLoad"};

} // namespace

BodyMaterialResolverSubsystem::BodyMaterialResolverSubsystem() noexcept = default;

BodyMaterialResolverSubsystem::~BodyMaterialResolverSubsystem() = default;

WorldSubsystemType BodyMaterialResolverSubsystem::Type() noexcept {
    static const SubsystemKey afterLoader[] = {SubsystemKeyOf<ComponentAssetLoader>()};
    // 게임 World 전용이다 — 필수 의존 ComponentAssetLoader가 게임 전용이고, 편집 World 물리는
    // 질의만이라 재질 해석이 없어도 된다(Docs/Design/RocksStrata 40.5절 2). 판정이 없으면 편집
    // World마다 의존 누락 Warning이 난다.
    return MakeSubsystemType<WorldSubsystem, BodyMaterialResolverSubsystem>(
        "BodyMaterialResolver", Span<const SubsystemKey>(afterLoader), {}, &WorldSubsystemGameOnly);
}

Result<void> BodyMaterialResolverSubsystem::Initialize(World& world) noexcept {
    if (auto plugged = world.SetBodyMaterialResolver(this); !plugged) {
        return plugged;
    }

    world_ = &world;
    return Result<void>::Success();
}

void BodyMaterialResolverSubsystem::Deinitialize(World& world) noexcept {
    if (world.GetBodyMaterialResolver() == this) {
        (void)world.SetBodyMaterialResolver(nullptr);
    }

    world_ = nullptr;
}

Result<void> BodyMaterialResolverSubsystem::Request(ObjectHandle component,
                                                    AssetId material) noexcept {
    if (component.IsNull() || material.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto* loader = world_->GetSubsystem<ComponentAssetLoader>();
    if (loader == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return loader->Request(component, BodyMaterialAssetSlot, material,
                           GeneratedType<PhysicalMaterial>::Id(), &OnMaterialReady);
}

void BodyMaterialResolverSubsystem::Release(ObjectHandle component) noexcept {
    if (world_ == nullptr) {
        return;
    }

    if (auto* loader = world_->GetSubsystem<ComponentAssetLoader>()) {
        loader->Release(component, BodyMaterialAssetSlot);
    }
}

bool BodyMaterialResolverSubsystem::IsPending(ObjectHandle component) const noexcept {
    if (world_ == nullptr) {
        return false;
    }

    const auto* loader = world_->GetSubsystem<ComponentAssetLoader>();
    return loader != nullptr && loader->IsPending(component, BodyMaterialAssetSlot);
}

void BodyMaterialResolverSubsystem::OnMaterialReady(const ComponentAssetReady& ready) noexcept {
    // 1) 에셋 범위에서 값을 읽는다(33.4절 — 에셋 객체와 World 객체는 범위가 겹치지 않게).
    ErrorCode error = ready.error;
    BodyMaterial material;
    if (error == ErrorCode::None) {
        auto opened = ready.manager->With(*ready.lease, [&](ObjectHandle object) noexcept {
            ObjectRegistry& registry = ready.manager->Registry();
            if (auto read =
                    ReadPhysicalBodyMaterial(registry, registry.OwnerAccess(), object, material);
                !read) {
                error = read.Error();
            }
        });
        if (!opened) {
            error = opened.Error();
        }
    }

    // 2) 범위를 나와 World 범위에서 넣는다. 컴포넌트가 이미 사라졌으면 With가 실패한다(무동작).
    (void)ready.world->With<PrimitiveComponent>(
        ready.component, [&](PrimitiveComponent& component) noexcept {
            if (error != ErrorCode::None) {
                Log::Warning(LogBodyMaterialLoad,
                             "Physical material {Asset} for primitive component #{Slot} is not "
                             "used: {Error} ({Code})",
                             ready.asset, ready.component.slot, ErrorCodeName(error),
                             DiagPhysMaterialUnresolved);
            }

            const BodyMaterial* value = error == ErrorCode::None ? &material : nullptr;
            if (auto applied = component.ApplyOverrideBodyMaterial(ready.asset, value); !applied) {
                // loader serial이 늦은 통지를 이미 거르므로 실패면 계약 위반이다(ERD77).
                Log::Error(LogBodyMaterialLoad,
                           "Physical material {Asset} was rejected by primitive component #{Slot}: "
                           "{Error}",
                           ready.asset, ready.component.slot, ErrorCodeName(applied.Error()));
            }
        });
}

} // namespace rocks
