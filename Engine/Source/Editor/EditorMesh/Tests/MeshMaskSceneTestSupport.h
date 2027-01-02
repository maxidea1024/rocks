#pragma once

#include "../Private/Viewport/MeshMaterialMasks.h"

#include <Base/InitializerList.h>
#include <Collision/MaterialMaskData.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Math/Color.h>
#include <Core/Text/NamePool.h>
#include <RenderData/RenderTerrainDesc.h>
#include <TestSupport/Test.h>
#include <World/Materials/RenderMaterialScene.h>
#include <World/Terrain/RenderTerrainScene.h>
#include <World/World.h>

// 물리 재질 마스크 보기 시험의 가짜 렌더 접점이다(Docs/Design/MeshEditor 21.4절): 삽입 텍스처의
// 수와 런타임 머티리얼에 넣은 값을 적는다.
namespace mesh_preview_test {

using namespace rocks;

// 삽입 텍스처의 수를 세는 접점이다.
class MaskTextures final : public RenderTerrainScene {
public:
    uint64 ConnectionSerial() const noexcept override {
        return serial;
    }

    Result<SlotHandle> AddTexture(const render::TerrainTextureDesc& desc,
                                  Span<const uint8> pixels) noexcept override {
        CHECK(desc.mipCount == 1 &&
              pixels.Size() == static_cast<usize>(desc.width) * desc.height * 4);
        if (live == limit) {
            return Result<SlotHandle>::Failure(ErrorCode::OutOfMemory);
        }

        ++live;
        return Result<SlotHandle>::Success(SlotHandle{++made, 1});
    }

    void RemoveTexture(SlotHandle) noexcept override {
        --live;
        ++removed;
    }

    Result<void> UpdateTextureRegion(SlotHandle, uint32, uint32, uint32, uint32, uint32,
                                     Span<const uint8>) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<SlotHandle> AddComponent(ObjectHandle, const render::TerrainRenderDesc&,
                                    Span<const SceneMaterialRef>) noexcept override {
        return Result<SlotHandle>::Failure(ErrorCode::Unsupported);
    }

    Result<void> UpdateComponent(SlotHandle, const render::TerrainRenderDesc&,
                                 Span<const SceneMaterialRef>) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> SetEditorDisplay(SlotHandle, Span<const SceneMaterialRef>,
                                  Span<const SceneTerrainOverlay>) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> SetCustomPrimitiveData(SlotHandle, Span<const float>) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> SetPolyteMesh(SlotHandle, ObjectHandle) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    void RemoveComponent(SlotHandle) noexcept override {
    }

    Result<uint32> RequestGrassMap(SlotHandle,
                                   const SceneTerrainGrassMapRequest&) noexcept override {
        return Result<uint32>::Failure(ErrorCode::Unsupported);
    }

    void CancelGrassMap(uint32) noexcept override {
    }

    bool TakeGrassMap(SceneTerrainGrassMap&) noexcept override {
        return false;
    }

    Result<void> DrawToTarget(const SceneTerrainTarget&) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    uint64 serial = 0;
    uint32 live = 0;
    uint32 limit = 16;
    uint32 made = 0;
    uint32 removed = 0;
};

// 런타임 머티리얼의 사용자 수와 값을 적는 접점이다.
class MaskMaterials final : public RenderMaterialScene {
public:
    static constexpr usize MaxMaterials = 16;
    static constexpr usize MaxVectors = 4;

    struct VectorValue {
        Name parameter;
        LinearColor value;
    };

    struct Material {
        RuntimeMaterialId id;
        AssetId parent;
        uint32 users = 0;
        VectorValue vectors[MaxVectors];
        usize vectorCount = 0;
        SlotHandle texture{};
    };

