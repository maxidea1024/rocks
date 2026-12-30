#include <PlumeRender/PlumeSceneSubsystem.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <EnginePlume/EffectComponent.generated.h>
#include <EnginePlume/EffectComponent.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Plume/PlumeSystemInstance.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
#include <WorldIntegration/Rendering/WantsRenderScenePrimitive.h>

#include "PlumeRenderLog.h"

// Plume 장면 표현이다(Docs/Design/Plume/10-Renderers/10.18-Pu6cRenderData.ko.md 10.18.4절 PU6c2 —
// UE FNiagaraSceneProxy 등록·post-tick 경계 갱신 NC:1767–1780).
ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::PlumeSceneSubsystem)

namespace rocks {

namespace {

// 컴포넌트 경계를 렌더 행 경계로 옮긴다(같은 local 공간·cm).
render::RenderLocalBounds ToParticleRowBounds(const ComponentBounds& bounds) noexcept {
    render::RenderLocalBounds out;
    out.center = bounds.origin;
    out.extent = bounds.boxExtent;
    out.sphereRadius = bounds.sphereRadius;
    return out;
}

// 선택 의존이다: 있으면 그 둘보다 늦게 초기화되고 먼저 정리된다.
const SubsystemKey* PlumeSceneOptionalDependencies() noexcept {
    static const SubsystemKey keys[] = {SubsystemKeyOf<PlumeWorldSubsystem>(),
                                        SubsystemKeyOf<RenderSceneSubsystem>()};
    return keys;
}

constexpr usize PlumeSceneOptionalDependencyCount = 2;

} // namespace

PlumeSceneSubsystem::PlumeSceneSubsystem(Allocator& allocator) noexcept
    : proxies_(allocator), indexOf_(allocator) {
}

PlumeSceneSubsystem::~PlumeSceneSubsystem() noexcept = default;

WorldSubsystemType PlumeSceneSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<PlumeSceneSubsystem>();
    type.name = "PlumeScene";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<PlumeSceneSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    type.optionalDependencies = Span<const SubsystemKey>(PlumeSceneOptionalDependencies(),
                                                         PlumeSceneOptionalDependencyCount);
    type.shouldCreate = &WorldSubsystemWithPreview;
    return type;
}

Result<void> PlumeSceneSubsystem::Initialize(World& world) noexcept {
    world_ = &world;
    return Result<void>::Success();
}

void PlumeSceneSubsystem::PostInitialize(World& world) noexcept {
    auto* plume = world.GetSubsystem<PlumeWorldSubsystem>();
    auto* scene = world.GetSubsystem<RenderSceneSubsystem>();
    // 둘 중 하나라도 없으면 걸지 않는다: 효과 컴포넌트는 bridge가 없어 Render 상태를 원하지 않는다.
    if (plume == nullptr || scene == nullptr) {
        return;
    }

    // 다른 공급자가 이미 걸려 있으면 바꾸지 않는다(World마다 입자 공급자는 하나다).
    if (scene->ParticleSource() != nullptr || plume->SceneBridge() != nullptr) {
        Log::Warning(
            LogPlumeRender,
            "Another particle source or Plume scene bridge is already set; the Plume scene "
            "is not hooked");
        return;
    }

    plume_ = plume;
    scene_ = scene;
    plume_->SetSceneBridge(this);
    scene_->SetParticleSource(this);
}

void PlumeSceneSubsystem::Deinitialize(World&) noexcept {
    if (plume_ != nullptr) {
        plume_->SetSceneBridge(nullptr);
        scene_->SetParticleSource(nullptr);
    }

    // 남은 행을 뺀다(행이 쥔 자원은 행과 함께 놓인다). 장면은 이 subsystem보다 늦게 정리된다.
    RemoveAllProxies();
    plume_ = nullptr;
    scene_ = nullptr;
    world_ = nullptr;
}

