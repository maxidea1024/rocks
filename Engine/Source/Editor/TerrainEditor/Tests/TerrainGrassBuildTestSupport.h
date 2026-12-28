#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectRegistry.h>
#include <Progress/ProgressHub.h>
#include <Progress/ProgressSnapshot.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Components/TerrainComponent.h>
#include <Terrain/Edit/TerrainCollisionMap.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Edit/TerrainGrassMapKey.h>
#include <Terrain/Grass/TerrainGrassMap.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/World/TerrainMergeBatch.h>
#include <Terrain/World/TerrainRenderRequests.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/Grass/TerrainGrassBuilder.h>
#include <TerrainEditor/Grass/TerrainGrassMapRenderer.h>
#include <TerrainEditor/Grass/TerrainGrassMaterialSource.h>
#include <TerrainMaterial/TerrainGrassMaterial.h>
#include <TestSupport/Test.h>
#include <World/World.h>

#include "TerrainEditorTestSupport.h"

// grass map 만들기 시험의 가짜 렌더러와 머티리얼, 장면이다(Docs/Design/Terrain 6.8.7절 4). 빌더와
// 편집 World 서비스의 시험이 함께 쓴다.
namespace rocks::test::terrain_editor::grass_build_support {

inline constexpr uint64 GrassGuidHigh = 0x6772617373627569ull;
inline constexpr AssetId GrassGround{Guid{GrassGuidHigh, 1}};
inline constexpr AssetId GrassBare{Guid{GrassGuidHigh, 2}};
inline constexpr AssetId GrassUnsaved{Guid{GrassGuidHigh, 3}};
inline constexpr AssetId GrassMeadowType{Guid{GrassGuidHigh, 4}};
inline constexpr AssetId GrassStone{Guid{GrassGuidHigh, 5}};
inline constexpr AssetId GrassStoneSurface{Guid{GrassGuidHigh, 6}};
// GrassGround의 출력 번호다. 1번은 이름이 빈 자리다.
inline constexpr uint32 GrassMeadowIndex = 0;
inline constexpr uint32 GrassRockIndex = 2;
inline constexpr uint32 GrassWeightCount = 3;
// 가짜 렌더러가 평면 i에 채우는 weight는 이 값 + i다.
inline constexpr uint8 GrassFakeWeight = 100;

// 머티리얼 답을 정해 둔 소스다. GrassGround는 Meadow와 Rock을 내고 GrassBare는 내지 않는다.
// GrassStone은 grass 없이 물리 머티리얼 둘(GrassStoneSurface, 기본 재질)을 정한다. GrassUnsaved는
// isSaved가 참이 될 때까지 NotReady이고 그 뒤에는 GrassGround와 같다.
class GrassTable final : public TerrainGrassMaterialSource {
public:
    GrassTable() noexcept {
        CHECK(Add("Meadow", GrassMeadowType, GrassMeadowIndex));
        CHECK(Add("Rock", AssetId{}, GrassRockIndex));
        CHECK(stone.physicalMaterials.TryPushBack(GrassStoneSurface) &&
              stone.physicalMaterials.TryPushBack(AssetId{}));
        bare.hash.bytes[1] = 1;
        stone.hash.bytes[1] = 2;
        SetHash(1);
    }

    uint64 Refresh() noexcept override {
        return revision;
    }

    Result<const TerrainGrassMaterial*> Find(const AssetId& material) noexcept override {
        using Found = Result<const TerrainGrassMaterial*>;
        if (material == GrassUnsaved && !isSaved) {
            return Found::Failure(ErrorCode::NotReady);
        }

        if (material == GrassGround || material == GrassUnsaved) {
            return Found::Success(&ground);
        }

        if (material == GrassStone) {
            return Found::Success(&stone);
        }

        return Found::Success(material == GrassBare ? &bare : nullptr);
    }

    // GrassGround의 내용이 바뀐 것처럼 한다.
    void SetHash(uint8 value) noexcept {
        ground.hash = ContentHash{};
        ground.hash.bytes[0] = value;
        ++revision;
    }