    Result<RuntimeMaterialId> CreateRuntimeMaterial(AssetId parent) noexcept override {
        if (count == MaxMaterials) {
            return Result<RuntimeMaterialId>::Failure(ErrorCode::OutOfMemory);
        }

        Material& material = materials[count++];
        material.id.slot = SlotHandle{static_cast<uint32>(count), 1};
        material.id.store = 1;
        material.parent = parent;
        material.users = 1;
        return Result<RuntimeMaterialId>::Success(material.id);
    }

    Result<void> AddRuntimeMaterialUser(RuntimeMaterialId id) noexcept override {
        Material* const material = Find(id);
        if (material == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        ++material->users;
        return Result<void>::Success();
    }

    void ReleaseRuntimeMaterial(RuntimeMaterialId id) noexcept override {
        Material* const material = Find(id);
        CHECK(material != nullptr);
        if (material != nullptr) {
            --material->users;
        }
    }

    AssetId RuntimeMaterialParent(RuntimeMaterialId id) const noexcept override {
        const Material* const material = const_cast<MaskMaterials*>(this)->Find(id);
        return material != nullptr ? material->parent : AssetId{};
    }

    Result<void> SetVector(RuntimeMaterialId id, Name parameter, const LinearColor& value,
                           RuntimeMaterialMissing) noexcept override {
        Material* const material = Find(id);
        if (material == nullptr || material->vectorCount == MaxVectors) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        material->vectors[material->vectorCount++] = {parameter, value};
        return Result<void>::Success();
    }

    Result<void> SetInsertedTexture(RuntimeMaterialId id, Name, SlotHandle texture,
                                    RuntimeMaterialMissing) noexcept override {
        Material* const material = Find(id);
        if (material == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        material->texture = texture;
        return Result<void>::Success();
    }

    Result<void> SetScalar(RuntimeMaterialId, Name, float,
                           RuntimeMaterialMissing) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> SetDoubleVector(RuntimeMaterialId, Name, const Vec4d&,
                                 RuntimeMaterialMissing) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> SetBool(RuntimeMaterialId, Name, bool, RuntimeMaterialMissing) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> SetTexture(RuntimeMaterialId, Name, AssetId,
                            RuntimeMaterialMissing) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> SetRenderTarget(RuntimeMaterialId, Name, RuntimeRenderTargetId,
                                 RuntimeMaterialMissing) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> SetVirtualTexture(RuntimeMaterialId, Name, AssetId,
                                   RuntimeMaterialMissing) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> ClearValue(RuntimeMaterialId, Name) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> ClearValues(RuntimeMaterialId) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> CopyValues(RuntimeMaterialId, RuntimeMaterialId) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<float> GetScalar(RuntimeMaterialId, Name) const noexcept override {
        return Result<float>::Failure(ErrorCode::Unsupported);
    }

    Result<LinearColor> GetVector(RuntimeMaterialId, Name) const noexcept override {
        return Result<LinearColor>::Failure(ErrorCode::Unsupported);
    }

    Result<AssetId> GetTexture(RuntimeMaterialId, Name) const noexcept override {
        return Result<AssetId>::Failure(ErrorCode::Unsupported);
    }

    Result<RuntimeRenderTargetId> GetRenderTarget(RuntimeMaterialId, Name) const noexcept override {
        return Result<RuntimeRenderTargetId>::Failure(ErrorCode::Unsupported);
    }

    Result<AssetId> GetVirtualTexture(RuntimeMaterialId, Name) const noexcept override {
        return Result<AssetId>::Failure(ErrorCode::Unsupported);
    }

    RuntimeMaterialParameterState FindParameter(const SceneMaterialRef&, Name,
                                                RuntimeMaterialValueKind) const noexcept override {
        return {};
    }

    Result<uint32> FindPrimitiveDataIndex(const SceneMaterialRef&, Name,
                                          RuntimeMaterialValueKind) const noexcept override {
        return Result<uint32>::Failure(ErrorCode::Unsupported);
    }

    // 사용자가 남은 머티리얼이다(없으면 null).
    Material* Find(RuntimeMaterialId id) noexcept {
        for (usize index = 0; index < count; ++index) {
            if (materials[index].id == id && materials[index].users > 0) {
                return &materials[index];
            }
        }

        return nullptr;
    }

    usize LiveCount() const noexcept {
        usize live = 0;
        for (usize index = 0; index < count; ++index) {
            live += materials[index].users > 0 ? 1 : 0;
        }

        return live;
    }

    // 이름이 name인 값이다(없으면 모두 −1).
    static LinearColor Vector(const Material& material, NamePool& names, StringView name) noexcept {
        const auto wanted = names.TryIntern(name);
        for (usize index = 0; index < material.vectorCount && wanted; ++index) {
            if (material.vectors[index].parameter == wanted.Value()) {
                return material.vectors[index].value;
            }
        }

        return LinearColor(-1.0f, -1.0f, -1.0f, -1.0f);
    }

    Material materials[MaxMaterials];
    usize count = 0;
};

// World의 두 접점을 가짜로 바꾸고, 끝나면 되돌린다.
struct MaskScenes {
    explicit MaskScenes(World& target) noexcept
        : world(target), oldTerrain(target.GetRenderTerrainScene()),
          oldMaterials(target.GetRenderMaterialScene()) {
        ready = world.SetRenderTerrainScene(nullptr).IsOk() &&
                world.SetRenderTerrainScene(&terrain).IsOk() &&
                world.SetRenderMaterialScene(nullptr).IsOk() &&
                world.SetRenderMaterialScene(&materials).IsOk();
    }

    ~MaskScenes() {
        CHECK(world.SetRenderTerrainScene(nullptr) && world.SetRenderTerrainScene(oldTerrain));
        CHECK(world.SetRenderMaterialScene(nullptr) && world.SetRenderMaterialScene(oldMaterials));
    }

    MaskScenes(const MaskScenes&) = delete;
    MaskScenes& operator=(const MaskScenes&) = delete;

    World& world;
    RenderTerrainScene* oldTerrain = nullptr;
    RenderMaterialScene* oldMaterials = nullptr;
    MaskTextures terrain;
    MaskMaterials materials;
    bool ready = false;
};

// 슬롯 0과 3은 첫 마스크(3 × 2, UV 1, Clamp·Mirror), 슬롯 2는 둘째 마스크(1 × 1, UV 7)를 쓴다.
inline Result<void> AddTwoMasks(Allocator& allocator, editor::MeshMaterialMasks& out) noexcept {
    const auto add = [&](MaterialMaskData&& mask, usize cells) noexcept -> Result<void> {
        for (usize index = 0; index < cells; ++index) {
            if (auto added = mask.cells.TryPushBack(uint8{0xF0}); !added) {
                return added;
            }
        }

        auto shared = SharedPtr<MaterialMaskData>::TryMake(allocator, Move(mask));
        return shared ? out.masks.TryPushBack(SharedPtr<const MaterialMaskData>(shared.Value()))
                      : Result<void>::Failure(shared.Error());
    };
    MaterialMaskData first(allocator);
    first.width = 3;
    first.height = 2;
    first.uvChannel = 1;
    first.addressX = MaterialMaskAddress::Clamp;
    first.addressY = MaterialMaskAddress::Mirror;
    MaterialMaskData second(allocator);
    second.width = 1;
    second.height = 1;
    second.uvChannel = MaxMaterialMaskUvChannel;
    auto added = add(Move(first), 4);
    if (added) {
        added = add(Move(second), 1);
    }

    for (const editor::MeshMaskSlot slot :
         {editor::MeshMaskSlot{0, 0}, editor::MeshMaskSlot{2, 1}, editor::MeshMaskSlot{3, 0}}) {
        if (added) {
            added = out.slots.TryPushBack(slot);
        }
    }

    return added;
}

} // namespace mesh_preview_test
