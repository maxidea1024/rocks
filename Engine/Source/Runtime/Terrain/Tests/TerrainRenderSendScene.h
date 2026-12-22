#pragma once

// 지형 렌더 송신 시험의 가짜 지형 렌더 장면이다(Docs/Design/Terrain 3.10.5절): 부른 순서와
// component의 마지막 값을 기억한다.
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <RenderData/RenderTerrainDesc.h>
#include <Terrain/Render/TerrainRenderTexture.h>
#include <TestSupport/Test.h>
#include <World/Materials/SceneMaterialRef.h>
#include <World/Terrain/RenderTerrainScene.h>

namespace rocks::test::terrain_render_send {

// 가짜 장면이 받은 호출의 종류다.
enum class SendCall : uint8 {
    AddTexture,
    RemoveTexture,
    UpdateRegion,
    AddComponent,
    UpdateComponent,
    RemoveComponent,
    // 머티리얼 접점(SendFakeMaterials)의 호출이다.
    CreateMaterial,
    ReleaseMaterial,
};

// 부른 순서와 마지막 값을 기억하는 지형 렌더 장면이다. handle은 만들 때마다 새 번호이고, Connect가
// 연결을 새로 붙인다(있던 텍스처·component는 사라진다).
class SendFakeScene final : public RenderTerrainScene {
public:
    static constexpr usize MaxCalls = 256;
    static constexpr usize MaxItems = 32;
    static constexpr usize MaxItemMaterials = 4;
    static constexpr usize MaxItemLods = 8;

    struct Item {
        SlotHandle handle{};
        // component의 마지막 값이다(Span은 비운다).
        render::TerrainRenderDesc desc;
        usize materialCount = 0;
        SceneMaterialRef materials[MaxItemMaterials]{};
        usize lodCount = 0;
        uint8 lodToMaterial[MaxItemLods]{};
        usize deltaCount = 0;
        usize blockCount = 0;
        Vec2 firstBlock{};
    };

    uint64 ConnectionSerial() const noexcept override {
        return connected ? serial : 0;
    }

    void Connect() noexcept {
        Disconnect();
        connected = true;
        ++serial;
    }

    void Disconnect() noexcept {
        connected = false;
        textureCount = 0;
        componentCount = 0;
    }

    Result<SlotHandle> AddTexture(const render::TerrainTextureDesc& desc,
                                  Span<const uint8> pixels) noexcept override {
        Record(SendCall::AddTexture);
        CHECK(pixels.Size() ==
              TerrainRenderTexture::MipChainByteSize(
                  IntVec2(static_cast<int32>(desc.width), static_cast<int32>(desc.height)),
                  static_cast<int32>(desc.mipCount)));
        if (failAddTexture || textureCount == MaxItems) {
            return Result<SlotHandle>::Failure(ErrorCode::OutOfMemory);
        }

        const SlotHandle handle{++lastIndex, 1};
        textures[textureCount++] = handle;
        return Result<SlotHandle>::Success(handle);
    }

    void RemoveTexture(SlotHandle texture) noexcept override {
        Record(SendCall::RemoveTexture);
        for (usize index = 0; index < textureCount; ++index) {
            if (textures[index] == texture) {
                textures[index] = textures[--textureCount];
                return;
            }
        }

        ++unknownHandles;
    }

    Result<void> UpdateTextureRegion(SlotHandle, uint32 mipLevel, uint32, uint32, uint32, uint32,
                                     Span<const uint8>) noexcept override {
        Record(SendCall::UpdateRegion);
        return static_cast<int32>(mipLevel) == failRegionMip
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Result<void>::Success();
    }

    Result<SlotHandle> AddComponent(const render::TerrainRenderDesc& desc,
                                    Span<const SceneMaterialRef> materials) noexcept override {
        Record(SendCall::AddComponent);
        if (failAddComponent || componentCount == MaxItems) {
            return Result<SlotHandle>::Failure(ErrorCode::OutOfMemory);
        }

        Item& item = components[componentCount++];
        item.handle = SlotHandle{++lastIndex, 1};
        Store(item, desc, materials);
        return Result<SlotHandle>::Success(item.handle);
    }

