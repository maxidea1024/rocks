#pragma once

// 지형 렌더 송신 시험 공용 틀이다(Docs/Design/Terrain 3.10.5절): 부른 순서와 값을 기억하는 가짜
// 지형 렌더 장면, 콘솔 변수를 등록한 설정 문맥과 편집 World, 작은 지형 만들기.
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <RenderData/RenderTerrainDesc.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Render/TerrainConsoleSettings.h>
#include <Terrain/Render/TerrainHeightmap.h>
#include <Terrain/Render/TerrainHeightmapAssignment.h>
#include <Terrain/TerrainAllocator.h>
#include <TestSupport/Test.h>
#include <World/Materials/SceneMaterialRef.h>
#include <World/SceneComponent.generated.h>
#include <World/Terrain/RenderTerrainScene.h>
#include <World/World.h>

#include "TerrainWorldTestSupport.h"

namespace rocks::test::terrain_render_send {

// subsection 하나 7 quad짜리 component다: 영역 8 × 8 texel, mip 4개, LOD 오차 3개.
inline constexpr int32 SendQuads = 7;
inline constexpr int32 SendTexels = SendQuads + 1;
inline constexpr int32 SendMips = 4;
inline constexpr usize SendDeltas = 3;
// 7칸 component는 높이 묶음 하나다.
inline constexpr usize SendBlocks = 1;
inline constexpr double SendStep = 1.0 / 60.0;
inline constexpr uint64 SendGuidHigh = 0x7465727273656e64ull;

// 시험 준비가 실패하면 멈춘다(값을 돌려주는 준비 함수는 REQUIRE를 쓸 수 없다).
template <class Outcome>
void SendMust(const Outcome& outcome) noexcept {
    if (!outcome) {
        platform::Fatal("The terrain render send test setup failed");
    }
}

// 가짜 장면이 받은 호출의 종류다.
enum class SendCall : uint8 {
    AddTexture,
    RemoveTexture,
    UpdateRegion,
    AddComponent,
    UpdateComponent,
    RemoveComponent,
};

// 부른 순서와 마지막 값을 기억하는 지형 렌더 장면이다. handle은 만들 때마다 새 번호이고, Connect가
// 연결을 새로 붙인다(있던 텍스처·component는 사라진다).
class SendFakeScene final : public RenderTerrainScene {
public:
    static constexpr usize MaxCalls = 256;
    static constexpr usize MaxItems = 32;

    struct Item {
        SlotHandle handle{};
        // component의 마지막 값이다(Span은 비운다).
        render::TerrainRenderDesc desc;
        usize materialCount = 0;
        SceneMaterialRef firstMaterial{};
        usize lodCount = 0;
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
              TerrainHeightmap::MipChainByteSize(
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
                                    Span<const SceneMaterialRef> materials,
                                    const SceneMaterialRef&) noexcept override {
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
                                 Span<const SceneMaterialRef> materials,
                                 const SceneMaterialRef&) noexcept override {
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
        item.firstMaterial = materials.IsEmpty() ? SceneMaterialRef{} : materials[0];
        item.lodCount = desc.lodToMaterial.Size();
        item.deltaCount = desc.mipToMipMaxDeltas.Size();
        item.blockCount = desc.heightBlocks.Size();
        item.firstBlock = desc.heightBlocks.IsEmpty() ? Vec2{} : desc.heightBlocks[0];
        item.desc.lodToMaterial = {};
        item.desc.mipToMipMaxDeltas = {};
        item.desc.heightBlocks = {};
    }

    uint32 lastIndex = 0;
};

// spawn할 지형 값이다.
struct SendTerrain {
    uint64 guidLow = 1;
    uint32 lodGroupKey = 0;
    int32 quads = SendQuads;
    Transform root = Transform::Identity();
    AssetId material{};
};

// 주인 지형 하나와 bases마다 component 하나를 만든다. handle은 components 끝에 붙인다.
inline ObjectHandle SendSpawn(World& world, const SendTerrain& desc, Span<const IntVec2> bases,
                              Array<ObjectHandle>& components) noexcept {
    auto spawned = world.SpawnActorDeferred<Terrain>();
    SendMust(spawned);
    const ObjectHandle actor = spawned.Value();
    auto root = world.With<TerrainProxy>(actor, [&](TerrainProxy& proxy) noexcept {
        proxy.terrainGuid = Guid{SendGuidHigh, desc.guidLow};
        proxy.componentSizeQuads = desc.quads;
        proxy.subsectionSizeQuads = desc.quads;
        proxy.numSubsections = 1;
        proxy.lodGroupKey = desc.lodGroupKey;
        proxy.terrainMaterial.asset = desc.material;
        return proxy.SceneRootHandle();
    });
    SendMust(root);
    SendMust(world.With<SceneComponent>(root.Value(), [&](SceneComponent& value) noexcept {
        return value.SetRelativeTransform(desc.root);
    }));
    for (const IntVec2 base : bases) {
        auto added = world.AddComponent<TerrainComponent>(actor);
        SendMust(added);
        SendMust(world.With<TerrainComponent>(added.Value(), [&](TerrainComponent& value) noexcept {
            value.sectionBase = base;
            value.componentSizeQuads = desc.quads;
            value.subsectionSizeQuads = desc.quads;
            value.numSubsections = 1;
            return value.SetRelativeTransform(Transform(
                Quatd::Identity(), TerrainComponent::ExpectedRelativeLocation(base, IntVec2{}),
                Vec3d::One()));
        }));
        SendMust(components.TryPushBack(added.Value()));
    }

    SendMust(world.FinishSpawning(actor));
    return actor;
}

// 로그·설정 문맥·가짜 장면·편집 World다. Ready가 장면을 꽂는다(연결은 시험이 Connect로 붙인다).
struct SendRig {
    SendRig() noexcept
        : settings(test::config::DevelopmentRules()),
          fixture(WorldKind::Editor, true, true, &settings.Context()) {
    }

