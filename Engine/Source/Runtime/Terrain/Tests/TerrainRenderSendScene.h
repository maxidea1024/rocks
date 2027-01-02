#pragma once

// 지형 렌더 송신 시험의 가짜 지형 렌더 장면이다(Docs/Design/Terrain 3.10.5절): 부른 순서,
// component의 마지막 값, 텍스처의 내용을 기억한다.
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Move.h>
#include <Object/ObjectHandle.h>
#include <Platform/Memory.h>
#include <RenderData/RenderCustomPrimitiveDataUpdate.h>
#include <RenderData/RenderTerrainDesc.h>
#include <Terrain/Render/TerrainRenderTexture.h>
#include <Terrain/TerrainAllocator.h>
#include <TestSupport/Test.h>
#include <World/Materials/SceneMaterialRef.h>
#include <World/Terrain/RenderTerrainScene.h>
#include <World/Terrain/SceneTerrainGrassMap.h>
#include <World/Terrain/SceneTerrainOverlay.h>
#include <World/Terrain/SceneTerrainTarget.h>

namespace rocks::test::terrain_render_send {

// 가짜 장면이 받은 호출의 종류다.
enum class SendCall : uint8 {
    AddTexture,
    RemoveTexture,
    UpdateRegion,
    AddComponent,
    UpdateComponent,
    RemoveComponent,
    SetEditorDisplay,
    SetPolyteMesh,
    SetCustomPrimitiveData,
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
    // LOD 보기 모드의 바탕이 여덟이다.
    static constexpr usize MaxItemMaterials = 8;
    static constexpr usize MaxItemLods = 8;
    // 층 넷이 한 장이다. 편집 표시 시험이 층 17개(다섯 장)를 칠한다.
    static constexpr usize MaxItemWeightmaps = 8;

    struct Item {
        SlotHandle handle{};
        // 넣은 지형 component다.
        ObjectHandle owner;
        // component의 마지막 값이다(Span은 비운다).
        render::TerrainRenderDesc desc;
        usize materialCount = 0;
        SceneMaterialRef materials[MaxItemMaterials]{};
        usize lodCount = 0;
        uint8 lodToMaterial[MaxItemLods]{};
        usize deltaCount = 0;
        usize blockCount = 0;
        Vec2 firstBlock{};
        // 마지막 편집 표시다.
        usize baseCount = 0;
        SceneMaterialRef baseMaterials[MaxItemMaterials]{};
        usize overlayCount = 0;
        SceneTerrainOverlay overlays[MaxItemMaterials]{};
        ObjectHandle polyteMesh;
        // 마지막 custom primitive data다.
        usize customDataCount = 0;
        float customData[render::RenderMaxCustomPrimitiveData]{};
        usize weightmapCount = 0;
        render::RenderTextureRef weightmaps[MaxItemWeightmaps]{};
        usize virtualTextureCount = 0;
        render::RenderVirtualTextureId
            virtualTextures[render::RenderMaxVirtualTexturesPerInstance]{};
    };

    // 텍스처 하나와 지금까지 올린 내용이다(mip 0부터 꽉 찬 행).
    struct Texture {
        SlotHandle handle{};
        IntVec2 size{};
        int32 mipCount = 0;
        Array<uint8> pixels{TerrainAllocator()};
    };

    // DrawToTarget 하나가 받은 값이다(wanted의 Span은 비운다).
    struct TargetDraw {
        SceneTerrainTarget wanted;
        Array<SceneTerrainTargetComponent> components{TerrainAllocator()};
        Array<SceneTerrainTargetSource> sources{TerrainAllocator()};
    };

    // 취소하거나 결과를 받지 않은 grass map 요청이다.
    struct GrassRequest {
        uint32 number = 0;
        SlotHandle component{};
        SceneTerrainGrassMapRequest wanted;
        bool isDone = false;
        ErrorCode error = ErrorCode::None;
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
        grassRequests.Clear();
    }