Result<void> PlumeSceneSubsystem::AddEffect(ObjectHandle component) noexcept {
    if (plume_ == nullptr || world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (indexOf_.Contains(component)) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    ComponentBounds bounds;
    bool wantsRow = false;
    auto seen = world_->With<EffectComponent>(component, [&](EffectComponent& effect) noexcept {
        bounds = effect.SceneBounds();
        wantsRow = WantsRenderScenePrimitive(effect);
    });
    if (!seen) {
        return Result<void>::Failure(seen.Error());
    }

    if (auto reserved = proxies_.TryEnsureCapacity(proxies_.Size() + 1); !reserved) {
        return reserved;
    }

    // 그릴 수 없으면 행 없이 기억한다(UE CreateSceneProxy가 그릴 것 없으면 proxy를 만들지 않음).
    RenderPrimitiveId primitive;
    if (wantsRow) {
        auto added = scene_->AddParticlePrimitive(component, ToParticleRowBounds(bounds));
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        primitive = added.Value();
    }

    const uint32 index = static_cast<uint32>(proxies_.Size());
    if (auto inserted = indexOf_.InsertOrAssign(component, index); !inserted) {
        scene_->RemovePrimitive(primitive);
        return Result<void>::Failure(inserted.Error());
    }

    EffectSceneProxy proxy;
    proxy.component = component;
    proxy.primitive = primitive;
    // 용량을 잡아 두어 실패하지 않는다.
    (void)proxies_.TryPushBack(proxy);
    return Result<void>::Success();
}

void PlumeSceneSubsystem::RemoveEffect(ObjectHandle component) noexcept {
    if (const uint32* index = indexOf_.Find(component)) {
        RemoveProxyAt(*index);
    }
}

void PlumeSceneSubsystem::MarkTransformDirty(ObjectHandle component) noexcept {
    if (scene_ == nullptr) {
        return;
    }

    if (const uint32* index = indexOf_.Find(component)) {
        scene_->MarkTransformDirty(proxies_[*index].primitive);
    }
}

void PlumeSceneSubsystem::OnInstancesTicked() noexcept {
    if (plume_ == nullptr || world_ == nullptr) {
        return;
    }

    for (usize i = 0; i < proxies_.Size(); ++i) {
        UpdateTickedProxy(proxies_[i]);
    }
}

void PlumeSceneSubsystem::OnEffectTicked(ObjectHandle component) noexcept {
    if (plume_ == nullptr || world_ == nullptr) {
        return;
    }

    if (const uint32* index = indexOf_.Find(component)) {
        UpdateTickedProxy(proxies_[*index]);
    }
}

void PlumeSceneSubsystem::UpdateTickedProxy(EffectSceneProxy& proxy) noexcept {
    const double worldDelta = static_cast<double>(plume_->FrameDeltaSeconds());
    const uint64 frameIndex = plume_->FrameIndex();
    bool send = false;
    ComponentBounds next;
    auto seen =
        world_->With<EffectComponent>(proxy.component, [&](EffectComponent& effect) noexcept {
            const PlumeSystemInstance* instance = effect.Instance();
            const uint64 serial = instance != nullptr ? instance->TickSerial() : 0;
            if (serial == proxy.seenTickSerial) {
                return;
            }

            proxy.seenTickSerial = serial;
            if (instance == nullptr) {
                return;
            }

            if (effect.UpdateSceneBounds(worldDelta, frameIndex)) {
                next = effect.SceneBounds();
                send = true;
            }
        });
    // 컴포넌트가 사라지는 중이면(Render 상태 정리 전) 이번 알림은 건너뛴다. null 행은 컴포넌트
    // 경계만 고친다.
    if (!seen || !send || proxy.primitive.IsNull()) {
        return;
    }

    if (auto set = scene_->SetParticleBounds(proxy.primitive, ToParticleRowBounds(next)); !set) {
        Log::Warning(LogPlumeRender,
                     "Effect component #{Slot} bounds were not sent to the render scene ({Error})",
                     proxy.component.slot, ErrorCodeName(set.Error()));
    }
}

Result<void> PlumeSceneSubsystem::BuildParticles(FrameArena&, Span<const render::ViewDesc>,
                                                 render::RenderParticleFrame&) noexcept {
    // Sprite 묶음은 PU6c3에서 낸다(10.18.5절).
    return Result<void>::Success();
}

const EffectSceneProxy* PlumeSceneSubsystem::FindEffect(ObjectHandle component) const noexcept {
    const uint32* index = indexOf_.Find(component);
    return index != nullptr ? &proxies_[*index] : nullptr;
}

void PlumeSceneSubsystem::RemoveProxyAt(uint32 index) noexcept {
    const EffectSceneProxy removed = proxies_[index];
    if (scene_ != nullptr) {
        scene_->RemovePrimitive(removed.primitive);
    }

    (void)indexOf_.Erase(removed.component);
    const uint32 last = static_cast<uint32>(proxies_.Size() - 1);
    if (index != last) {
        proxies_[index] = proxies_[last];
        if (uint32* moved = indexOf_.Find(proxies_[index].component)) {
            *moved = index;
        }
    }

    (void)proxies_.TryPopBack();
}

void PlumeSceneSubsystem::RemoveAllProxies() noexcept {
    if (scene_ != nullptr) {
        for (const EffectSceneProxy& proxy : proxies_) {
            scene_->RemovePrimitive(proxy.primitive);
        }
    }

    proxies_.Clear();
    indexOf_.Clear();
}

} // namespace rocks