    bool Ready() noexcept {
        config::ConfigContext& context = settings.Context();
        return terrain::RegisterTerrainConsoleSettings(context).IsOk() && context.Sync().IsOk() &&
               context.CompleteStartup().IsOk() && fixture.Ready() &&
               fixture.world->SetRenderTerrainScene(&scene).IsOk();
    }

    World& GetWorld() noexcept {
        return *fixture.world;
    }

    bool Tick() noexcept {
        return fixture.world->Tick(SendStep).IsOk();
    }

    // 주인 지형 하나와 bases마다 component 하나를 만든다. handle은 components 끝에 붙인다.
    ObjectHandle Spawn(const SendTerrain& desc, Span<const IntVec2> bases,
                       Array<ObjectHandle>& components) noexcept {
        return SendSpawn(*fixture.world, desc, bases, components);
    }

    // component의 멤버 함수·값을 읽는다.
    template <class Function>
    auto On(ObjectHandle component, Function&& function) noexcept {
        return fixture.world->With<TerrainComponent>(component, Forward<Function>(function));
    }

    bool IsSent(ObjectHandle component) noexcept {
        auto sent =
            On(component, [](TerrainComponent& value) noexcept { return value.IsRenderSent(); });
        return sent && sent.Value();
    }

    SendFakeScene scene;
    TerrainTestLogs logs;
    test::config::ConfigFixture settings;
    TerrainTestWorld fixture;
};

// component columns개가 X로 나란히 쓰는 heightmap이다(byte는 모두 value).
inline SharedPtr<TerrainHeightmap> SendHeightmap(int32 columns, uint8 value = 0) noexcept {
    const IntVec2 size(SendTexels * columns, SendTexels);
    Array<uint8> chain(TerrainAllocator());
    SendMust(chain.TryResize(TerrainHeightmap::MipChainByteSize(size, SendMips)));
    for (uint8& texel : chain) {
        texel = value;
    }

    auto made = TerrainHeightmap::Create(size, SendMips, Move(chain));
    SendMust(made);
    return Move(made.Value());
}

// heightmap의 column번째 영역 자리다.
inline TerrainHeightmapSlot SendSlot(const SharedPtr<TerrainHeightmap>& heightmap, int32 column,
                                     double top = 1.0) noexcept {
    TerrainHeightmapSlot slot;
    slot.heightmap = heightmap;
    slot.texelOffset = IntVec2(SendTexels * column, 0);
    slot.localBox = Box<double>(Vec3d(0.0, 0.0, 0.0), Vec3d(SendQuads, SendQuads, top));
    SendMust(slot.mipToMipMaxDeltas.TryResize(SendDeltas));
    for (float& delta : slot.mipToMipMaxDeltas) {
        delta = 0.0f;
    }

    SendMust(slot.heightBlocks.TryResize(SendBlocks));
    slot.heightBlocks[0] = Vec2(0.0f, static_cast<float>(top));
    return slot;
}

// 두 component가 한 텍스처를 나누게 넣는다.
inline Result<void> SendAssignPair(World& world, ObjectHandle terrain,
                                   Span<const ObjectHandle> pair,
                                   const SharedPtr<TerrainHeightmap>& heightmap) noexcept {
    TerrainHeightmapAssignment slots[2];
    for (usize index = 0; index < 2; ++index) {
        slots[index].component = pair[index];
        slots[index].slot = SendSlot(heightmap, static_cast<int32>(index));
    }

    return world.With<TerrainProxy>(terrain, [&](TerrainProxy& proxy) noexcept {
        return proxy.SetHeightmaps(Span<TerrainHeightmapAssignment>(slots));
    });
}

} // namespace rocks::test::terrain_render_send
