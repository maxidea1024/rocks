#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include "TerrainTargetPlan.h"
#include "TerrainTextureEdits.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/DeviceTypes.h>
#include <Material/EngineMaterialIds.h>
#include <RenderData/RenderTerrainDesc.h>
#include <WorldIntegration/Components/MeshComponent.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>

// 지형 렌더 장면 접점(Docs/Design/Renderer 45.2.1절 TNR1)의 RenderSceneSubsystem 몫이다. 정적 메시
// 프리미티브와 같은 머티리얼 대기·packet 받아들임 규칙을 쓴다.
namespace rocks {

namespace {

inline constexpr LogCategory LogRenderSceneTerrain{"WorldIntegration.RenderScene"};

// 지형 삽입 텍스처의 texel byte다(BGRA8 — Terrain 2.2절 7).
constexpr uint32 TerrainTexelBytes = 4;

uint64 TerrainTextureKey(SlotHandle slot) noexcept {
    return (static_cast<uint64>(slot.index) << 32) | slot.generation;
}

uint32 TerrainMipExtent(uint32 extent, uint32 mip) noexcept {
    const uint32 value = extent >> mip;
    return value == 0 ? 1u : value;
}

// 두 값이 같은 heightmap의 같은 영역을 읽는지다.
bool TerrainSameHeightmapArea(const render::TerrainRenderDesc& left,
                              const render::TerrainRenderDesc& right) noexcept {
    return left.heightmap.slot == right.heightmap.slot &&
           left.heightmapScaleBias.z == right.heightmapScaleBias.z &&
           left.heightmapScaleBias.w == right.heightmapScaleBias.w &&
           left.numSubsections == right.numSubsections &&
           left.subsectionSizeQuads == right.subsectionSizeQuads;
}

bool IsListed(const Array<AssetId>& assets, AssetId asset) noexcept {
    for (const AssetId listed : assets) {
        if (!asset.IsNull() && listed == asset) {
            return true;
        }
    }

    return false;
}

template <class T>
Result<Span<const T>> TerrainCopyToArena(FrameArena& arena, Span<const T> source) noexcept {
    if (source.IsEmpty()) {
        return Result<Span<const T>>::Success(Span<const T>{});
    }

    auto copied = arena.TryNewArray<T>(source.Size());
    if (!copied) {
        return Result<Span<const T>>::Failure(copied.Error());
    }

    for (usize index = 0; index < source.Size(); ++index) {
        copied.Value()[index] = source[index];
    }

    return Result<Span<const T>>::Success(Span<const T>(copied.Value().Data(), source.Size()));
}

} // namespace

// --- 삽입 텍스처 ---

Result<SlotHandle> RenderSceneSubsystem::AddTexture(const render::TerrainTextureDesc& desc,
                                                    Span<const uint8> pixels) noexcept {
    if (connection_ == nullptr) {
        return Result<SlotHandle>::Success(SlotHandle{});
    }

    if (connection_->IsBuildOpen()) {
        Log::Fatal(LogRenderSceneTerrain,
                   "A terrain texture was added between BuildFrame and Commit");
    }

    graphics::TextureDesc texture;
    texture.dimension = graphics::TextureDimension::Texture2D;
    texture.width = desc.width;
    texture.height = desc.height;
    texture.mipLevels = desc.mipCount;
    texture.format = graphics::PixelFormat::BGRA8Unorm;
    texture.usage = graphics::TextureUsage::Sampled;
    // 셰이더는 지형 전용 샘플러로 읽는다(45.2.3절) — 텍스처 샘플러는 Clamp로 둔다(Terrain 9.4절).
    texture.sampler.addressU = graphics::AddressMode::Clamp;
    texture.sampler.addressV = graphics::AddressMode::Clamp;
    texture.sampler.addressW = graphics::AddressMode::Clamp;
    if (desc.width == 0 || desc.height == 0 || desc.mipCount == 0 ||
        desc.mipCount > graphics::TextureFullMipCount(texture) ||
        pixels.Size() != graphics::TextureDataBytes(texture)) {
        return Result<SlotHandle>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = terrainTextures_.Reserve(terrainTextures_.Count() + 1); !reserved) {
        return Result<SlotHandle>::Failure(reserved.Error());
    }

    // 살아 있는 텍스처를 모두 회수할 자리를 미리 둔다(RemoveTexture는 실패할 수 없다 — 렌더러가
    // 쓰는 텍스처를 앞당겨 회수하면 안 된다).
    if (auto reserved = terrainTextureRetires_.TryEnsureCapacity(terrainTextureRetires_.Size() +
                                                                 terrainTextures_.Count() + 1);
        !reserved) {
        return Result<SlotHandle>::Failure(reserved.Error());
    }

    auto created = connection_->CreateLaneTexture(texture, pixels);
    if (!created) {
        return Result<SlotHandle>::Failure(created.Error());
    }

    const TerrainTexture entry{created.Value(), desc.width, desc.height, desc.mipCount};
    // 용량을 확보했으므로 넣기는 실패하지 않는다.
    (void)terrainTextures_.Insert(TerrainTextureKey(created.Value().slot), entry);
    return Result<SlotHandle>::Success(created.Value().slot);
}

void RenderSceneSubsystem::RemoveTexture(SlotHandle texture) noexcept {
    TerrainTexture* entry =
        texture.IsNull() ? nullptr : terrainTextures_.Find(TerrainTextureKey(texture));
    if (entry == nullptr) {
        return;
    }

    if (connection_ != nullptr && connection_->IsBuildOpen()) {
        Log::Fatal(LogRenderSceneTerrain,
                   "A terrain texture was removed between BuildFrame and Commit");
    }

    // 다음에 받아들여진 packet 뒤 회수한다(그 텍스처를 가리키던 값의 제거·교체가 먼저 간다). 자리는
    // AddTexture가 두었다.
    (void)terrainTextureRetires_.TryPushBack(entry->handle);
    (void)terrainTextures_.Erase(TerrainTextureKey(texture));
}

Result<void> RenderSceneSubsystem::UpdateTextureRegion(SlotHandle texture, uint32 mipLevel,
                                                       uint32 x, uint32 y, uint32 width,
                                                       uint32 height,
                                                       Span<const uint8> pixels) noexcept {
    if (connection_ == nullptr) {
        return Result<void>::Success();
    }

    TerrainTexture* entry =
        texture.IsNull() ? nullptr : terrainTextures_.Find(TerrainTextureKey(texture));
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (connection_->IsBuildOpen()) {
        Log::Fatal(LogRenderSceneTerrain,
                   "A terrain texture was updated between BuildFrame and Commit");
    }

    if (mipLevel >= entry->mipCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 mipWidth = TerrainMipExtent(entry->width, mipLevel);
    const uint32 mipHeight = TerrainMipExtent(entry->height, mipLevel);
    const uint64 rowBytes = uint64{width} * TerrainTexelBytes;
    if (width == 0 || height == 0 || x >= mipWidth || y >= mipHeight || width > mipWidth - x ||
        height > mipHeight - y || pixels.Size() != rowBytes * height) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto updated = connection_->UpdateLaneTextureRegion(
            entry->handle, mipLevel, graphics::TextureRegion2D{x, y, width, height}, rowBytes,
            pixels);
        !updated) {
        return updated;
    }

    ++terrainTextureSerial_;
    // 내용 revision을 올리고 바뀐 texel을 읽는 살아 있는 component만 값 교체로 다시 보낸다(그림자
    // 캐시 서명·voxel 바뀜 추적이 읽는다 — Renderer 45.2.12절. 같은 텍스처를 여러 component가
    // 나누므로 한 component의 갱신이 이웃의 캐시를 버리지 않는다).
    ++entry->revision;
    const TerrainTextureEdit edit{
        IntVec2(static_cast<int32>(entry->width), static_cast<int32>(entry->height)),
        mipLevel,
        x,
        y,
        width,
        height};
    for (TerrainEntry& component : terrains_) {
        if (!component.live) {
            continue;
        }

        if (component.desc.heightmap.slot == texture &&
            TerrainAreaReads(component.desc, component.desc.heightmapScaleBias, edit)) {
            component.desc.heightmapRevision = entry->revision;
            AddVirtualTextureEdit(component, component.desc.heightmapScaleBias, edit, true);
            MarkTerrainDirty(component);
        }

        // weight만 바뀌면 화면은 머티리얼이 새 텍스처를 읽어 바뀌고, 마스크 그림자와 카드는
        // 머티리얼의 텍스처 내용 번호로 안다. 여기서는 구멍을 읽는 거리장과 카드, 가상 텍스처의
        // 페이지에 쓰는 component만 다시 보낸다.
        const bool readsHoles = component.desc.holeWeightmap.slot == texture;
        const bool readsWeights = !component.virtualTextures.IsEmpty() && component.addSent &&
                                  component.weightmaps.Contains(render::RenderTextureRef{texture});
        if ((readsHoles || readsWeights) &&
            TerrainAreaReads(component.desc, component.desc.weightmapScaleBias, edit)) {
            component.desc.holeRevision =
                readsHoles ? entry->revision : component.desc.holeRevision;
            if (readsWeights) {
                AddVirtualTextureEdit(component, component.desc.weightmapScaleBias, edit, false);
            }

            const bool hasOtherChange =
                readsHoles || (component.dirty && !component.onlyVirtualTextureEdit);
            MarkTerrainDirty(component);
            component.onlyVirtualTextureEdit = !hasOtherChange;
        }
    }

    return Result<void>::Success();
}

void RenderSceneSubsystem::CopyCustomPrimitiveData(TerrainEntry& entry,
                                                   Span<const float> values) noexcept {
    const Span<const float> kept =
        values.Left(math::Min(values.Size(), usize{render::RenderMaxCustomPrimitiveData}));
    for (usize index = 0; index < kept.Size(); ++index) {
        entry.customPrimitiveData[index] = kept[index];
    }

    entry.customPrimitiveDataCount = static_cast<uint32>(kept.Size());
}

Result<void> RenderSceneSubsystem::SetCustomPrimitiveData(SlotHandle component,
                                                          Span<const float> values) noexcept {
    if (connection_ == nullptr) {
        return Result<void>::Success();
    }

    TerrainEntry* entry = FindTerrain(component);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (connection_->IsBuildOpen()) {
        Log::Fatal(LogRenderSceneTerrain,
                   "Terrain custom primitive data was set between BuildFrame and Commit");
    }

    CopyCustomPrimitiveData(*entry, values);
    entry->customPrimitiveDataDirty = entry->addSent;
    return Result<void>::Success();
}

void RenderSceneSubsystem::MarkTerrainDirty(TerrainEntry& entry) noexcept {
    entry.dirty = true;
    entry.onlyVirtualTextureEdit = false;
    entry.waitFrames = 0;
    entry.waitReported = false;
}

void RenderSceneSubsystem::AddVirtualTextureEdit(TerrainEntry& entry, const Vec4& scaleBias,
                                                 const TerrainTextureEdit& edit,
                                                 bool movesSurface) noexcept {
    // 추가는 component 전체를 그린다.
    if (!entry.virtualTextures.IsEmpty() && entry.addSent) {
        AddTerrainTextureEdit(entry.desc, scaleBias, edit, movesSurface, entry.virtualTextureEdit);
    }
}

// --- render target에 그리기 ---

Result<void> RenderSceneSubsystem::DrawToTarget(const SceneTerrainTarget& wanted) noexcept {
    if (connection_ == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (connection_->IsBuildOpen()) {
        Log::Fatal(LogRenderSceneTerrain,
                   "A terrain was drawn to a render target between BuildFrame and Commit");
    }

    auto target = renderTargets_.WriteTarget(wanted.target);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    Array<render::RenderHandle> textures(allocator_);
    if (auto reserved = textures.TryEnsureCapacity(wanted.sources.Size()); !reserved) {
        return reserved;
    }

    for (const SceneTerrainTargetSource& source : wanted.sources) {
        render::RenderHandle handle;
        if (!source.texture.IsNull()) {
            const TerrainTexture* entry = terrainTextures_.Find(TerrainTextureKey(source.texture));
            if (entry == nullptr) {
                return Result<void>::Failure(ErrorCode::StaleHandle);
            }

            handle = entry->handle;
        }

        // 자리는 위에서 두었다.
        (void)textures.TryPushBack(handle);
    }

    render::TerrainTargetDrawing drawing(allocator_);
    if (auto planned = PlanTerrainTarget(wanted, target.Value(), textures.View(), drawing);
        !planned) {
        return planned;
    }

    if (auto posted = connection_->DrawTerrainTarget(Move(drawing)); !posted) {
        return posted;
    }

    return renderTargets_.FinishWrite(wanted.target);
}

// --- component ---

const RenderSceneSubsystem::TerrainEntry*
RenderSceneSubsystem::FindTerrain(SlotHandle component) const noexcept {
    if (component.IsNull() || component.index >= terrains_.Size()) {
        return nullptr;
    }

    const TerrainEntry& entry = terrains_[component.index];
    return entry.live && entry.generation == component.generation ? &entry : nullptr;
}

RenderSceneSubsystem::TerrainEntry*
RenderSceneSubsystem::FindTerrain(SlotHandle component) noexcept {
    return const_cast<TerrainEntry*>(
        static_cast<const RenderSceneSubsystem*>(this)->FindTerrain(component));
}

bool RenderSceneSubsystem::IsKnownTerrainMaterial(const SceneMaterialRef& material) const noexcept {
    return !material.IsRuntime() || runtimeMaterials_.Find(material.runtime) != nullptr;
}

bool RenderSceneSubsystem::AreSameMaterials(Span<const SceneMaterialRef> left,
                                            Span<const SceneMaterialRef> right) noexcept {
    bool same = left.Size() == right.Size();
    for (usize index = 0; same && index < left.Size(); ++index) {
        same = left[index] == right[index];
    }

    return same;
}

Result<void>
RenderSceneSubsystem::SetTerrainValues(TerrainEntry& entry, const render::TerrainRenderDesc& desc,
                                       Span<const SceneMaterialRef> materials) noexcept {
    // 렌더 머티리얼 id는 구현이 채운다(desc.materials는 무시한다 — 45.2.1절).
    if (materials.IsEmpty() || desc.lodToMaterial.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const uint8 index : desc.lodToMaterial) {
        if (index >= materials.Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    bool allKnown = true;
    for (const SceneMaterialRef& material : materials) {
        allKnown = allKnown && IsKnownTerrainMaterial(material);
    }

    if (!allKnown) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // heightmap 크기·내용 revision은 삽입 텍스처 등록부 값이다(Renderer 45.2.9절 — 렌더러 CPU에는
    // 텍스처 테이블이 없다. 공급자 값은 무시한다). 등록부에 없는 heightmap은 받지 않는다.
    const TerrainTexture* heightmap =
        desc.heightmap.IsNull() ? nullptr
                                : terrainTextures_.Find(TerrainTextureKey(desc.heightmap.slot));
    if (heightmap == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 구멍 텍스처도 등록부의 것이어야 한다.
    const TerrainTexture* holes =
        desc.holeWeightmap.IsNull()
            ? nullptr
            : terrainTextures_.Find(TerrainTextureKey(desc.holeWeightmap.slot));
    if (holes == nullptr && !desc.holeWeightmap.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 사본 용량을 먼저 모두 확보한다(실패하면 항목은 그대로다).
    Result<void> reserved = Result<void>::Success();
    const auto ensure = [&reserved](auto& values, usize capacity) noexcept {
        if (reserved) {
            reserved = values.TryEnsureCapacity(capacity);
        }
    };
    ensure(entry.lodToMaterial, desc.lodToMaterial.Size());
    ensure(entry.mipToMipMaxDeltas, desc.mipToMipMaxDeltas.Size());
    ensure(entry.heightBlocks, desc.heightBlocks.Size());
    ensure(entry.weightmaps, desc.weightmaps.Size());
    ensure(entry.virtualTextures, desc.virtualTexture.textures.Size());
    ensure(entry.materials, materials.Size());
    ensure(entry.materialIds, materials.Size());
    ensure(entry.sentMaterials, materials.Size());
    ensure(entry.staleMaterials, entry.materials.Size());
    if (!reserved) {
        return reserved;
    }

    // 아직 렌더러에 가지 않은 보낼 머티리얼의 사용자는 새 머티리얼을 잡은 뒤 놓는다(PrepareTerrain
    // — 같은 머티리얼이 사용자 0을 지나 적재가 취소되지 않는다). 렌더러가 가진 것은 sent 쪽이다.
    if (entry.materialsUsed) {
        entry.staleMaterials.Clear();
        (void)entry.staleMaterials.TryAppend(entry.materials.View());
        entry.staleUsed = true;
        entry.materialsUsed = false;
    }

    entry.textures.moved = true;
    entry.nextTextures.moved = true;
    entry.pageTextures.moved = true;
    if (!AreSameMaterials(entry.materials.View(), materials)) {
        entry.textures.usesDirty = true;
        entry.nextTextures.usesDirty = true;
        entry.pageTextures.usesDirty = true;
    }

    entry.lodToMaterial.Clear();
    entry.mipToMipMaxDeltas.Clear();
    entry.heightBlocks.Clear();
    entry.weightmaps.Clear();
    entry.virtualTextures.Clear();
    entry.materials.Clear();
    entry.materialIds.Clear();
    (void)entry.lodToMaterial.TryAppend(desc.lodToMaterial);
    (void)entry.mipToMipMaxDeltas.TryAppend(desc.mipToMipMaxDeltas);
    (void)entry.heightBlocks.TryAppend(desc.heightBlocks);
    (void)entry.weightmaps.TryAppend(desc.weightmaps);
    (void)entry.virtualTextures.TryAppend(desc.virtualTexture.textures);
    (void)entry.materials.TryAppend(materials);
    // 같은 영역을 그대로 읽는 값 교체는 내용 번호를 지킨다(이웃 component의 갱신이 올린 텍스처
    // revision을 받지 않는다). 새 component와 영역이 바뀐 component는 텍스처 revision에서 시작한다.
    const bool keepsArea = entry.live && TerrainSameHeightmapArea(entry.desc, desc);
    const uint32 heightmapRevision = keepsArea ? entry.desc.heightmapRevision : heightmap->revision;
    const bool keepsHoles = entry.live && entry.desc.holeWeightmap == desc.holeWeightmap;
    const uint32 holeRevision =
        keepsHoles ? entry.desc.holeRevision : (holes != nullptr ? holes->revision : 0);
    // 칸이나 heightmap이 바뀌면 렌더러가 component 전체를 다시 그린다. 모아 둔 정점 번호는 새 칸의
    // 것이 아니다.
    if (!keepsArea || entry.virtualTextures.IsEmpty()) {
        entry.virtualTextureEdit = render::RenderTerrainVirtualTextureEdit{};
    }

    entry.desc = desc;
    entry.desc.lodToMaterial = {};
    entry.desc.mipToMipMaxDeltas = {};
    entry.desc.heightBlocks = {};
    entry.desc.weightmaps = {};
    entry.desc.virtualTexture.textures = {};
    entry.desc.customPrimitiveData = {};
    CopyCustomPrimitiveData(entry, desc.customPrimitiveData);
    entry.desc.virtualTextureEdit = render::RenderTerrainVirtualTextureEdit{};
    entry.desc.heightmapSize =
        IntVec2{static_cast<int32>(heightmap->width), static_cast<int32>(heightmap->height)};
    entry.desc.heightmapRevision = heightmapRevision;
    entry.desc.holeRevision = holeRevision;
    ++entry.valueSerial;
    MarkTerrainDirty(entry);
    return Result<void>::Success();
}

Result<SlotHandle>
RenderSceneSubsystem::AddComponent(ObjectHandle owner, const render::TerrainRenderDesc& desc,
                                   Span<const SceneMaterialRef> materials) noexcept {
    if (connection_ == nullptr) {
        return Result<SlotHandle>::Success(SlotHandle{});
    }

    if (connection_->IsBuildOpen()) {
        Log::Fatal(LogRenderSceneTerrain,
                   "A terrain component was added between BuildFrame and Commit");
    }

    uint32 index = 0;
    if (!freeTerrains_.IsEmpty()) {
        index = freeTerrains_[freeTerrains_.Size() - 1];
    } else {
        if (terrains_.Size() >= render::RenderIdIndexLimit) {
            return Result<SlotHandle>::Failure(ErrorCode::CapacityExceeded);
        }

        if (auto reserved = terrains_.TryEnsureCapacity(terrains_.Size() + 1); !reserved) {
            return Result<SlotHandle>::Failure(reserved.Error());
        }

        if (auto reserved = freeTerrains_.TryEnsureCapacity(terrains_.Size() + 1); !reserved) {
            return Result<SlotHandle>::Failure(reserved.Error());
        }

        (void)terrains_.TryPushBack(TerrainEntry(allocator_));
        index = static_cast<uint32>(terrains_.Size() - 1);
        // 새 자리는 빈 자리 목록 끝에 둔다(값 설정이 실패해도 새지 않는다 — 아래에서 꺼낸다).
        (void)freeTerrains_.TryPushBack(index);
    }

    TerrainEntry& entry = terrains_[index];
    if (auto set = SetTerrainValues(entry, desc, materials); !set) {
        return Result<SlotHandle>::Failure(set.Error());
    }

    if (!freeTerrains_.IsEmpty() && freeTerrains_[freeTerrains_.Size() - 1] == index) {
        (void)freeTerrains_.TryPopBack();
    }

    // 렌더러 id generation은 제거된 것보다 커야 한다(같은 packet의 제거 → 추가 — 23.4절).
    ++entry.generation;
    entry.live = true;
    entry.owner = owner;
    entry.selectionSent = 0;
    entry.selectionInFlight = 0;
    entry.selectionLoaded = false;
    entry.customPrimitiveDataDirty = false;
    entry.customPrimitiveDataInFlight = false;
    entry.addSent = false;
    entry.inFlight = false;
    return Result<SlotHandle>::Success(SlotHandle{index, entry.generation});
}

Result<void>
RenderSceneSubsystem::UpdateComponent(SlotHandle component, const render::TerrainRenderDesc& desc,
                                      Span<const SceneMaterialRef> materials) noexcept {
    if (connection_ == nullptr) {
        return Result<void>::Success();
    }

    TerrainEntry* entry = FindTerrain(component);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (connection_->IsBuildOpen()) {
        Log::Fatal(LogRenderSceneTerrain,
                   "A terrain component was updated between BuildFrame and Commit");
    }

    return SetTerrainValues(*entry, desc, materials);
}

Result<void>
RenderSceneSubsystem::SetEditorDisplay(SlotHandle component,
                                       Span<const SceneMaterialRef> baseMaterials,
                                       Span<const SceneTerrainOverlay> overlays) noexcept {
    if (connection_ == nullptr) {
        return Result<void>::Success();
    }

    if (FindTerrain(component) == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (connection_->IsBuildOpen()) {
        Log::Fatal(LogRenderSceneTerrain,
                   "A terrain editor display was set between BuildFrame and Commit");
    }

    bool allKnown = true;
    for (const SceneMaterialRef& material : baseMaterials) {
        allKnown = allKnown && IsKnownTerrainMaterial(material);
    }

    for (const SceneTerrainOverlay& overlay : overlays) {
        allKnown = allKnown && IsKnownTerrainMaterial(overlay.material);
    }

    if (!allKnown) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return terrainEditorDisplays_.Set(component, baseMaterials, overlays, *connection_);
}

Result<void> RenderSceneSubsystem::SetPolyteMesh(SlotHandle component, ObjectHandle mesh) noexcept {
    if (connection_ == nullptr) {
        return Result<void>::Success();
    }

    TerrainEntry* entry = FindTerrain(component);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (connection_->IsBuildOpen()) {
        Log::Fatal(LogRenderSceneTerrain,
                   "A terrain Polyte mesh was set between BuildFrame and Commit");
    }

    return terrainPolyteLinks_.Set(entry->polyte, mesh);
}

render::RenderInstanceId RenderSceneSubsystem::PacketInstanceOf(ObjectHandle component) noexcept {
    RenderPrimitiveId id;
    if (world_ != nullptr) {
        // 사라진 component는 찾지 못하고 id가 null로 남는다.
        (void)world_->With<MeshComponent>(component, [&id](const MeshComponent& mesh) noexcept {
            id.slot = mesh.RenderPrimitiveSlot();
        });
    }

    const Primitive* primitive = Find(id);
    const Primitive* drawn = primitive != nullptr ? PacketPrimitive(*primitive) : nullptr;
    return drawn != nullptr && !HasFailedMaterial(*drawn) ? drawn->instance
                                                          : render::RenderInstanceId{};
}

void RenderSceneSubsystem::RemoveComponent(SlotHandle component) noexcept {
    TerrainEntry* entry = connection_ != nullptr ? FindTerrain(component) : nullptr;
    if (entry == nullptr) {
        return;
    }

    if (connection_->IsBuildOpen()) {
        Log::Fatal(LogRenderSceneTerrain,
                   "A terrain component was removed between BuildFrame and Commit");
    }

    if (entry->addSent && !terrainRemoves_.TryPushBack(render::RenderTerrainId{component})) {
        // 제거를 잃으면 렌더러에 component가 남는다 — 계약을 지킬 수 없다.
        Log::Fatal(LogRenderSceneTerrain, "Render scene could not queue a terrain removal");
    }

    // 머티리얼은 바로 놓는다(연결이 머티리얼 제거를 이 제거와 같거나 뒤 packet에 싣는다 — 렌더러는
    // 지형 제거를 머티리얼 제거보다 먼저 적용한다).
    ReleaseTerrainMaterials(*entry);
    terrainEditorDisplays_.Remove(component, *connection_);
    terrainPolyteLinks_.Remove(entry->polyte);
    entry->live = false;
    entry->addSent = false;
    entry->dirty = false;
    // 자리는 바로 다시 쓴다(freeTerrains_ 용량은 자리 수만큼 확보했다).
    (void)freeTerrains_.TryPushBack(component.index);
}

uint32 RenderSceneSubsystem::LiveTerrainComponents() const noexcept {
    uint32 count = 0;
    for (const TerrainEntry& entry : terrains_) {
        count += entry.live ? 1u : 0u;
    }

    return count;
}

void RenderSceneSubsystem::ReleaseStaleTerrainMaterials(TerrainEntry& entry) noexcept {
    if (!entry.staleUsed || connection_ == nullptr) {
        return;
    }

    for (const SceneMaterialRef& material : entry.staleMaterials) {
        connection_->UnuseMaterial(material, MaterialUserKind::Measured);
    }

    entry.staleMaterials.Clear();
    entry.staleUsed = false;
}

void RenderSceneSubsystem::ReleaseTerrainMaterials(TerrainEntry& entry) noexcept {
    if (connection_ == nullptr) {
        return;
    }

    ReleaseTextureUser(entry.textures);
    ReleaseTextureUser(entry.nextTextures);
    ReleaseTextureUser(entry.pageTextures);
    entry.awaitsTextures = false;
    entry.textureWaitFrames = 0;
    ReleaseStaleTerrainMaterials(entry);

    if (entry.materialsUsed) {
        for (const SceneMaterialRef& material : entry.materials) {
            connection_->UnuseMaterial(material, MaterialUserKind::Measured);
        }

        entry.materialsUsed = false;
    }

    if (entry.sentUsed) {
        for (const SceneMaterialRef& material : entry.sentMaterials) {
            connection_->UnuseMaterial(material, MaterialUserKind::Measured);
        }

        entry.sentUsed = false;
    }
}

bool RenderSceneSubsystem::PrepareTerrain(TerrainEntry& entry) noexcept {
    ++entry.waitFrames;
    const auto use = [&](const SceneMaterialRef& material, render::RenderMaterialId& out) noexcept {
        auto used = connection_->UseMaterial(material, MaterialUserKind::Measured);
        if (!used) {
            Log::Warning(LogRenderSceneTerrain,
                         "Material {Asset} could not be requested for terrain rendering ({Error}); "
                         "the terrain is drawn with the engine default material",
                         LoggedMaterialAsset(material), ErrorCodeName(used.Error()));
            return false;
        }

        out = used.Value();
        return true;
    };
    if (!entry.materialsUsed) {
        // 용량은 SetTerrainValues가 확보했다.
        (void)entry.materialIds.TryResize(entry.materials.Size());
        for (usize index = 0; index < entry.materials.Size(); ++index) {
            entry.materialIds[index] = render::RenderMaterialId{};
            if (!use(entry.materials[index], entry.materialIds[index])) {
                entry.materials[index] = SceneMaterialRef{};
            }
        }

        entry.materialsUsed = true;
        ReleaseStaleTerrainMaterials(entry);
    }

    // 실패한 머티리얼은 id를 비운다(렌더러가 엔진 기본 머티리얼로 그린다 — 정적 메시와 같다).
    // 사용자는 쥐고 있어 고쳐 저장하면 RefreshFailedTerrain이 다시 보낸다.
    bool ready = true;
    const auto settle = [&](const SceneMaterialRef& material,
                            render::RenderMaterialId& id) noexcept {
        if (material.IsNull()) {
            return;
        }

        MaterialRenderInfo info;
        if (!connection_->FindMaterial(material, info)) {
            ready = false;
            return;
        }

        if (info.state == MaterialRenderState::Failed) {
            if (!id.IsNull()) {
                Log::Warning(LogRenderSceneTerrain,
                             "Material {Asset} could not be used for terrain rendering; the "
                             "terrain is drawn with the engine default material",
                             LoggedMaterialAsset(material));
                id = render::RenderMaterialId{};
            }

            return;
        }

        id = connection_->MaterialIdOf(material);
        ready = ready && info.state == MaterialRenderState::Ready;
    };
    for (usize index = 0; index < entry.materials.Size(); ++index) {
        settle(entry.materials[index], entry.materialIds[index]);
    }

    if (!ready && entry.waitFrames > RenderSceneLongWaitFrames && !entry.waitReported) {
        entry.waitReported = true;
        Log::Info(LogRenderSceneTerrain,
                  "A terrain component has waited {Frames} frames for its materials",
                  static_cast<uint64>(entry.waitFrames));
    }

    return ready;
}

void RenderSceneSubsystem::RefreshFailedTerrain(const RenderResourceSwap& swap) noexcept {
    const auto recovered = [this, &swap](const SceneMaterialRef& material,
                                         render::RenderMaterialId id) noexcept {
        if (material.IsNull() || !id.IsNull()) {
            return false;
        }

        // 런타임 머티리얼은 부모가 살아나면 함께 살아난다.
        const AssetId asset = LoggedMaterialAsset(material);
        for (const AssetId changed : swap.materials) {
            if (changed == asset) {
                return true;
            }
        }

        return false;
    };
    for (TerrainEntry& entry : terrains_) {
        // 머티리얼의 새 판은 다른 텍스처를 쓸 수 있다. 준비하지 못한 것은 엔진 기본 머티리얼로
        // 그리므로 그것의 새 판도 본다.
        for (usize index = 0; entry.live && index < entry.materials.Size(); ++index) {
            const AssetId asset = LoggedMaterialAsset(entry.materials[index]);
            const bool isDefault =
                index >= entry.materialIds.Size() || entry.materialIds[index].IsNull();
            if (IsListed(swap.materials, asset) || IsListed(swap.refilledMaterials, asset) ||
                (isDefault && (IsListed(swap.materials, EngineDefaultSurfaceMaterialId) ||
                               IsListed(swap.refilledMaterials, EngineDefaultSurfaceMaterialId)))) {
                entry.textures.usesDirty = true;
                entry.nextTextures.usesDirty = true;
                entry.pageTextures.usesDirty = true;
            }
        }

        // 보내기 전(dirty)이면 PrepareTerrain이 프레임마다 다시 본다.
        if (!entry.live || entry.dirty) {
            continue;
        }

        bool changed = false;
        for (usize index = 0; index < entry.materialIds.Size(); ++index) {
            changed = changed || recovered(entry.materials[index], entry.materialIds[index]);
        }

        if (changed) {
            MarkTerrainDirty(entry);
        }
    }
}

Result<void> RenderSceneSubsystem::BuildTerrainChanges(FrameArena& arena,
                                                       render::SceneChangeList& out) noexcept {
    // 선택 표시가 바뀌었으면 보낸 component마다 다시 본다(메시와 같은 규칙 — 45.2.13절).
    const bool selectionScan = selectionSerial_ != selectionSerialSent_;
    // 메시의 추가와 제거는 이미 정해졌다(BuildChanges가 먼저 싣는다).
    terrainPolyteLinks_.Resolve(
        [this](ObjectHandle mesh) noexcept { return PacketInstanceOf(mesh); });
    const bool polyteScan = terrainPolyteLinks_.HasChanges();
    usize addCount = 0;
    usize updateCount = 0;
    usize flagCapacity = 0;
    usize polyteCapacity = 0;
    usize customDataCapacity = 0;
    for (const TerrainEntry& entry : terrains_) {
        if (entry.live && entry.dirty) {
            addCount += entry.addSent ? 0u : 1u;
            updateCount += entry.addSent ? 1u : 0u;
        }

        flagCapacity += selectionScan && entry.live && entry.addSent ? 1u : 0u;
        polyteCapacity += polyteScan && entry.live && entry.addSent ? 1u : 0u;
        customDataCapacity += entry.live && entry.customPrimitiveDataDirty ? 1u : 0u;
    }

    auto flags = arena.TryNewArray<render::RenderTerrainEditorFlagsUpdate>(flagCapacity);
    if (!flags) {
        return Result<void>::Failure(flags.Error());
    }

    auto polytes = arena.TryNewArray<render::RenderTerrainPolyteUpdate>(polyteCapacity);
    if (!polytes) {
        return Result<void>::Failure(polytes.Error());
    }

    auto customData =
        arena.TryNewArray<render::RenderTerrainCustomPrimitiveDataUpdate>(customDataCapacity);
    if (!customData) {
        return Result<void>::Failure(customData.Error());
    }

    auto adds = arena.TryNewArray<render::RenderTerrainAdd>(addCount);
    auto updates = arena.TryNewArray<render::RenderTerrainUpdate>(updateCount);
    if (!adds || !updates) {
        return Result<void>::Failure(!adds ? adds.Error() : updates.Error());
    }

    usize add = 0;
    usize update = 0;
    usize flagCount = 0;
    usize polyteCount = 0;
    usize customDataCount = 0;
    uint32 waiting = 0;
    for (usize index = 0; index < terrains_.Size(); ++index) {
        TerrainEntry& entry = terrains_[index];
        if (!entry.live) {
            continue;
        }

        const render::RenderTerrainId id{SlotHandle{static_cast<uint32>(index), entry.generation}};
        if (selectionScan && entry.addSent) {
            // 값 교체를 함께 실어도 표시를 따로 싣는다(교체가 머티리얼을 기다릴 수 있다).
            const uint32 selection = EditorSelectionFlagsOf(entry.owner);
            if (selection != entry.selectionSent) {
                flags.Value()[flagCount++] = render::RenderTerrainEditorFlagsUpdate{id, selection};
                entry.selectionInFlight = selection;
                entry.selectionLoaded = true;
            }
        }

        const bool sendsCustomData = entry.customPrimitiveDataDirty;
        const bool sendsValues = entry.dirty;
        auto values = TerrainCopyToArena<float>(
            arena, Span<const float>(
                       entry.customPrimitiveData,
                       sendsCustomData || sendsValues ? usize{entry.customPrimitiveDataCount} : 0));
        if (!values) {
            return Result<void>::Failure(values.Error());
        }

        if (sendsCustomData) {
            // 값 교체도 같은 값을 싣지만, 교체는 머티리얼을 기다릴 수 있다.
            customData.Value()[customDataCount++] =
                render::RenderTerrainCustomPrimitiveDataUpdate{id, values.Value()};
            entry.customPrimitiveDataInFlight = true;
        }

        if (polyteScan && entry.addSent) {
            const render::RenderInstanceId instance = terrainPolyteLinks_.InstanceOf(entry.polyte);
            if (!(instance == entry.polyte.sent)) {
                polytes.Value()[polyteCount++] = render::RenderTerrainPolyteUpdate{id, instance};
                TerrainPolyteLinks::Load(entry.polyte, instance);
            }
        }

        if (!entry.dirty) {
            continue;
        }

        // 머티리얼이 모두 정해지고 그 추가가 렌더러에 갔거나 이번 packet에 실린 값만 싣는다.
        bool sendable = entry.materialsUsed && !entry.awaitsTextures && connection_ != nullptr;
        for (usize slot = 0; sendable && slot < entry.materials.Size(); ++slot) {
            MaterialRenderInfo info;
            const SceneMaterialRef material = entry.materials[slot];
            sendable =
                entry.materialIds[slot].IsNull() || (connection_->FindMaterial(material, info) &&
                                                     info.state == MaterialRenderState::Ready &&
                                                     connection_->IsMaterialSendable(material));
        }

        if (!sendable) {
            ++waiting;
            continue;
        }

        render::TerrainRenderDesc desc = entry.desc;
        auto materials =
            TerrainCopyToArena<render::RenderMaterialId>(arena, entry.materialIds.View());
        auto lods = TerrainCopyToArena<uint8>(arena, entry.lodToMaterial.View());
        auto deltas = TerrainCopyToArena<float>(arena, entry.mipToMipMaxDeltas.View());
        auto blocks = TerrainCopyToArena<Vec2>(arena, entry.heightBlocks.View());
        auto virtualTextures =
            TerrainCopyToArena<render::RenderVirtualTextureId>(arena, entry.virtualTextures.View());
        if (!materials || !lods) {
            return Result<void>::Failure(!materials ? materials.Error() : lods.Error());
        }

        if (!deltas || !blocks) {
            return Result<void>::Failure(!deltas ? deltas.Error() : blocks.Error());
        }

        if (!virtualTextures) {
            return Result<void>::Failure(virtualTextures.Error());
        }

        desc.materials = materials.Value();
        desc.lodToMaterial = lods.Value();
        desc.mipToMipMaxDeltas = deltas.Value();
        desc.heightBlocks = blocks.Value();
        desc.virtualTexture.textures = virtualTextures.Value();
        desc.virtualTextureEdit = entry.virtualTextureEdit;
        desc.customPrimitiveData = values.Value();
        desc.editorFlags = EditorSelectionFlagsOf(entry.owner);
        entry.selectionInFlight = desc.editorFlags;
        desc.polyteInstance = terrainPolyteLinks_.InstanceOf(entry.polyte);
        TerrainPolyteLinks::Load(entry.polyte, desc.polyteInstance);
        entry.selectionLoaded = true;
        if (entry.addSent) {
            updates.Value()[update++] =
                render::RenderTerrainUpdate{id, desc, entry.onlyVirtualTextureEdit};
        } else {
            adds.Value()[add++] = render::RenderTerrainAdd{id, desc};
        }

        entry.inFlight = true;
    }

    auto removes = TerrainCopyToArena<render::RenderTerrainId>(arena, terrainRemoves_.View());
    if (!removes) {
        return Result<void>::Failure(removes.Error());
    }

    terrainRemovesInFlight_ = terrainRemoves_.Size();
    terrainTextureRetiresInFlight_ = terrainTextureRetires_.Size();
    out.terrainRemoves = removes.Value();
    out.terrainAdds = Span<const render::RenderTerrainAdd>(adds.Value().Data(), add);
    out.terrainUpdates = Span<const render::RenderTerrainUpdate>(updates.Value().Data(), update);
    out.terrainEditorFlagUpdates =
        Span<const render::RenderTerrainEditorFlagsUpdate>(flags.Value().Data(), flagCount);
    out.terrainCustomPrimitiveDataUpdates =
        Span<const render::RenderTerrainCustomPrimitiveDataUpdate>(customData.Value().Data(),
                                                                   customDataCount);
    out.terrainPolyteUpdates =
        Span<const render::RenderTerrainPolyteUpdate>(polytes.Value().Data(), polyteCount);
    out.pendingLoads += waiting;
    return BuildTerrainEditorDisplays(arena, out);
}

Result<void>
RenderSceneSubsystem::BuildTerrainEditorDisplays(FrameArena& arena,
                                                 render::SceneChangeList& out) noexcept {
    const usize pending = terrainEditorDisplays_.PendingCount();
    if (pending == 0 || connection_ == nullptr) {
        return Result<void>::Success();
    }

    // 렌더러에 있거나 이번 packet이 더하는 component의 generation이다(아니면 0).
    auto added = arena.TryNewArray<uint32>(terrains_.Size());
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    for (usize index = 0; index < terrains_.Size(); ++index) {
        const TerrainEntry& entry = terrains_[index];
        added.Value()[index] =
            entry.live && (entry.addSent || entry.inFlight) ? entry.generation : 0u;
    }

    auto built = terrainEditorDisplays_.Build(arena, *connection_, added.Value());
    if (!built) {
        return Result<void>::Failure(built.Error());
    }

    out.terrainEditorDisplayUpdates = built.Value();
    // 머티리얼을 기다리는 표시가 있으면 editor viewport가 다음 프레임도 그려야 한다.
    out.pendingLoads += static_cast<uint32>(pending - built.Value().Size());
    return Result<void>::Success();
}

void RenderSceneSubsystem::CommitTerrain(bool accepted) noexcept {
    for (TerrainEntry& entry : terrains_) {
        if (accepted && entry.live && entry.selectionLoaded) {
            entry.selectionSent = entry.selectionInFlight;
        }

        entry.selectionLoaded = false;
        entry.customPrimitiveDataDirty =
            entry.customPrimitiveDataDirty && !(accepted && entry.customPrimitiveDataInFlight);
        entry.customPrimitiveDataInFlight = false;
        TerrainPolyteLinks::CommitLink(entry.polyte, accepted);
        if (!entry.inFlight) {
            continue;
        }

        entry.inFlight = false;
        if (!accepted || !entry.live) {
            continue;
        }

        // 렌더러가 새 값을 가졌다: 옛 값의 머티리얼을 놓고 보낼 머티리얼의 사용자를 넘겨받는다.
        if (entry.sentUsed && connection_ != nullptr) {
            for (const SceneMaterialRef& material : entry.sentMaterials) {
                connection_->UnuseMaterial(material, MaterialUserKind::Measured);
            }
        }

        if (!entry.nextTextures.user.IsNull()) {
            ReleaseTextureUser(entry.textures);
            entry.textures = entry.nextTextures;
            entry.nextTextures = TextureUserRecord{};
        }

        entry.textureWaitFrames = 0;
        entry.sentMaterials.Clear();
        // 용량은 SetTerrainValues가 확보했다.
        (void)entry.sentMaterials.TryAppend(entry.materials.View());
        entry.sentHeightmap = entry.desc.heightmap;
        entry.sentHoles = entry.desc.holeWeightmap;
        entry.sentUsed = entry.materialsUsed;
        entry.materialsUsed = false;
        entry.addSent = true;
        entry.dirty = false;
        // 거부된 packet의 것은 남아 다음 packet에 실린다.
        entry.virtualTextureEdit = render::RenderTerrainVirtualTextureEdit{};
    }

    terrainPolyteLinks_.Commit(accepted);
    terrainGrassMaps_.Commit(accepted);
    if (connection_ != nullptr) {
        terrainEditorDisplays_.Commit(accepted, *connection_);
    }

    if (!accepted) {
        terrainRemovesInFlight_ = 0;
        terrainTextureRetiresInFlight_ = 0;
        return;
    }

    // 실은 앞부분만 지운다(BuildChanges 뒤에 쌓인 것은 남는다).
    Array<render::RenderTerrainId> keptRemoves(allocator_);
    for (usize index = terrainRemovesInFlight_; index < terrainRemoves_.Size(); ++index) {
        (void)keptRemoves.TryPushBack(terrainRemoves_[index]);
    }

    terrainRemoves_ = Move(keptRemoves);
    terrainRemovesInFlight_ = 0;
    RetireTerrainTextures();
}

void RenderSceneSubsystem::RetireTerrainTextures() noexcept {
    if (terrainTextureRetiresInFlight_ == 0) {
        return;
    }

    // 받아들여진 packet 뒤 렌더러에 간 값이 더는 가리키지 않는 텍스처를 lane에서 회수한다(lane
    // FIFO에서 그 프레임 뒤다). 아직 가리키면(교체 값이 새 머티리얼을 기다린다) 남겨 다음 packet
    // 뒤에 다시 본다. 큰 지형을 다시 만들면 component 수만큼 대기하므로 가리키는 텍스처는 한
    // 번만 모은다. 모으지 못하면 모두 남긴다(다음 packet이 다시 본다).
    HashSet<uint64> textures(allocator_);
    if (!CollectSentTerrainTextures(textures)) {
        terrainTextureRetiresInFlight_ = 0;
        return;
    }

    // 순서를 지키며 제자리에서 줄인다.
    usize kept = 0;
    for (usize index = 0; index < terrainTextureRetires_.Size(); ++index) {
        const render::RenderHandle handle = terrainTextureRetires_[index];
        if (index < terrainTextureRetiresInFlight_ &&
            !textures.Contains(TerrainTextureKey(handle.slot)) &&
            !IsRuntimeMaterialTexture(handle)) {
            connection_->RetireLaneTexture(handle);
        } else {
            terrainTextureRetires_[kept++] = handle;
        }
    }

    (void)terrainTextureRetires_.TryResize(kept);
    terrainTextureRetiresInFlight_ = 0;
}

Result<void> RenderSceneSubsystem::CollectSentTerrainTextures(HashSet<uint64>& out) const noexcept {
    for (const TerrainEntry& entry : terrains_) {
        if (!entry.live || !entry.addSent) {
            continue;
        }

        const render::RenderTextureRef textures[] = {entry.sentHeightmap, entry.sentHoles};
        for (const render::RenderTextureRef& texture : textures) {
            if (texture.IsNull()) {
                continue;
            }

            if (auto added = out.Add(TerrainTextureKey(texture.slot)); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    return Result<void>::Success();
}

bool RenderSceneSubsystem::IsRuntimeMaterialTexture(render::RenderHandle texture) const noexcept {
    return runtimeMaterials_.UsesLaneTexture(texture) ||
           (connection_ != nullptr && connection_->RuntimeMaterials().UsesLaneTexture(texture));
}

Optional<render::RenderHandle>
RenderSceneSubsystem::FindTerrainTexture(SlotHandle texture) const noexcept {
    const TerrainTexture* entry =
        texture.IsNull() ? nullptr : terrainTextures_.Find(TerrainTextureKey(texture));
    return entry != nullptr ? Optional<render::RenderHandle>(entry->handle)
                            : Optional<render::RenderHandle>{};
}

render::RenderTextureExtent
RenderSceneSubsystem::TerrainTextureExtent(SlotHandle texture) const noexcept {
    const TerrainTexture* entry =
        texture.IsNull() ? nullptr : terrainTextures_.Find(TerrainTextureKey(texture));
    return entry != nullptr ? render::RenderTextureExtent{entry->width, entry->height, 1}
                            : render::RenderTextureExtent{};
}

Optional<ObjectHandle>
RenderSceneSubsystem::FindTerrainComponent(render::RenderTerrainId terrain) const noexcept {
    const uint32 index = terrain.slot.index;
    if (terrain.IsNull() || index >= terrains_.Size()) {
        return NullOpt;
    }

    const TerrainEntry& entry = terrains_[index];
    if (!entry.live || !entry.addSent || entry.generation != terrain.slot.generation ||
        entry.owner.IsNull()) {
        return NullOpt;
    }

    return Optional<ObjectHandle>(entry.owner);
}

void RenderSceneSubsystem::ClearTerrain() noexcept {
    for (TerrainEntry& entry : terrains_) {
        if (entry.live) {
            ReleaseTerrainMaterials(entry);
            entry.polyte = TerrainPolyteLink{};
            entry.live = false;
            entry.addSent = false;
            entry.dirty = false;
            entry.inFlight = false;
            entry.customPrimitiveDataDirty = false;
            entry.customPrimitiveDataInFlight = false;
        }
    }

    freeTerrains_.Clear();
    for (usize index = terrains_.Size(); index > 0; --index) {
        (void)freeTerrains_.TryPushBack(static_cast<uint32>(index - 1));
    }

    terrainRemoves_.Clear();
    terrainRemovesInFlight_ = 0;
    terrainPolyteLinks_.Clear();
    terrainGrassMaps_.FinishAll(ErrorCode::NotReady);
    if (connection_ != nullptr) {
        terrainEditorDisplays_.Clear(*connection_);
    }

    // 장면이 사라지므로 텍스처는 바로 회수한다.
    if (connection_ != nullptr) {
        for (const render::RenderHandle handle : terrainTextureRetires_) {
            connection_->RetireLaneTexture(handle);
        }

        terrainTextures_.ForEach([this](const uint64&, TerrainTexture& texture) noexcept {
            connection_->RetireLaneTexture(texture.handle);
        });
    }

    terrainTextureRetires_.Clear();
    terrainTextureRetiresInFlight_ = 0;
    terrainTextures_.Clear();
}

} // namespace rocks
