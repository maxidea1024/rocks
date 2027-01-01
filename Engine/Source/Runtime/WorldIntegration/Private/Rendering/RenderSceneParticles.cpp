#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include <AssetRuntime/AssetManager.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Textures/TextureRenderInfo.h>

// 입자 행(Docs/Design/Renderer 23.7절, Docs/Design/Plume 10.18.3절)의 RenderSceneSubsystem 몫이다.
// 입자 행은 프리미티브 칸을 메시와 함께 쓰고(id·인스턴스·변환·선택·제거), 메시를 기다리지 않는다.
// bounds와 렌더러별 묶음 자원(머티리얼·덮어쓰기 텍스처·메시 — Plume 10.21.3절 PUR25)은
// particleRows_가 가진다.
namespace rocks {

namespace {

inline constexpr LogCategory LogRenderSceneParticles{"WorldIntegration.RenderScene"};

// 렌더러가 Particles 행에 받는 bounds인가다(Renderer RenderScene IsValidLocalBounds와 같다).
bool IsValidParticleBounds(const render::RenderLocalBounds& bounds) noexcept {
    return bounds.center.IsFinite() && bounds.extent.IsFinite() && bounds.extent.x >= 0.0 &&
           bounds.extent.y >= 0.0 && bounds.extent.z >= 0.0 &&
           math::IsFinite(bounds.sphereRadius) && bounds.sphereRadius >= 0.0;
}

// 칸들이 다 정해졌는가(Pending인 칸이 없다).
template <class Slots>
bool AreParticleSlotsSettled(const Slots& slots) noexcept {
    for (const auto& slot : slots.materials) {
        if (slot.state == ParticleResourceState::Pending) {
            return false;
        }
    }

    for (const auto& slot : slots.meshes) {
        if (slot.state == ParticleResourceState::Pending) {
            return false;
        }
    }

    return true;
}

} // namespace

const RenderSceneSubsystem::Primitive*
RenderSceneSubsystem::Find(RenderPrimitiveId primitive) const noexcept {
    return const_cast<RenderSceneSubsystem*>(this)->Find(primitive);
}

RenderSceneSubsystem::ParticleRow*
RenderSceneSubsystem::FindParticleRow(RenderPrimitiveId primitive) noexcept {
    const Primitive* entry = Find(primitive);
    if (entry == nullptr || entry->kind != render::RenderInstanceKind::Particles) {
        return nullptr;
    }

    return particleRows_.Find(primitive.slot.index);
}

const RenderSceneSubsystem::ParticleRow*
RenderSceneSubsystem::FindParticleRow(RenderPrimitiveId primitive) const noexcept {
    return const_cast<RenderSceneSubsystem*>(this)->FindParticleRow(primitive);
}

Result<RenderPrimitiveId>
RenderSceneSubsystem::AddParticlePrimitive(ObjectHandle component,
                                           const render::RenderLocalBounds& bounds,
                                           render::RenderOcclusionTest occlusionTest) noexcept {
    if (buildingParticles_) {
        Log::Fatal(LogRenderSceneParticles,
                   "A particle primitive was added inside the particle source");
    }

    if (connection_ == nullptr || world_ == nullptr) {
        return Result<RenderPrimitiveId>::Success(RenderPrimitiveId{});
    }

    bool hasVirtualTextures = false;
    const bool isPrimitive = static_cast<bool>(world_->With<PrimitiveComponent>(
        component, [&hasVirtualTextures](PrimitiveComponent& value) noexcept {
            hasVirtualTextures = !value.VirtualTextures().IsEmpty();
        }));
    if (!isPrimitive || !IsValidParticleBounds(bounds)) {
        return Result<RenderPrimitiveId>::Failure(ErrorCode::InvalidArgument);
    }

    auto allocated = AllocatePrimitive(component, render::RenderInstanceKind::Particles);
    if (!allocated) {
        return Result<RenderPrimitiveId>::Failure(allocated.Error());
    }

    const uint32 index = allocated.Value();
    auto row = particleRows_.FindOrAddWith(
        index, [this]() noexcept { return Result<ParticleRow>::Success(ParticleRow(allocator_)); });
    if (!row) {
        FreePrimitive(index);
        return Result<RenderPrimitiveId>::Failure(row.Error());
    }

    // 칸을 다시 쓰면 지난 행 값이 남지 않게 새로 둔다(FreePrimitive가 표에서 뺀다).
    *row.Value().value = ParticleRow(allocator_);
    row.Value().value->bounds = bounds;
    row.Value().value->occlusionTest = occlusionTest;
    if (hasVirtualTextures) {
        row.Value().value->virtualTextureReported = true;
        Log::Warning(LogRenderSceneParticles,
                     "Component #{Slot} draws into runtime virtual textures; particle batches are "
                     "not drawn into virtual textures",
                     component.slot);
    }

    // 기다릴 자원이 없다. id가 모자라면 다음 Prepare가 다시 준다.
    (void)AssignInstance(primitives_[index]);
    return Result<RenderPrimitiveId>::Success(
        RenderPrimitiveId{SlotHandle{index, primitives_[index].generation}});
}

Result<void>
RenderSceneSubsystem::SetParticleBounds(RenderPrimitiveId primitive,
                                        const render::RenderLocalBounds& bounds) noexcept {
    if (primitive.IsNull()) {
        return Result<void>::Success();
    }

    ParticleRow* row = FindParticleRow(primitive);
    if (row == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!IsValidParticleBounds(bounds)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    row->bounds = bounds;
    row->boundsDirty = true;
    return Result<void>::Success();
}

render::RenderInstanceId
RenderSceneSubsystem::ParticleInstanceOf(RenderPrimitiveId primitive) const noexcept {
    const Primitive* entry = Find(primitive);
    if (entry == nullptr || entry->kind != render::RenderInstanceKind::Particles ||
        entry->state != PrimitiveState::Live || !(entry->addSent || entry->addInFlight)) {
        return render::RenderInstanceId{};
    }

    return entry->instance;
}

Result<void>
RenderSceneSubsystem::SetParticleResources(RenderPrimitiveId primitive,
                                           Span<const ParticleResourceGroup> groups) noexcept {
    if (buildingParticles_ || (connection_ != nullptr && connection_->IsBuildOpen())) {
        Log::Fatal(LogRenderSceneParticles,
                   "Particle resources were changed between BuildFrame and Commit");
    }

    if (primitive.IsNull()) {
        return Result<void>::Success();
    }

    ParticleRow* row = FindParticleRow(primitive);
    if (row == nullptr || connection_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // lease는 연결이 World의 에셋 매니저로 렌더 자원을 읽을 때만 쓴다(메시 행과 같은 규칙 —
    // MeshLeaseOf). 아니면 캐시가 에셋 id로 스스로 요청한다.
    const auto* loader = world_ != nullptr ? world_->GetSubsystem<ComponentAssetLoader>() : nullptr;
    AssetManager* manager = loader != nullptr ? loader->Manager() : nullptr;
    const bool leases = manager != nullptr && connection_->UsesAssetManager(*manager);
    const auto meshKeyOf = [leases](const ParticleMeshKey& mesh) noexcept {
        RenderMeshKey key;
        key.asset = mesh.asset;
        key.lod = mesh.lod;
        key.kind = RenderMeshKind::Static;
        key.version = leases && mesh.lease != nullptr ? mesh.lease->Object() : ObjectHandle{};
        return key;
    };
    const auto sameSlots = [&meshKeyOf](const ParticleGroupSlots& slots,
                                        const ParticleResourceGroup& group) noexcept {
        if (slots.materials.Size() != group.materials.Size() ||
            slots.textures.Size() != group.textures.Size() ||
            slots.meshes.Size() != group.meshes.Size()) {
            return false;
        }

        for (usize index = 0; index < group.materials.Size(); ++index) {
            if (!(slots.materials[index].material == group.materials[index])) {
                return false;
            }
        }

        for (usize index = 0; index < group.textures.Size(); ++index) {
            if (slots.textures[index].texture != group.textures[index]) {
                return false;
            }
        }

        for (usize index = 0; index < group.meshes.Size(); ++index) {
            if (!(slots.meshes[index].key == meshKeyOf(group.meshes[index]))) {
                return false;
            }
        }

        return true;
    };

    // 할당을 모두 먼저 한다. 사용을 잡은 뒤에는 실패하지 않는다.
    Array<ParticleGroup> next(allocator_);
    if (auto reserved = next.TryReserve(groups.Size()); !reserved) {
        return reserved;
    }

    Array<uint8> kept(allocator_);
    if (auto reserved = kept.TryResize(groups.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < groups.Size(); ++index) {
        const ParticleResourceGroup& group = groups[index];
        kept[index] =
            index < row->groups.Size() && sameSlots(row->groups[index].current, group) ? 1 : 0;
        (void)next.TryEmplaceBack(allocator_);
        if (kept[index] != 0) {
            continue;
        }

        ParticleGroupSlots& slots = next[index].current;
        if (!slots.materials.TryResize(group.materials.Size()) ||
            !slots.textures.TryResize(group.textures.Size()) ||
            !slots.meshes.TryResize(group.meshes.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 옛 묶음마다 지금 칸과 옛 칸을 모두 놓을 수 있게 잡는다.
    usize staleMaterials = 0;
    usize staleTextures = 0;
    usize staleMeshes = 0;
    for (const ParticleGroup& group : row->groups) {
        staleMaterials += group.current.materials.Size() + group.previous.materials.Size();
        staleTextures += group.current.textures.Size() + group.previous.textures.Size();
        staleMeshes += group.current.meshes.Size() + group.previous.meshes.Size();
    }

    if (!row->staleMaterials.TryEnsureCapacity(row->staleMaterials.Size() + staleMaterials) ||
        !row->staleTextures.TryEnsureCapacity(row->staleTextures.Size() + staleTextures) ||
        !row->staleMeshes.TryEnsureCapacity(row->staleMeshes.Size() + staleMeshes)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const ObjectHandle component = primitives_[primitive.slot.index].component;
    for (usize index = 0; index < groups.Size(); ++index) {
        if (kept[index] != 0) {
            continue;
        }

        const ParticleResourceGroup& group = groups[index];
        ParticleGroupSlots& slots = next[index].current;
        for (usize slot = 0; slot < group.materials.Size(); ++slot) {
            ParticleMaterialSlot& material = slots.materials[slot];
            material.material = group.materials[slot];
            if (material.material.IsNull()) {
                material.state = ParticleResourceState::Ready;
                continue;
            }

            auto used = connection_->UseMaterial(material.material, MaterialUserKind::Unmeasured);
            if (!used) {
                Log::Warning(LogRenderSceneParticles,
                             "Material {Asset} could not be requested for the particles of "
                             "component #{Slot} ({Error}); they are drawn with the engine default "
                             "material",
                             LoggedMaterialAsset(material.material), component.slot,
                             ErrorCodeName(used.Error()));
                material.failed = true;
                material.reported = true;
                material.state = ParticleResourceState::Failed;
                continue;
            }

            material.used = true;
        }

        for (usize slot = 0; slot < group.textures.Size(); ++slot) {
            ParticleTextureSlot& texture = slots.textures[slot];
            texture.texture = group.textures[slot];
            if (texture.texture.IsNull()) {
                continue;
            }

            auto used = connection_->UseTexture(texture.texture);
            if (!used) {
                Log::Warning(LogRenderSceneParticles,
                             "Texture {Asset} could not be requested for the particles of "
                             "component #{Slot} ({Error}); its material parameter keeps the "
                             "default texture",
                             texture.texture, component.slot, ErrorCodeName(used.Error()));
                continue;
            }

            texture.used = true;
        }

        for (usize slot = 0; slot < group.meshes.Size(); ++slot) {
            ParticleMeshSlot& mesh = slots.meshes[slot];
            mesh.key = meshKeyOf(group.meshes[slot]);
            if (mesh.key.IsNull()) {
                mesh.state = ParticleResourceState::Ready;
                continue;
            }

            const AssetLease* held = mesh.key.version.IsNull() ? nullptr : group.meshes[slot].lease;
            auto used = connection_->UseMesh(mesh.key, held);
            if (!used) {
                Log::Warning(LogRenderSceneParticles,
                             "Mesh {Asset} LOD {Lod} could not be requested for the particles of "
                             "component #{Slot} ({Error}); the particles that use it are not drawn",
                             mesh.key.asset, mesh.key.lod, component.slot,
                             ErrorCodeName(used.Error()));
                mesh.failed = true;
                mesh.state = ParticleResourceState::Failed;
                continue;
            }

            mesh.used = true;
            mesh.id = used.Value();
        }
    }

    // 바뀐 묶음마다 지금 칸 묻기가 답하던 묶음이 다 정해졌으면 새 묶음이 다 정해질 때까지 이어
    // 쓴다(옛 묶음). 이어 쓰지 않는 옛 사용은 놓을 목록으로 넘긴다(용량은 위에서 잡았다).
    for (usize index = 0; index < row->groups.Size(); ++index) {
        ParticleGroup& old = row->groups[index];
        if (index < groups.Size() && kept[index] != 0) {
            next[index] = Move(old);
            continue;
        }

        ParticleGroupSlots* shown = nullptr;
        if (old.hasPrevious) {
            shown = &old.previous;
        } else if (AreParticleSlotsSettled(old.current)) {
            shown = &old.current;
        }

        const bool carried = shown != nullptr && index < groups.Size();
        if (carried) {
            next[index].previous = Move(*shown);
            next[index].hasPrevious = true;
        }

        if (!(carried && shown == &old.current)) {
            (void)StaleParticleSlots(*row, old.current);
        }

        if (old.hasPrevious && !(carried && shown == &old.previous)) {
            (void)StaleParticleSlots(*row, old.previous);
        }
    }

    row->groups = Move(next);
    PrepareParticleMaterials(*row, component);
    return Result<void>::Success();
}

bool RenderSceneSubsystem::StaleParticleSlots(ParticleRow& row,
                                              ParticleGroupSlots& slots) noexcept {
    bool all = true;
    for (ParticleMaterialSlot& slot : slots.materials) {
        if (slot.used) {
            all = row.staleMaterials.TryPushBack(slot.material).IsOk() && all;
            slot.used = false;
        }
    }

    for (ParticleTextureSlot& slot : slots.textures) {
        if (slot.used) {
            all = row.staleTextures.TryPushBack(slot.texture).IsOk() && all;
            slot.used = false;
        }
    }

    for (ParticleMeshSlot& slot : slots.meshes) {
        if (slot.used) {
            all = row.staleMeshes.TryPushBack(slot.key).IsOk() && all;
            slot.used = false;
        }
    }

    return all;
}

void RenderSceneSubsystem::PrepareParticleSlots(ParticleGroupSlots& slots,
                                                ObjectHandle component) noexcept {
    for (ParticleMaterialSlot& slot : slots.materials) {
        if (slot.failed || slot.material.IsNull()) {
            continue;
        }

        MaterialRenderInfo info;
        if (!connection_->FindMaterial(slot.material, info)) {
            slot.state = ParticleResourceState::Pending;
            continue;
        }

        if (info.state == MaterialRenderState::Failed) {
            // 사용자는 쥐고 있어 고쳐 저장하면 다시 Ready가 된다(메시 section과 같다).
            slot.state = ParticleResourceState::Failed;
            if (!slot.reported) {
                slot.reported = true;
                Log::Warning(LogRenderSceneParticles,
                             "Material {Asset} could not be used for the particles of component "
                             "#{Slot}; they are drawn with the engine default material",
                             LoggedMaterialAsset(slot.material), component.slot);
            }

            continue;
        }

        if (info.state == MaterialRenderState::Ready) {
            slot.state = ParticleResourceState::Ready;
            slot.reported = false;
            continue;
        }

        slot.state = ParticleResourceState::Pending;
    }

    for (ParticleMeshSlot& slot : slots.meshes) {
        if (slot.failed || slot.key.IsNull()) {
            continue;
        }

        MeshRenderInfo info;
        if (!connection_->FindMesh(slot.key, info)) {
            slot.state = ParticleResourceState::Pending;
            continue;
        }

        switch (info.state) {
        case MeshRenderState::Loading:
        case MeshRenderState::Uploading:
            slot.state = ParticleResourceState::Pending;
            break;
        case MeshRenderState::Ready:
            slot.state = ParticleResourceState::Ready;
            break;
        case MeshRenderState::Failed:
            // 캐시가 이미 Warning을 남겼다(겹쳐 남기지 않는다). 고쳐 저장하면 새 판 키다.
            slot.state = ParticleResourceState::Failed;
            break;
        case MeshRenderState::Empty:
            // LOD가 없는 메시다. PU7d가 LOD 범위를 이미 걸렀으므로 쿠킹·에셋이 바뀐 뒤의
            // 어긋남이다(캐시 항목마다 한 번 — PUD464).
            slot.state = ParticleResourceState::Failed;
            if (connection_->ReportEmptyMeshOnce(slot.key)) {
                Log::Warning(LogRenderSceneParticles,
                             "Mesh {Asset} LOD {Lod} has no LODs to draw for the particles of "
                             "component #{Slot}; the particles that use it are not drawn",
                             slot.key.asset, slot.key.lod, component.slot);
            }

            break;
        }
    }
}

void RenderSceneSubsystem::PrepareParticleMaterials(ParticleRow& row,
                                                    ObjectHandle component) noexcept {
    for (ParticleGroup& group : row.groups) {
        PrepareParticleSlots(group.current, component);
        if (!group.hasPrevious) {
            continue;
        }

        PrepareParticleSlots(group.previous, component);
        // 새 칸이 다 정해졌으면 옛 묶음을 놓을 목록으로 넘긴다(다음 받아들여진 packet 뒤에
        // 놓는다). 목록을 늘리지 못하면 다음 Prepare에 다시 한다.
        if (!AreParticleSlotsSettled(group.current)) {
            continue;
        }

        const ParticleGroupSlots& previous = group.previous;
        if (!row.staleMaterials.TryEnsureCapacity(row.staleMaterials.Size() +
                                                  previous.materials.Size()) ||
            !row.staleTextures.TryEnsureCapacity(row.staleTextures.Size() +
                                                 previous.textures.Size()) ||
            !row.staleMeshes.TryEnsureCapacity(row.staleMeshes.Size() + previous.meshes.Size())) {
            continue;
        }

        (void)StaleParticleSlots(row, group.previous);
        group.previous = ParticleGroupSlots(allocator_);
        group.hasPrevious = false;
    }
}

const RenderSceneSubsystem::ParticleGroupSlots&
RenderSceneSubsystem::ShownParticleSlots(const ParticleGroup& group) noexcept {
    return group.hasPrevious ? group.previous : group.current;
}

ParticleGroupState RenderSceneSubsystem::ParticleGroupOf(RenderPrimitiveId primitive,
                                                         uint32 group) const noexcept {
    const ParticleRow* row = FindParticleRow(primitive);
    ParticleGroupState out;
    if (row == nullptr || group >= row->groups.Size()) {
        return out;
    }

    const ParticleGroup& entry = row->groups[group];
    const ParticleGroupSlots& shown = ShownParticleSlots(entry);
    out.showsPrevious = entry.hasPrevious;
    bool pending = false;
    bool failed = false;
    for (const ParticleMaterialSlot& slot : shown.materials) {
        pending = pending || slot.state == ParticleResourceState::Pending;
        failed = failed || slot.state == ParticleResourceState::Failed;
    }

    for (const ParticleMeshSlot& slot : shown.meshes) {
        pending = pending || slot.state == ParticleResourceState::Pending;
        failed = failed || slot.state == ParticleResourceState::Failed;
    }

    out.state = pending  ? ParticleResourceState::Pending
                : failed ? ParticleResourceState::Failed
                         : ParticleResourceState::Ready;
    return out;
}

ParticleMaterialState RenderSceneSubsystem::ParticleMaterialOf(RenderPrimitiveId primitive,
                                                               uint32 group,
                                                               uint32 index) const noexcept {
    const ParticleRow* row = FindParticleRow(primitive);
    if (row == nullptr || group >= row->groups.Size()) {
        return ParticleMaterialState{};
    }

    const ParticleGroupSlots& shown = ShownParticleSlots(row->groups[group]);
    if (index >= shown.materials.Size()) {
        return ParticleMaterialState{};
    }

    const ParticleMaterialSlot& slot = shown.materials[index];
    ParticleMaterialState out;
    out.state = slot.state;
    if (out.state != ParticleResourceState::Ready || slot.material.IsNull()) {
        return out;
    }

    // 머티리얼 추가가 렌더러에 갔거나 이번 packet에 실려야 묶음이 가리킬 수 있다.
    if (!connection_->IsMaterialSendable(slot.material)) {
        out.state = ParticleResourceState::Pending;
        return out;
    }

    out.id = connection_->MaterialIdOf(slot.material);
    return out;
}

bool RenderSceneSubsystem::FindParticleMaterial(RenderPrimitiveId primitive, uint32 group,
                                                uint32 index,
                                                MaterialRenderInfo& out) const noexcept {
    const ParticleRow* row = FindParticleRow(primitive);
    if (row == nullptr || group >= row->groups.Size()) {
        return false;
    }

    // 묶음이 그리는 머티리얼의 정보다(새 묶음이 다 정해지기 전에는 옛 묶음).
    const ParticleGroupSlots& shown = ShownParticleSlots(row->groups[group]);
    if (index >= shown.materials.Size()) {
        return false;
    }

    const ParticleMaterialSlot& slot = shown.materials[index];
    return slot.used && connection_->FindMaterial(slot.material, out);
}

bool RenderSceneSubsystem::FindParticleTexture(RenderPrimitiveId primitive, uint32 group,
                                               AssetId texture,
                                               TextureRenderInfo& out) const noexcept {
    const ParticleRow* row = FindParticleRow(primitive);
    if (texture.IsNull() || row == nullptr || group >= row->groups.Size()) {
        return false;
    }

    const ParticleGroupSlots& shown = ShownParticleSlots(row->groups[group]);
    bool found = false;
    for (const ParticleTextureSlot& slot : shown.textures) {
        if (slot.used && slot.texture == texture) {
            found = true;
            break;
        }
    }

    TextureRenderInfo info;
    if (!found || !connection_->FindTexture(texture, info) ||
        info.state != TextureRenderState::Ready) {
        return false;
    }

    out = info;
    return true;
}

ParticleResourceState RenderSceneSubsystem::ParticleMeshOf(RenderPrimitiveId primitive,
                                                           uint32 group, uint32 index,
                                                           ParticleMeshView& out) const noexcept {
    out = ParticleMeshView{};
    const ParticleRow* row = FindParticleRow(primitive);
    if (row == nullptr || group >= row->groups.Size()) {
        return ParticleResourceState::Pending;
    }

    const ParticleGroupSlots& shown = ShownParticleSlots(row->groups[group]);
    if (index >= shown.meshes.Size()) {
        return ParticleResourceState::Pending;
    }

    const ParticleMeshSlot& slot = shown.meshes[index];
    if (slot.state != ParticleResourceState::Ready || slot.key.IsNull()) {
        return slot.state;
    }

    // 메시 추가가 렌더러에 갔거나 이번 packet에 실려야 묶음이 가리킬 수 있다.
    MeshRenderInfo info;
    if (!slot.used || !connection_->IsMeshSendable(slot.key) ||
        !connection_->FindMesh(slot.key, info) || info.state != MeshRenderState::Ready) {
        return ParticleResourceState::Pending;
    }

    out.id = slot.id;
    out.info = info;
    return ParticleResourceState::Ready;
}

void RenderSceneSubsystem::SetParticleSource(RenderParticleSource* source) noexcept {
    if (buildingParticles_ || (connection_ != nullptr && connection_->IsBuildOpen())) {
        Log::Fatal(LogRenderSceneParticles,
                   "The particle source was changed between BuildFrame and Commit");
    }

    particleSource_ = source;
}

Result<void> RenderSceneSubsystem::BuildParticles(FrameArena& arena,
                                                  Span<const render::ViewDesc> views,
                                                  render::RenderParticleFrame& out) noexcept {
    out = render::RenderParticleFrame{};
    if (particleSource_ == nullptr) {
        return Result<void>::Success();
    }

    buildingParticles_ = true;
    Result<void> built = particleSource_->BuildParticles(arena, views, out);
    buildingParticles_ = false;
    if (!built) {
        out = render::RenderParticleFrame{};
    }

    return built;
}

void RenderSceneSubsystem::ReleaseParticleRow(uint32 index) noexcept {
    ParticleRow* row = particleRows_.Find(index);
    if (row == nullptr) {
        return;
    }

    if (connection_ != nullptr) {
        const auto releaseMaterial = [this](const SceneMaterialRef& material) noexcept {
            if (!releasedParticleMaterials_.TryPushBack(material)) {
                connection_->UnuseMaterial(material, MaterialUserKind::Unmeasured);
            }
        };
        const auto releaseTexture = [this](AssetId texture) noexcept {
            if (!releasedTextures_.TryPushBack(texture)) {
                connection_->UnuseTexture(texture);
            }
        };
        const auto releaseMesh = [this](const RenderMeshKey& mesh) noexcept {
            if (!releasedMeshes_.TryPushBack(mesh)) {
                connection_->UnuseMesh(mesh);
            }
        };
        const auto releaseSlots = [&](const ParticleGroupSlots& slots) noexcept {
            for (const ParticleMaterialSlot& slot : slots.materials) {
                if (slot.used) {
                    releaseMaterial(slot.material);
                }
            }

            for (const ParticleTextureSlot& slot : slots.textures) {
                if (slot.used) {
                    releaseTexture(slot.texture);
                }
            }

            for (const ParticleMeshSlot& slot : slots.meshes) {
                if (slot.used) {
                    releaseMesh(slot.key);
                }
            }
        };
        for (const ParticleGroup& group : row->groups) {
            releaseSlots(group.current);
            if (group.hasPrevious) {
                releaseSlots(group.previous);
            }
        }

        for (const SceneMaterialRef& material : row->staleMaterials) {
            releaseMaterial(material);
        }

        for (const AssetId texture : row->staleTextures) {
            releaseTexture(texture);
        }

        for (const RenderMeshKey& mesh : row->staleMeshes) {
            releaseMesh(mesh);
        }
    }

    (void)particleRows_.Erase(index);
}

void RenderSceneSubsystem::CommitParticleRows(bool accepted) noexcept {
    particleRows_.ForEach([this, accepted](const uint32&, ParticleRow& row) noexcept {
        if (!accepted) {
            row.boundsDirty = row.boundsDirty || row.boundsInFlight;
            row.boundsInFlight = false;
            return;
        }

        row.boundsInFlight = false;
        // 옛 사용은 새 목록을 쓴 packet이 받아들여졌으니 놓는다(놓기는 다음 Prepare — 연결의
        // Unuse는 build 창 밖에서). 목록을 늘리지 못하면 다음 Commit에 다시 한다.
        if (!row.staleMaterials.IsEmpty() &&
            releasedParticleMaterials_.TryEnsureCapacity(releasedParticleMaterials_.Size() +
                                                         row.staleMaterials.Size())) {
            for (const SceneMaterialRef& material : row.staleMaterials) {
                (void)releasedParticleMaterials_.TryPushBack(material);
            }

            row.staleMaterials.Clear();
        }

        if (!row.staleTextures.IsEmpty() &&
            releasedTextures_.TryEnsureCapacity(releasedTextures_.Size() +
                                                row.staleTextures.Size())) {
            for (const AssetId texture : row.staleTextures) {
                (void)releasedTextures_.TryPushBack(texture);
            }

            row.staleTextures.Clear();
        }

        if (!row.staleMeshes.IsEmpty() &&
            releasedMeshes_.TryEnsureCapacity(releasedMeshes_.Size() + row.staleMeshes.Size())) {
            for (const RenderMeshKey& mesh : row.staleMeshes) {
                (void)releasedMeshes_.TryPushBack(mesh);
            }

            row.staleMeshes.Clear();
        }
    });
}

usize RenderSceneSubsystem::ParticleBoundsCapacity() const noexcept {
    usize count = 0;
    particleRows_.ForEach([&count](const uint32&, const ParticleRow& row) noexcept {
        count += row.boundsDirty ? 1u : 0u;
    });
    return count;
}

} // namespace rocks