    bool Add(StringView name, const AssetId& type, uint32 index) noexcept {
        TerrainGrassMaterialOutput output;
        output.grassType = type;
        output.index = index;
        return output.name.TryAssign(name) && ground.outputs.TryPushBack(Move(output));
    }

    TerrainGrassMaterial ground;
    TerrainGrassMaterial bare;
    TerrainGrassMaterial stone;
    uint64 revision = 1;
    bool isSaved = false;
};

// 요청을 적어 두고 시험이 시킬 때 결과를 내는 렌더러다.
class FakeGrassRenderer final : public TerrainGrassMapRenderer {
public:
    struct Request {
        uint64 ticket = 0;
        ObjectHandle component{};
        AssetId material{};
        uint32 weightCount = 0;
        bool readsPhysicalMaterial = false;
        // 요청할 때의 병합 높이다.
        Array<uint16> heights{TerrainAllocator()};
    };

    bool IsAvailable(const World& world) const noexcept override {
        (void)world;
        return isAvailable;
    }

    uint64 LoadingCount(const World& world) const noexcept override {
        (void)world;
        const uint32 left = waits < loadingUntilWaits ? loadingUntilWaits - waits : 0;
        return isLoadingStuck ? 1 : left;
    }

    bool IsPostponed(const World& world) const noexcept override {
        (void)world;
        return isPostponed;
    }

    Result<uint64> Begin(World& world, const TerrainGrassMapRequest& request) noexcept override {
        ++begins;
        const bool isBusy = waits < singleUntilWaits && !waiting.IsEmpty();
        if (isRefusingAll || isBusy || request.component == refused || acceptsLeft == 0) {
            return Result<uint64>::Failure(refusal);
        }

        --acceptsLeft;
        const uint64 ticket = ++lastTicket;
        Request started{ticket, request.component, request.material, request.weightCount,
                        request.readsPhysicalMaterial};
        CHECK(world.With<TerrainComponent>(
            request.component, [&](const TerrainComponent& value) noexcept {
                CHECK(started.heights.TryAppend(value.EditData()->merged.heights.View()));
            }));
        CHECK(waiting.TryPushBack(Move(started)));
        return Result<uint64>::Success(ticket);
    }

    void Cancel(uint64 ticket) noexcept override {
        for (usize index = 0; index < waiting.Size(); ++index) {
            if (waiting[index].ticket == ticket) {
                CHECK(waiting.TryRemoveAt(index, 1));
                ++cancels;
                return;
            }
        }

        // 이미 끝낸 것은 Take하지 않은 결과에 있다.
        for (usize index = 0; index < done.Size(); ++index) {
            if (done[index].ticket == ticket) {
                CHECK(done.TryRemoveAt(index, 1));
                ++cancels;
                return;
            }
        }
    }

    bool Take(World& world, TerrainGrassMapResult& out) noexcept override {
        (void)world;
        if (done.IsEmpty()) {
            return false;
        }

        out = Move(done[0]);
        CHECK(done.TryRemoveAt(0, 1));
        return true;
    }

    void Wait(World& world) noexcept override {
        (void)world;
        ++waits;
        if (changedAtFirstWait != nullptr) {
            changedAtFirstWait->SetHash(changedHash);
            changedAtFirstWait = nullptr;
        }

        if (isCancelling) {
            // RequestCancelAllTopLevel은 뒤에 시작하는 작업까지 취소한다.
            uint64 cursor = 0;
            ProgressSnapshot snapshot(TerrainAllocator());
            CHECK(ProgressHub::Get().Snapshot(snapshot, cursor));
            for (const ProgressTaskView& task : snapshot.tasks) {
                CHECK(ProgressHub::Get().RequestCancel(task.id));
            }

            return;
        }

        if (waits == loseAtWait) {
            isAvailable = false;
            return;
        }

        if (isStuck) {
            return;
        }

        CompleteAll(waitError);
        if (waitErrorsLeft != 0 && --waitErrorsLeft == 0) {
            waitError = ErrorCode::None;
        }
    }

