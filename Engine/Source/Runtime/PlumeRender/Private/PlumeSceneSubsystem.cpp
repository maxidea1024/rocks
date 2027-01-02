#include <PlumeRender/PlumeSceneSubsystem.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EnginePlume/EffectComponent.generated.h>
#include <EnginePlume/EffectComponent.h>
#include <EnginePlume/PlumeSystemRuntimeData.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Plume/PlumeSystemInstance.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
#include <WorldIntegration/Rendering/WantsRenderScenePrimitive.h>

#include "PlumeMeshEntriesUpdate.h"
#include "PlumeMeshLeaseScratch.h"
#include "PlumeMeshResources.h"
#include "PlumeParticleFrameBuilder.h"
#include "PlumeRegistryAssetLookup.h"
#include "PlumeRenderLog.h"
#include "PlumeRendererStates.h"
#include "PlumeRibbonVertexUpdate.h"
#include "PlumeSpriteMaterials.h"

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

// 범위마다 세 목록을 나눠 장면 묶음을 out에 채운다(10.21.3·10.21.5절). 앞 내용을 지운다.
// 오류: OutOfMemory.
Result<void> PlumeSceneGroups(const Array<SceneMaterialRef>& materials,
                              const Array<AssetId>& textures, const Array<ParticleMeshKey>& meshes,
                              const Array<PlumeResourceGroupRange>& ranges,
                              Array<ParticleResourceGroup>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(ranges.Size()); !reserved) {
        return reserved;
    }

    for (const PlumeResourceGroupRange& range : ranges) {
        ParticleResourceGroup group;
        group.materials = materials.View().Slice(range.materialBegin, range.materialCount);
        group.textures = textures.View().Slice(range.textureBegin, range.textureCount);
        group.meshes = meshes.View().Slice(range.meshBegin, range.meshCount);
        (void)out.TryPushBack(group);
    }

    return Result<void>::Success();
}

// 두 목록이 같은가다.
template <class T>
bool PlumeSceneSameList(const Array<T>& left, const Array<T>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
}

// 두 목록 구간이 같은가다.
template <class T>
bool PlumeSceneSameSlice(const Array<T>& left, uint32 leftBegin, const Array<T>& right,
                         uint32 rightBegin, uint32 count) noexcept {
    for (uint32 index = 0; index < count; ++index) {
        if (!(left[leftBegin + index] == right[rightBegin + index])) {
            return false;
        }
    }

    return true;
}

// 묶음 group의 새 내용이 표현이 마지막으로 보낸 그 묶음과 같은가다(보낸 적 없는 묶음은 다르다).
bool PlumeSceneSameGroup(const EffectSceneProxy& proxy, usize group,
                         const Array<SceneMaterialRef>& materials, const Array<AssetId>& textures,
                         const Array<PlumeSentMeshKey>& meshKeys,
                         const PlumeResourceGroupRange& range) noexcept {
    if (group >= proxy.sentGroups.Size()) {
        return false;
    }

    const PlumeResourceGroupRange& sent = proxy.sentGroups[group];
    return sent.materialCount == range.materialCount && sent.textureCount == range.textureCount &&
           sent.meshCount == range.meshCount &&
           PlumeSceneSameSlice(materials, range.materialBegin, proxy.sentMaterials,
                               sent.materialBegin, range.materialCount) &&
           PlumeSceneSameSlice(textures, range.textureBegin, proxy.sentTextures, sent.textureBegin,
                               range.textureCount) &&
           PlumeSceneSameSlice(meshKeys, range.meshBegin, proxy.sentMeshes, sent.meshBegin,
                               range.meshCount);
}

// Mesh 상태의 앞 목록 처리다(10.21.5절 앞 목록 규칙 — 보내기 전 장면 묶음 상태로 정한다).
enum class PlumeMeshPriorRotation : uint8 {
    // 묶음이 바뀌지 않았거나 장면이 계속 옛 묶음을 보여 준다(앞 목록 그대로).
    Keep,
    // 지금 묶음이 다 정해졌다(앞 목록 = 보낸 목록).
    Carry,
    // 지금 묶음이 준비 중이다(앞 목록 없음).
    Drop,
};

} // namespace