    Result<void> UpdateComponent(SlotHandle component, const render::TerrainRenderDesc& desc,
                                 Span<const SceneMaterialRef> materials) noexcept override {
        Record(SendCall::UpdateComponent);
        if (failUpdateComponent) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize index = 0; index < componentCount; ++index) {
            if (components[index].handle == component) {
                Store(components[index], desc, materials);
                return Result<void>::Success();
            }
        }

        ++unknownHandles;
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    void RemoveComponent(SlotHandle component) noexcept override {
        Record(SendCall::RemoveComponent);
        for (usize index = 0; index < componentCount; ++index) {
            if (components[index].handle == component) {
                components[index] = components[--componentCount];
                return;
            }
        }

        ++unknownHandles;
    }

    // 지금 연결에 있는 텍스처인지다.
    bool HasTexture(SlotHandle texture) const noexcept {
        for (usize index = 0; index < textureCount; ++index) {
            if (textures[index] == texture) {
                return true;
            }
        }

        return false;
    }

    // 머티리얼 접점의 호출을 순서에 넣는다. 런타임 머티리얼은 World의 것이라 연결이 없어도 온다.
    void RecordMaterial(SendCall call) noexcept {
        REQUIRE(callCount < MaxCalls);
        calls[callCount++] = call;
    }

    // sectionBase가 base인 component다(없으면 null).
    const Item* Find(IntVec2 base) const noexcept {
        for (usize index = 0; index < componentCount; ++index) {
            if (components[index].desc.sectionBase == base) {
                return &components[index];
            }
        }

        return nullptr;
    }

    // from번째 호출부터 kind의 수다.
    usize Count(SendCall kind, usize from = 0) const noexcept {
        usize count = 0;
        for (usize index = from; index < callCount; ++index) {
            count += calls[index] == kind ? 1 : 0;
        }

        return count;
    }

    bool connected = false;
    uint64 serial = 0;
    bool failAddTexture = false;
    bool failAddComponent = false;
    bool failUpdateComponent = false;
    int32 failRegionMip = -1;
    SlotHandle textures[MaxItems]{};
    usize textureCount = 0;
    Item components[MaxItems]{};
    usize componentCount = 0;
    SendCall calls[MaxCalls]{};
    usize callCount = 0;
    // 모르는(사라진 연결의) handle로 부른 수다.
    uint32 unknownHandles = 0;

private:
    void Record(SendCall call) noexcept {
        REQUIRE(callCount < MaxCalls);
        CHECK(connected);
        calls[callCount++] = call;
    }

    static void Store(Item& item, const render::TerrainRenderDesc& desc,
                      Span<const SceneMaterialRef> materials) noexcept {
        item.desc = desc;
        item.materialCount = materials.Size();
        REQUIRE(materials.Size() <= MaxItemMaterials && desc.lodToMaterial.Size() <= MaxItemLods);
        for (usize index = 0; index < materials.Size(); ++index) {
            item.materials[index] = materials[index];
        }

        item.lodCount = desc.lodToMaterial.Size();
        for (usize lod = 0; lod < item.lodCount; ++lod) {
            item.lodToMaterial[lod] = desc.lodToMaterial[lod];
        }

        item.deltaCount = desc.mipToMipMaxDeltas.Size();
        item.blockCount = desc.heightBlocks.Size();
        item.firstBlock = desc.heightBlocks.IsEmpty() ? Vec2{} : desc.heightBlocks[0];
        item.desc.lodToMaterial = {};
        item.desc.mipToMipMaxDeltas = {};
        item.desc.heightBlocks = {};
    }

    uint32 lastIndex = 0;
};

} // namespace rocks::test::terrain_render_send
