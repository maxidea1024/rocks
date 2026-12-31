#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Textures/TextureRenderInfo.h>

// 입자 행(Docs/Design/Renderer 23.7절, Docs/Design/Plume 10.18.3절)의 RenderSceneSubsystem 몫이다.
// 입자 행은 프리미티브 칸을 메시와 함께 쓰고(id·인스턴스·변환·선택·제거), 메시를 기다리지 않는다.
// bounds와 묶음 자원(머티리얼·덮어쓰기 텍스처)은 particleRows_가 가진다.
namespace rocks {

namespace {

inline constexpr LogCategory LogRenderSceneParticles{"WorldIntegration.RenderScene"};

// 렌더러가 Particles 행에 받는 bounds인가다(Renderer RenderScene IsValidLocalBounds와 같다).
bool IsValidParticleBounds(const render::RenderLocalBounds& bounds) noexcept {
    return bounds.center.IsFinite() && bounds.extent.IsFinite() && bounds.extent.x >= 0.0 &&
           bounds.extent.y >= 0.0 && bounds.extent.z >= 0.0 &&
           math::IsFinite(bounds.sphereRadius) && bounds.sphereRadius >= 0.0;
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

Result<void> RenderSceneSubsystem::SetParticleResources(RenderPrimitiveId primitive,
                                                        Span<const SceneMaterialRef> materials,
                                                        Span<const AssetId> textures) noexcept {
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

    // 할당을 모두 먼저 한다. 사용을 잡은 뒤에는 실패하지 않는다.
    Array<ParticleMaterialSlot> nextMaterials(allocator_);
    Array<ParticleTextureSlot> nextTextures(allocator_);
    if (auto reserved = nextMaterials.TryResize(materials.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = nextTextures.TryResize(textures.Size()); !reserved) {
        return reserved;
    }

    // 옛 칸마다 머티리얼과 바꾸기 전 머티리얼, 둘까지 놓는다.
    if (auto reserved = row->staleMaterials.TryEnsureCapacity(row->staleMaterials.Size() +
                                                              row->materials.Size() * 2);
        !reserved) {
        return reserved;
    }

    if (auto reserved =
            row->staleTextures.TryEnsureCapacity(row->staleTextures.Size() + row->textures.Size());
        !reserved) {
        return reserved;
    }

    for (usize slot = 0; slot < materials.Size(); ++slot) {
        ParticleMaterialSlot& next = nextMaterials[slot];
        next.material = materials[slot];
        if (next.material.IsNull()) {
            next.state = ParticleResourceState::Ready;
            continue;
        }

        auto used = connection_->UseMaterial(next.material, MaterialUserKind::Unmeasured);
        if (!used) {
            Log::Warning(LogRenderSceneParticles,
                         "Material {Asset} could not be requested for the particles of component "
                         "#{Slot} ({Error}); they are drawn with the engine default material",
                         LoggedMaterialAsset(next.material),
                         primitives_[primitive.slot.index].component.slot,
                         ErrorCodeName(used.Error()));
            next.failed = true;
            next.reported = true;
            next.state = ParticleResourceState::Failed;
            continue;
        }

        next.used = true;
    }

    for (usize slot = 0; slot < textures.Size(); ++slot) {
        ParticleTextureSlot& next = nextTextures[slot];
        next.texture = textures[slot];
        if (next.texture.IsNull()) {
            continue;
        }

        auto used = connection_->UseTexture(next.texture);
        if (!used) {
            Log::Warning(LogRenderSceneParticles,
                         "Texture {Asset} could not be requested for the particles of component "
                         "#{Slot} ({Error}); its material parameter keeps the default texture",
                         next.texture, primitives_[primitive.slot.index].component.slot,
                         ErrorCodeName(used.Error()));
            continue;
        }

        next.used = true;
    }

    // 칸마다 지금 묶음이 쓰는 머티리얼(Ready인 머티리얼, 아니면 바꾸기 전 머티리얼)을 새 칸이
    // 준비될 때까지 이어 쓴다. 이어 쓰지 않는 옛 사용은 놓을 목록으로 넘긴다.
    for (usize slot = 0; slot < row->materials.Size(); ++slot) {
        const ParticleMaterialSlot& old = row->materials[slot];
        const SceneMaterialRef* shown = nullptr;
        if (old.used && old.state == ParticleResourceState::Ready) {
            shown = &old.material;
        } else if (old.hasPrevious) {
            shown = &old.previous;
        }

        ParticleMaterialSlot* next = slot < nextMaterials.Size() ? &nextMaterials[slot] : nullptr;
        const bool carried =
            shown != nullptr && next != nullptr && next->used && !(*shown == next->material);
        if (carried) {
            next->previous = *shown;
            next->hasPrevious = true;
        }

        if (old.used && !(carried && shown == &old.material)) {
            (void)row->staleMaterials.TryPushBack(old.material);
        }

        if (old.hasPrevious && !(carried && shown == &old.previous)) {
            (void)row->staleMaterials.TryPushBack(old.previous);
        }
    }

    for (const ParticleTextureSlot& old : row->textures) {
        if (old.used) {
            (void)row->staleTextures.TryPushBack(old.texture);
        }
    }

    row->materials = Move(nextMaterials);
    row->textures = Move(nextTextures);
    PrepareParticleMaterials(*row, primitives_[primitive.slot.index].component);
    return Result<void>::Success();
}

void RenderSceneSubsystem::PrepareParticleMaterials(ParticleRow& row,
                                                    ObjectHandle component) noexcept {
    for (ParticleMaterialSlot& slot : row.materials) {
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

    // 새 머티리얼이 정해졌으면 바꾸기 전 머티리얼을 놓을 목록으로 넘긴다(다음 받아들여진 packet
    // 뒤에 놓는다). 목록을 늘리지 못하면 다음 Prepare에 다시 한다.
    for (ParticleMaterialSlot& slot : row.materials) {
        if (slot.hasPrevious && slot.state != ParticleResourceState::Pending &&
            row.staleMaterials.TryPushBack(slot.previous)) {
            slot.previous = SceneMaterialRef{};
            slot.hasPrevious = false;
        }
    }
}

ParticleMaterialState RenderSceneSubsystem::ParticleMaterialOf(RenderPrimitiveId primitive,
                                                               uint32 index) const noexcept {
    const ParticleRow* row = FindParticleRow(primitive);
    if (row == nullptr || index >= row->materials.Size()) {
        return ParticleMaterialState{};
    }

    const ParticleMaterialSlot& slot = row->materials[index];
    ParticleMaterialState out;
    out.state = slot.state;
    const SceneMaterialRef* material = &slot.material;
    if (slot.state == ParticleResourceState::Pending && slot.hasPrevious) {
        // 새 머티리얼을 기다리는 동안 바꾸기 전 머티리얼로 그린다(그것도 Ready일 때만).
        MaterialRenderInfo info;
        if (!connection_->FindMaterial(slot.previous, info) ||
            info.state != MaterialRenderState::Ready) {
            return out;
        }

        out.state = ParticleResourceState::Ready;
        material = &slot.previous;
    }

    if (out.state != ParticleResourceState::Ready || material->IsNull()) {
        return out;
    }

    // 머티리얼 추가가 렌더러에 갔거나 이번 packet에 실려야 묶음이 가리킬 수 있다.
    if (!connection_->IsMaterialSendable(*material)) {
        out.state = ParticleResourceState::Pending;
        return out;
    }

    out.id = connection_->MaterialIdOf(*material);
    return out;
}

bool RenderSceneSubsystem::FindParticleMaterial(RenderPrimitiveId primitive, uint32 index,
                                                MaterialRenderInfo& out) const noexcept {
    const ParticleRow* row = FindParticleRow(primitive);
    if (row == nullptr || index >= row->materials.Size()) {
        return false;
    }

    // 묶음이 그리는 머티리얼의 정보다(새 머티리얼을 기다리는 동안은 바꾸기 전 머티리얼).
    const ParticleMaterialSlot& slot = row->materials[index];
    if (slot.state == ParticleResourceState::Pending && slot.hasPrevious) {
        return connection_->FindMaterial(slot.previous, out);
    }

    return slot.used && connection_->FindMaterial(slot.material, out);
}

bool RenderSceneSubsystem::FindParticleTexture(RenderPrimitiveId primitive, uint32 index,
                                               TextureRenderInfo& out) const noexcept {
    const ParticleRow* row = FindParticleRow(primitive);
    if (row == nullptr || index >= row->textures.Size() || !row->textures[index].used) {
        return false;
    }

    TextureRenderInfo info;
    if (!connection_->FindTexture(row->textures[index].texture, info) ||
        info.state != TextureRenderState::Ready) {
        return false;
    }

    out = info;
    return true;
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
        for (const ParticleMaterialSlot& slot : row->materials) {
            if (slot.used) {
                releaseMaterial(slot.material);
            }

            if (slot.hasPrevious) {
                releaseMaterial(slot.previous);
            }
        }

        for (const SceneMaterialRef& material : row->staleMaterials) {
            releaseMaterial(material);
        }

        for (const ParticleTextureSlot& slot : row->textures) {
            if (slot.used) {
                releaseTexture(slot.texture);
            }
        }

        for (const AssetId texture : row->staleTextures) {
            releaseTexture(texture);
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