PlumeSceneSubsystem::PlumeSceneSubsystem(Allocator& allocator) noexcept
    : allocator_(allocator), proxies_(allocator), indexOf_(allocator), materialScratch_(allocator),
      textureScratch_(allocator), meshScratch_(allocator), meshKeyScratch_(allocator),
      rotationScratch_(allocator), rangeScratch_(allocator), groupScratch_(allocator),
      dataWarnings_(allocator) {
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
    auto sprites = UniquePtr<PlumeParticleFrameBuilder>::TryMake(allocator_, allocator_);
    if (!sprites) {
        return Result<void>::Failure(sprites.Error());
    }

    auto lookup = UniquePtr<PlumeRegistryAssetLookup>::TryMake(allocator_, world);
    if (!lookup) {
        return Result<void>::Failure(lookup.Error());
    }

    auto leases = UniquePtr<PlumeMeshLeaseScratch>::TryMake(allocator_, allocator_);
    if (!leases) {
        return Result<void>::Failure(leases.Error());
    }

    sprites_ = Move(sprites.Value());
    registryLookup_ = UniquePtr<PlumeRenderAssetLookup>(Move(lookup.Value()));
    leaseScratch_ = Move(leases.Value());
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

    EffectSceneProxy proxy(allocator_);
    proxy.component = component;
    proxy.primitive = primitive;
    // 용량을 잡아 두어 실패하지 않는다.
    (void)proxies_.TryPushBack(Move(proxy));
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

void PlumeSceneSubsystem::MarkCustomPrimitiveDataDirty(ObjectHandle component) noexcept {
    if (scene_ == nullptr) {
        return;
    }

    if (const uint32* index = indexOf_.Find(component)) {
        scene_->MarkCustomPrimitiveDataDirty(proxies_[*index].primitive);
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

void PlumeSceneSubsystem::ReadRendererValues(EffectSceneProxy& proxy,
                                             const EffectComponent& effect) noexcept {
    const SharedPtr<const PlumeSystemRuntimeData>& data = effect.SystemData();
    const PlumeSystemInstance* instance = effect.Instance();
    // 인스턴스가 컴포넌트의 지금 실행 설정이 아닌 옛 설정으로 돌면 읽지 않는다. 그동안 표현은 앞서
    // 읽은 설정·값을 그대로 두고, 묶음은 건너뛰기 3·4대로 낸다(10.18.5절).
    if (!data || instance == nullptr || effect.InstanceSystemData() != data.Get()) {
        return;
    }

    if (proxy.data.Get() != data.Get()) {
        proxy.data = data;
        if (auto built = PlumeBuildRendererStates(*data, defaultPixelCoverage_, proxy.renderers);
            !built) {
            proxy.data = SharedPtr<const PlumeSystemRuntimeData>();
            PruneRuntimeDataWarnings();
            Log::Warning(LogPlumeRender,
                         "Effect component #{Slot} renderer states were not made ({Error}); it is "
                         "not drawn until its next tick",
                         proxy.component.slot, ErrorCodeName(built.Error()));
            return;
        }

        NoteRuntimeData(data);
        PruneRuntimeDataWarnings();
    }

    // 이 tick 뒤 첫 build가 buildSerial_ + 1이다.
    PlumeReadRendererStates(*data, *instance, buildSerial_ + 1, proxy.renderers);
    proxy.readTickSerial = instance->TickSerial();
    // 메시 목록은 값이 바뀐 렌더러만 다시 푼다(10.21.5절 — 경고 목록은 실행 설정마다 하나).
    PlumeMeshWarnedSet* warned = nullptr;
    for (PlumeRuntimeDataWarnings& warnings : dataWarnings_) {
        if (warnings.data.Get() == data.Get()) {
            warned = &warnings.meshWarned;
            break;
        }
    }

    const PlumeRenderAssetLookup& lookup = lookup_ != nullptr ? *lookup_ : *registryLookup_;
    if (auto updated = PlumeUpdateMeshEntries(*data, *instance, lookup.MeshInfo(), warned,
                                              proxy.renderers.View());
        !updated) {
        if (!proxy.meshEntriesWarned) {
            proxy.meshEntriesWarned = true;
            Log::Warning(LogPlumeRender,
                         "Effect component #{Slot} mesh renderer meshes were not resolved "
                         "({Error}); they are resolved again at the next tick",
                         proxy.component.slot, ErrorCodeName(updated.Error()));
        }
    } else {
        proxy.meshEntriesWarned = false;
    }

    SendRendererResources(proxy, instance->SystemName());
}

void PlumeSceneSubsystem::SendRendererResources(EffectSceneProxy& proxy,
                                                StringView system) noexcept {
    SendRendererResourcesLeased(proxy, system);
    // 렌더 캐시는 첫 사용 때 lease를 복제해 쥔다(10.21.3절 — 보내는 동안만 쥔다).
    meshScratch_.Clear();
    leaseScratch_->leases.Clear();
}

void PlumeSceneSubsystem::SendRendererResourcesLeased(EffectSceneProxy& proxy,
                                                      StringView system) noexcept {
    // 그릴 행이 없으면 보낼 곳이 없다(행을 다시 만들면 표현도 새로 만든다).
    if (proxy.primitive.IsNull()) {
        return;
    }

    const PlumeRenderAssetLookup& lookup = lookup_ != nullptr ? *lookup_ : *registryLookup_;
    Result<void> collected =
        PlumeCollectRendererMaterialResources(*proxy.data, lookup, system, proxy.renderers.View(),
                                              materialScratch_, textureScratch_, rangeScratch_);
    if (collected) {
        meshScratch_.Clear();
        meshKeyScratch_.Clear();
        collected = PlumeCollectMeshResources(lookup, system, proxy.renderers.View(),
                                              materialScratch_, meshScratch_, meshKeyScratch_,
                                              leaseScratch_->leases, rangeScratch_);
    }

    if (!collected) {
        // 장면은 옛 묶음을 가진다(텍스처 덮어쓰기는 에셋으로 찾으므로 다른 텍스처를 싣지 않는다).
        if (!proxy.resourcesWarned) {
            proxy.resourcesWarned = true;
            Log::Warning(LogPlumeRender,
                         "Effect component #{Slot} material resources were not gathered "
                         "({Error}); the previous resources are kept",
                         proxy.component.slot, ErrorCodeName(collected.Error()));
        }

        return;
    }

    if (PlumeSceneSameList(rangeScratch_, proxy.sentGroups) &&
        PlumeSceneSameList(materialScratch_, proxy.sentMaterials) &&
        PlumeSceneSameList(textureScratch_, proxy.sentTextures) &&
        PlumeSceneSameList(meshKeyScratch_, proxy.sentMeshes)) {
        proxy.resourcesWarned = false;
        RecordSentResources(proxy, system, false);
        return;
    }

    // 바뀐 Mesh 묶음마다 앞 목록 처리를 보내기 전 장면 묶음 상태로 정한다(WorldIntegration
    // SetParticleResources와 같은 판정 — 10.21.5절).
    rotationScratch_.Clear();
    Result<void> set = rotationScratch_.TryReserve(rangeScratch_.Size());
    if (set) {
        for (usize index = 0; index < rangeScratch_.Size(); ++index) {
            PlumeMeshPriorRotation rotation = PlumeMeshPriorRotation::Keep;
            if (proxy.renderers[index].kind == PlumeRendererKind::Mesh &&
                !PlumeSceneSameGroup(proxy, index, materialScratch_, textureScratch_,
                                     meshKeyScratch_, rangeScratch_[index])) {
                const ParticleGroupState group =
                    scene_->ParticleGroupOf(proxy.primitive, static_cast<uint32>(index));
                if (!group.showsPrevious) {
                    rotation = group.state == ParticleResourceState::Pending
                                   ? PlumeMeshPriorRotation::Drop
                                   : PlumeMeshPriorRotation::Carry;
                }
            }

            (void)rotationScratch_.TryPushBack(static_cast<uint8>(rotation));
        }

        set = PlumeSceneGroups(materialScratch_, textureScratch_, meshScratch_, rangeScratch_,
                               groupScratch_);
    }

    if (set) {
        set = scene_->SetParticleResources(proxy.primitive, groupScratch_.View());
    }

    if (!set) {
        if (!proxy.resourcesWarned) {
            proxy.resourcesWarned = true;
            Log::Warning(LogPlumeRender,
                         "Effect component #{Slot} material resources were not sent to the render "
                         "scene ({Error}); the previous resources are kept",
                         proxy.component.slot, ErrorCodeName(set.Error()));
        }

        return;
    }

    proxy.resourcesWarned = false;
    RecordSentResources(proxy, system, true);
}

void PlumeSceneSubsystem::RecordSentResources(EffectSceneProxy& proxy, StringView system,
                                              bool sent) noexcept {
    bool recorded = true;
    for (usize index = 0; index < proxy.renderers.Size(); ++index) {
        PlumeRendererState& state = proxy.renderers[index];
        if (state.kind != PlumeRendererKind::Mesh) {
            continue;
        }

        PlumeMeshRendererState& mesh = state.mesh;
        const PlumeMeshPriorRotation rotation =
            sent ? static_cast<PlumeMeshPriorRotation>(rotationScratch_[index])
                 : PlumeMeshPriorRotation::Keep;
        if (rotation == PlumeMeshPriorRotation::Carry) {
            mesh.priorEntries = Move(mesh.sentEntries);
            mesh.sentEntries = Array<PlumeMeshEntry>(mesh.entries.GetAllocator());
            mesh.hasPrior = true;
            mesh.entriesUnsent = true;
        } else if (rotation == PlumeMeshPriorRotation::Drop) {
            mesh.priorEntries.Clear();
            mesh.hasPrior = false;
            mesh.entriesUnsent = true;
        }

        if (!mesh.entriesUnsent) {
            continue;
        }

        if (!PlumeCopyMeshEntries(mesh.entries, mesh.sentEntries)) {
            // 그리는 쪽이 받아들여진 묶음과 다른 목록을 쓰지 않게 이 렌더러의 목록을 비우고, 표현
            // 기록도 비워 다음 tick에 다시 보낸다(그동안 이 렌더러는 그리지 않는다).
            mesh.priorEntries.Clear();
            mesh.hasPrior = false;
            recorded = false;
            continue;
        }

        mesh.entriesUnsent = false;
    }

    if (recorded && sent) {
        proxy.sentMaterials.Clear();
        proxy.sentTextures.Clear();
        proxy.sentMeshes.Clear();
        proxy.sentGroups.Clear();
        recorded = proxy.sentMaterials.TryAppend(materialScratch_.View()) &&
                   proxy.sentTextures.TryAppend(textureScratch_.View()) &&
                   proxy.sentMeshes.TryAppend(meshKeyScratch_.View()) &&
                   proxy.sentGroups.TryAppend(rangeScratch_.View());
    }

    // 기록이 실패하면 다음 tick에 같은 묶음을 다시 보낸다(장면은 내용이 같은 묶음을 그대로 둔다).
    if (!recorded) {
        proxy.sentMaterials.Clear();
        proxy.sentTextures.Clear();
        proxy.sentMeshes.Clear();
        proxy.sentGroups.Clear();
        if (!proxy.resourcesWarned) {
            proxy.resourcesWarned = true;
            Log::Warning(LogPlumeRender,
                         "Plume system {System} effect component #{Slot} sent resources were not "
                         "recorded (OutOfMemory); they are sent again at the next tick",
                         system, proxy.component.slot);
        }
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

            ReadRendererValues(proxy, effect);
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

Result<void> PlumeSceneSubsystem::BuildParticles(FrameArena& arena, Span<const render::ViewDesc>,
                                                 render::RenderParticleFrame& out) noexcept {
    if (plume_ == nullptr || world_ == nullptr) {
        return Result<void>::Success();
    }

    sprites_->Clear();
    ++buildSerial_;
    lastBuiltBatches_ = 0;
    for (EffectSceneProxy& proxy : proxies_) {
        // null 행은 그릴 곳이 없다(UE 장면 proxy 없음 — Ribbon 정점 자료도 만들지 않는다).
        if (proxy.primitive.IsNull() || !proxy.data || proxy.renderers.IsEmpty()) {
            continue;
        }

        const render::RenderInstanceId object = scene_->ParticleInstanceOf(proxy.primitive);
        Result<void> added = Result<void>::Success();
        (void)world_->With<EffectComponent>(proxy.component, [&](EffectComponent& effect) noexcept {
            // 3. 인스턴스 없음·옛 실행 설정으로 돎, 4. 이 인스턴스의 값을 아직 읽지 않음(첫 tick
            // 전 — 다시 만든 인스턴스 포함).
            const PlumeSystemInstance* instance = effect.Instance();
            if (instance == nullptr || effect.InstanceSystemData() != proxy.data.Get() ||
                instance->TickSerial() != proxy.readTickSerial) {
                return;
            }

            // Ribbon 정점 자료는 건너뛰기 1·2·5–9보다 먼저 읽은 tick 번호로만 다시 만든다(10.21.4절
            // PUD460 — 그리지 않은 build 뒤 일시정지 중에 그릴 수 있게 되어도 지금 입자 버퍼와 같은
            // tick의 자료를 그린다).
            if (auto updated = PlumeUpdateRibbonVertexData(
                    *proxy.data, *instance, proxy.readTickSerial, proxy.renderers.View());
                !updated) {
                added = Move(updated);
                return;
            }

            // 1. 행이 아직 실리지 않음, 2. 실효 그리기 거짓.
            if (object.slot.IsNull() || !effect.IsRenderingEffective()) {
                return;
            }

            PlumeSpriteBatchInput input;
            input.object = object;
            input.data = proxy.data.Get();
            input.instance = instance;
            input.renderers = proxy.renderers.View();
            input.componentOrigin = effect.WorldLocation();
            input.componentToWorld = effect.WorldMatrix();
            input.buildSerial = buildSerial_;
            input.scene = scene_;
            input.primitive = proxy.primitive;
            input.system = instance->SystemName();
            added = sprites_->Add(input);
        });
        if (!added) {
            return added;
        }
    }

    auto written = sprites_->Write(arena, out, overflowReported_);
    if (written) {
        lastBuiltBatches_ = static_cast<uint32>(out.batches.Size());
    }

    return written;
}

void PlumeSceneSubsystem::NoteRuntimeData(
    const SharedPtr<const PlumeSystemRuntimeData>& data) noexcept {
    for (const PlumeRuntimeDataWarnings& warnings : dataWarnings_) {
        if (warnings.data.Get() == data.Get()) {
            return;
        }
    }

    PlumeWarnUndrawnRenderers(*data);
    PlumeRuntimeDataWarnings warnings(allocator_);
    warnings.data = data;
    (void)dataWarnings_.TryPushBack(Move(warnings));
}

void PlumeSceneSubsystem::PruneRuntimeDataWarnings() noexcept {
    usize index = 0;
    while (index < dataWarnings_.Size()) {
        const PlumeSystemRuntimeData* data = dataWarnings_[index].data.Get();
        bool used = false;
        for (const EffectSceneProxy& proxy : proxies_) {
            if (proxy.data.Get() == data) {
                used = true;
                break;
            }
        }

        if (used) {
            ++index;
            continue;
        }

        // 차례는 뜻이 없으므로 마지막 원소를 그 자리로 옮긴다.
        if (index + 1 != dataWarnings_.Size()) {
            dataWarnings_[index] = Move(dataWarnings_[dataWarnings_.Size() - 1]);
        }

        (void)dataWarnings_.TryPopBack();
    }
}

const EffectSceneProxy* PlumeSceneSubsystem::FindEffect(ObjectHandle component) const noexcept {
    const uint32* index = indexOf_.Find(component);
    return index != nullptr ? &proxies_[*index] : nullptr;
}

void PlumeSceneSubsystem::RemoveProxyAt(uint32 index) noexcept {
    if (scene_ != nullptr) {
        scene_->RemovePrimitive(proxies_[index].primitive);
    }

    (void)indexOf_.Erase(proxies_[index].component);
    const uint32 last = static_cast<uint32>(proxies_.Size() - 1);
    if (index != last) {
        proxies_[index] = Move(proxies_[last]);
        if (uint32* moved = indexOf_.Find(proxies_[index].component)) {
            *moved = index;
        }
    }

    (void)proxies_.TryPopBack();
    PruneRuntimeDataWarnings();
}

void PlumeSceneSubsystem::RemoveAllProxies() noexcept {
    if (scene_ != nullptr) {
        for (const EffectSceneProxy& proxy : proxies_) {
            scene_->RemovePrimitive(proxy.primitive);
        }
    }

    proxies_.Clear();
    indexOf_.Clear();
    dataWarnings_.Clear();
}

} // namespace rocks