    // 시작한 요청을 모두 끝낸다. 높이는 요청할 때의 병합 높이 + raised, 물리 머티리얼 번호는 모두
    // surface다. error가 있으면 실패로 끝낸다.
    void CompleteAll(ErrorCode error = ErrorCode::None) noexcept {
        for (const Request& request : waiting) {
            TerrainGrassMapResult result;
            result.ticket = request.ticket;
            result.error = error;
            if (error == ErrorCode::None) {
                CHECK(result.heights.TryAppend(request.heights.View()));
                CHECK(result.weights.TryResize(OpsVertices * request.weightCount));
                for (uint16& height : result.heights) {
                    height = static_cast<uint16>(height + raised);
                }

                CHECK(result.physicalMaterials.TryResize(request.readsPhysicalMaterial ? OpsVertices
                                                                                       : 0));
                for (uint8& number : result.physicalMaterials) {
                    number = surface;
                }

                for (usize index = 0; index < result.weights.Size(); ++index) {
                    result.weights[index] =
                        static_cast<uint8>(GrassFakeWeight + index / OpsVertices);
                }
            }

            CHECK(done.TryPushBack(Move(result)));
        }

        waiting.Clear();
    }

    Array<Request> waiting{TerrainAllocator()};
    Array<TerrainGrassMapResult> done{TerrainAllocator()};
    uint64 lastTicket = 0;
    uint32 begins = 0;
    uint32 cancels = 0;
    uint32 waits = 0;
    // 머티리얼이 표면을 옮긴 높이다(heightmap 단위).
    uint16 raised = 0;
    // 모든 정점의 물리 머티리얼 번호다.
    uint8 surface = 1;
    // 이 component의 Begin은 refusal로 거부한다.
    ObjectHandle refused{};
    // 모든 Begin을 거부한다.
    bool isRefusingAll = false;
    // 이만큼만 받고 그 뒤의 Begin은 거부한다.
    uint32 acceptsLeft = NumericLimits<uint32>::Max();
    // Wait가 이 횟수가 될 때까지는 요청을 하나만 받고 나머지를 거부한다.
    uint32 singleUntilWaits = 0;
    ErrorCode refusal = ErrorCode::NotFound;
    // Wait가 내는 결과의 오류다. waitErrorsLeft번 뒤에는 성공한다(0이면 계속 이 값).
    ErrorCode waitError = ErrorCode::None;
    uint32 waitErrorsLeft = 0;
    // Wait가 이 횟수가 될 때까지는 읽는 중이라고 답한다. 남은 수는 Wait마다 하나씩 준다.
    uint32 loadingUntilWaits = 0;
    // 읽는 것이 하나 남은 채 나아가지 않는다.
    bool isLoadingStuck = false;
    // 새 내용이 다음 프레임에 온다고 답한다.
    bool isPostponed = false;
    // 있으면 다음 Wait가 그 소스의 GrassGround를 changedHash로 바꾼다.
    GrassTable* changedAtFirstWait = nullptr;
    uint8 changedHash = 0;
    // 이 번째 Wait에서 장치를 잃은 것처럼 결과 없이 IsAvailable이 거짓이 된다(0이면 잃지 않는다).
    uint32 loseAtWait = 0;
    // Wait가 결과를 내지 않는다.
    bool isStuck = false;
    // Wait가 결과 대신 진행 창의 취소를 누른다.
    bool isCancelling = false;
    bool isAvailable = true;
};

// World의 지형에 남은 병합과 렌더 자료 예약을 비운다. 처리를 마친 것처럼 보인다.
inline bool DropRequests(World& world) noexcept {
    auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    TerrainMergeBatch merges;
    TerrainRenderRequests renders;
    return subsystem != nullptr && subsystem->TakeMergeRequests(OpsTerrainGuid(), merges) &&
           subsystem->TakeRenderRequests(OpsTerrainGuid(), renders);
}

// component의 정점 0에 병합 높이를 쓰고, 병합을 마친 것처럼 알린다.
inline bool SetMergedHeight(World& world, ObjectHandle component, uint16 height) noexcept {
    auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    auto written = world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
        value.EditData()->merged.heights[0] = height;
    });
    return subsystem != nullptr && written &&
           subsystem->NotifyMergedDataChanged(OpsTerrainGuid(), component,
                                              TerrainMergeKind::Heightmap) &&
           DropRequests(world);
}