    Result<SlotHandle> AddTexture(const render::TerrainTextureDesc& desc,
                                  Span<const uint8> pixels) noexcept override {
        Record(SendCall::AddTexture);
        const IntVec2 size(static_cast<int32>(desc.width), static_cast<int32>(desc.height));
        const int32 mipCount = static_cast<int32>(desc.mipCount);
        CHECK(pixels.Size() == TerrainRenderTexture::MipChainByteSize(size, mipCount));
        if (failAddTexture || textureCount == MaxItems) {
            return Result<SlotHandle>::Failure(ErrorCode::OutOfMemory);
        }

        const SlotHandle handle{++lastIndex, 1};
        Texture& texture = textures[textureCount++];
        texture.handle = handle;
        texture.size = size;
        texture.mipCount = mipCount;
        texture.pixels.Clear();
        CHECK(texture.pixels.TryAppend(pixels));
        return Result<SlotHandle>::Success(handle);
    }

    void RemoveTexture(SlotHandle texture) noexcept override {
        Record(SendCall::RemoveTexture);
        for (usize index = 0; index < textureCount; ++index) {
            if (textures[index].handle == texture) {
                --textureCount;
                if (index != textureCount) {
                    textures[index] = Move(textures[textureCount]);
                }

                return;
            }
        }

        ++unknownHandles;
    }