// component에 저장된 grass map의 사본이다.
struct StoredGrass {
    ContentHash key{};
    SharedPtr<const TerrainGrassMap> map;
    SharedPtr<const TerrainCollisionMap> collision;
    usize typeCount = 0;
};

inline StoredGrass ReadGrass(World& world, ObjectHandle component) noexcept {
    StoredGrass stored;
    CHECK(world.With<TerrainComponent>(component, [&](const TerrainComponent& value) noexcept {
        stored.key = value.EditData()->grass.key;
        stored.map = value.EditData()->grass.map;
        stored.collision = value.EditData()->grass.collision;
        stored.typeCount = value.grassTypes.Size();
    }));
    return stored;
}

// component의 지금 병합 결과와 머티리얼 해시의 생성 키다. bakesHeight는 지형이 머티리얼의 높이를
// 굽는지다.
inline ContentHash CurrentKey(World& world, ObjectHandle component, const ContentHash& material,
                              bool bakesHeight = false) noexcept {
    ContentHash key{};
    CHECK(world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
        auto made = TerrainGrassMapKey({*value.EditData(), material, bakesHeight});
        CHECK(made);
        key = made ? made.Value() : ContentHash{};
    }));
    return key;
}

// 주인과 region에 component가 하나씩 있는 지형과 그 빌더다. 머티리얼은 GrassGround다.
struct GrassScene {
    GrassScene() noexcept {
        builder.SetRenderer(&renderer);
        ready = editor.ready && SetMaterial(GrassGround);
    }

    World& GetWorld() noexcept {
        return editor.GetWorld();
    }

    ObjectHandle Owner() const noexcept {
        return editor.scene.component;
    }

    ObjectHandle Region() const noexcept {
        return editor.scene.regionComponent;
    }

    // 주인과 region의 지형 머티리얼을 바꾼다.
    bool SetMaterial(const AssetId& material) noexcept {
        bool isSet = true;
        const ObjectHandle proxies[] = {editor.scene.owner, editor.scene.region};
        for (const ObjectHandle proxy : proxies) {
            isSet =
                isSet && GetWorld().With<TerrainProxy>(proxy, [&](TerrainProxy& value) noexcept {
                    value.terrainMaterial.asset = material;
                    return value.ResendRenderValues();
                });
        }

        return isSet && DropRequests(GetWorld());
    }

    // 주인과 region이 머티리얼의 높이를 충돌에 굽는지 바꾼다.
    bool SetBakesHeight(bool bakes) noexcept {
        bool isSet = true;
        const ObjectHandle proxies[] = {editor.scene.owner, editor.scene.region};
        for (const ObjectHandle proxy : proxies) {
            isSet =
                isSet && GetWorld().With<TerrainProxy>(proxy, [&](TerrainProxy& value) noexcept {
                    value.bakeMaterialPositionOffsetIntoCollision = bakes;
                    return value.ResendRenderValues();
                });
        }

        return isSet && DropRequests(GetWorld());
    }

    StoredGrass Read(ObjectHandle component) noexcept {
        return ReadGrass(GetWorld(), component);
    }

    // 두 component의 map을 모두 만든다.
    bool BuildAll() noexcept {
        builder.Tick();
        renderer.CompleteAll();
        builder.Tick();
        return builder.PendingCount() == 0 && Read(Owner()).map && Read(Region()).map;
    }

    EditorScene editor{OpsLayerCount, false, true};
    GrassTable table;
    FakeGrassRenderer renderer;
    TerrainGrassBuilder builder{editor.GetWorld(), editor.History(), table};
    bool ready = false;
};

} // namespace rocks::test::terrain_editor::grass_build_support

#endif // ROCKS_WITH_EDITOR_DATA