    Result<void> UpdateTextureRegion(SlotHandle handle, uint32 mipLevel, uint32 x, uint32 y,
                                     uint32 width, uint32 height,
                                     Span<const uint8> pixels) noexcept override {
        Record(SendCall::UpdateRegion);
        if (static_cast<int32>(mipLevel) == failRegionMip) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        Texture* texture = FindTexture(handle);
        if (texture == nullptr || static_cast<int32>(mipLevel) >= texture->mipCount) {
            ++unknownHandles;
            return Result<void>::Failure(ErrorCode::StaleHandle);
        }

        constexpr usize texelBytes = TerrainRenderTexture::BytesPerTexel;
        const usize mipWidth = static_cast<usize>(texture->size.x) >> mipLevel;
        const usize mipHeight = static_cast<usize>(texture->size.y) >> mipLevel;
        const usize rowBytes = static_cast<usize>(width) * texelBytes;
        if (width == 0 || height == 0 || static_cast<usize>(x) + width > mipWidth ||
            static_cast<usize>(y) + height > mipHeight || pixels.Size() != rowBytes * height) {
            ++badRegions;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const usize start =
            TerrainRenderTexture::MipChainByteSize(texture->size, static_cast<int32>(mipLevel));
        for (usize row = 0; row < height; ++row) {
            platform::MemoryCopy(texture->pixels.Data() + start +
                                     ((y + row) * mipWidth + x) * texelBytes,
                                 pixels.Data() + row * rowBytes, rowBytes);
        }

        uploadedTexels += static_cast<usize>(width) * height;
        return Result<void>::Success();
    }

    Result<SlotHandle> AddComponent(ObjectHandle owner, const render::TerrainRenderDesc& desc,
                                    Span<const SceneMaterialRef> materials) noexcept override {
        Record(SendCall::AddComponent);
        if (failAddComponent || componentCount == MaxItems) {
            return Result<SlotHandle>::Failure(ErrorCode::OutOfMemory);
        }

        Item& item = components[componentCount++];
        item.baseCount = 0;
        item.overlayCount = 0;
        // 연결을 다시 하면 자리를 다시 쓴다. 앞 component의 메시가 남으면 안 된다.
        item.polyteMesh = ObjectHandle{};
        item.handle = SlotHandle{++lastIndex, 1};
        item.owner = owner;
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

    Result<void> SetEditorDisplay(SlotHandle component, Span<const SceneMaterialRef> baseMaterials,
                                  Span<const SceneTerrainOverlay> overlays) noexcept override {
        Record(SendCall::SetEditorDisplay);
        if (failEditorDisplay) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        CHECK(baseMaterials.Size() <= MaxItemMaterials && overlays.Size() <= MaxItemMaterials);
        for (usize index = 0; index < componentCount; ++index) {
            Item& item = components[index];
            if (item.handle != component) {
                continue;
            }

            item.baseCount = baseMaterials.Size();
            for (usize slot = 0; slot < baseMaterials.Size() && slot < MaxItemMaterials; ++slot) {
                item.baseMaterials[slot] = baseMaterials[slot];
            }

            item.overlayCount = overlays.Size();
            for (usize slot = 0; slot < overlays.Size() && slot < MaxItemMaterials; ++slot) {
                item.overlays[slot] = overlays[slot];
            }

            return Result<void>::Success();
        }

        ++unknownHandles;
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    Result<void> SetCustomPrimitiveData(SlotHandle component,
                                        Span<const float> values) noexcept override {
        Record(SendCall::SetCustomPrimitiveData);
        for (usize index = 0; index < componentCount; ++index) {
            if (components[index].handle == component) {
                StoreCustomData(components[index], values);
                return Result<void>::Success();
            }
        }

        ++unknownHandles;
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    Result<void> SetPolyteMesh(SlotHandle component, ObjectHandle mesh) noexcept override {
        Record(SendCall::SetPolyteMesh);
        if (failPolyteMesh) {
            return Result<void>::Failure(polyteMeshError);
        }

        for (usize index = 0; index < componentCount; ++index) {
            if (components[index].handle == component) {
                components[index].polyteMesh = mesh;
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

    Result<uint32> RequestGrassMap(SlotHandle component,
                                   const SceneTerrainGrassMapRequest& wanted) noexcept override {
        if (!connected || failGrassMap != ErrorCode::None) {
            return Result<uint32>::Failure(connected ? failGrassMap : ErrorCode::NotFound);
        }

        bool isKnown = false;
        for (usize index = 0; index < componentCount; ++index) {
            isKnown = isKnown || components[index].handle == component;
        }

        if (!isKnown) {
            ++unknownHandles;
            return Result<uint32>::Failure(ErrorCode::StaleHandle);
        }

        CHECK(grassRequests.TryPushBack(GrassRequest{++lastGrassRequest, component, wanted}));
        return Result<uint32>::Success(lastGrassRequest);
    }

    void CancelGrassMap(uint32 request) noexcept override {
        for (usize index = 0; index < grassRequests.Size(); ++index) {
            if (grassRequests[index].number == request) {
                CHECK(grassRequests.TryRemoveAt(index, 1));
                ++grassCancels;
                return;
            }
        }
    }

    // 받은 값을 targetDraws에 옮긴다. 그때 텍스처가 모두 이 연결에 있어야 한다.
    Result<void> DrawToTarget(const SceneTerrainTarget& wanted) noexcept override {
        if (!connected || failDrawToTarget != ErrorCode::None) {
            return Result<void>::Failure(connected ? failDrawToTarget : ErrorCode::Unsupported);
        }

        TargetDraw draw;
        draw.wanted = wanted;
        draw.wanted.components = {};
        draw.wanted.sources = {};
        CHECK(draw.components.TryAppend(wanted.components));
        CHECK(draw.sources.TryAppend(wanted.sources));
        for (const SceneTerrainTargetSource& source : wanted.sources) {
            unknownHandles += source.texture.IsNull() || HasTexture(source.texture) ? 0u : 1u;
        }

        CHECK(targetDraws.TryPushBack(Move(draw)));
        return Result<void>::Success();
    }

    // 끝낸 요청의 결과를 낸다. 높이, weight, 물리 머티리얼 번호는 요청 번호로 채운다.
    bool TakeGrassMap(SceneTerrainGrassMap& out) noexcept override {
        for (usize index = 0; index < grassRequests.Size(); ++index) {
            const GrassRequest request = grassRequests[index];
            if (!request.isDone) {
                continue;
            }

            CHECK(grassRequests.TryRemoveAt(index, 1));
            out.request = request.number;
            out.error = request.error;
            out.heights.Clear();
            out.weights.Clear();
            out.physicalMaterials.Clear();
            if (request.error == ErrorCode::None) {
                CHECK(out.heights.TryPushBack(static_cast<uint16>(request.number)));
                CHECK(out.weights.TryResize(request.wanted.weightCount));
                if (request.wanted.readsPhysicalMaterial) {
                    CHECK(out.physicalMaterials.TryPushBack(static_cast<uint8>(request.number)));
                }

                for (uint8& weight : out.weights) {
                    weight = static_cast<uint8>(request.number);
                }
            }

            return true;
        }

        return false;
    }

    // 기다리는 grass map 요청을 모두 끝낸다.
    void FinishGrassMaps(ErrorCode error = ErrorCode::None) noexcept {
        for (GrassRequest& request : grassRequests) {
            request.isDone = true;
            request.error = error;
        }
    }

    // 지금 연결에 있는 텍스처인지다.
    bool HasTexture(SlotHandle texture) const noexcept {
        for (usize index = 0; index < textureCount; ++index) {
            if (textures[index].handle == texture) {
                return true;
            }
        }

        return false;
    }

    // 렌더 쪽 내용이 texture의 CPU 사슬과 byte까지 같은지다(렌더 텍스처가 없으면 false).
    bool HasContentOf(const TerrainRenderTexture& texture) noexcept {
        const Texture* found = FindTexture(texture.RenderTexture());
        const Span<const uint8> chain = texture.MipChain();
        return found != nullptr && found->pixels.Size() == chain.Size() &&
               platform::MemoryEquals(found->pixels.Data(), chain.Data(), chain.Size());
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
    bool failEditorDisplay = false;
    bool failPolyteMesh = false;
    ErrorCode polyteMeshError = ErrorCode::OutOfMemory;
    int32 failRegionMip = -1;
    // None이 아니면 RequestGrassMap이 이 오류로 실패한다.
    ErrorCode failGrassMap = ErrorCode::None;
    Array<GrassRequest> grassRequests{TerrainAllocator()};
    // None이 아니면 DrawToTarget이 이 오류로 실패한다.
    ErrorCode failDrawToTarget = ErrorCode::None;
    Array<TargetDraw> targetDraws{TerrainAllocator()};
    uint32 lastGrassRequest = 0;
    uint32 grassCancels = 0;
    // UpdateTextureRegion이 올린 texel 수(모든 mip)와 잘못된 사각형의 수다.
    usize uploadedTexels = 0;
    uint32 badRegions = 0;
    Texture textures[MaxItems]{};
    usize textureCount = 0;
    Item components[MaxItems]{};
    usize componentCount = 0;
    SendCall calls[MaxCalls]{};
    usize callCount = 0;
    // 모르는(사라진 연결의) handle로 부른 수다.
    uint32 unknownHandles = 0;

private:
    Texture* FindTexture(SlotHandle handle) noexcept {
        for (usize index = 0; index < textureCount; ++index) {
            if (textures[index].handle == handle) {
                return &textures[index];
            }
        }

        return nullptr;
    }

    void Record(SendCall call) noexcept {
        REQUIRE(callCount < MaxCalls);
        CHECK(connected);
        calls[callCount++] = call;
    }

    static void StoreCustomData(Item& item, Span<const float> values) noexcept {
        REQUIRE(values.Size() <= render::RenderMaxCustomPrimitiveData);
        item.customDataCount = values.Size();
        for (usize index = 0; index < values.Size(); ++index) {
            item.customData[index] = values[index];
        }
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
        REQUIRE(desc.weightmaps.Size() <= MaxItemWeightmaps &&
                desc.virtualTexture.textures.Size() <= render::RenderMaxVirtualTexturesPerInstance);
        item.weightmapCount = desc.weightmaps.Size();
        for (usize index = 0; index < item.weightmapCount; ++index) {
            item.weightmaps[index] = desc.weightmaps[index];
        }

        item.virtualTextureCount = desc.virtualTexture.textures.Size();
        for (usize index = 0; index < item.virtualTextureCount; ++index) {
            item.virtualTextures[index] = desc.virtualTexture.textures[index];
        }

        item.desc.weightmaps = {};
        item.desc.virtualTexture.textures = {};
        item.desc.lodToMaterial = {};
        item.desc.mipToMipMaxDeltas = {};
        item.desc.heightBlocks = {};
        StoreCustomData(item, desc.customPrimitiveData);
        item.desc.customPrimitiveData = {};
    }

    uint32 lastIndex = 0;
};

} // namespace rocks::test::terrain_render_send
