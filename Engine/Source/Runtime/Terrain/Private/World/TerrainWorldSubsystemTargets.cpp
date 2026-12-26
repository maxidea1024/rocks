// 지형의 높이와 weight를 render target에 그린다(Docs/Design/Terrain 17.9절 TN15r2 — UE
// ALandscape::RenderHeightmap·RenderWeightmap·RenderWeightmaps, L/Private/Landscape.cpp:3663–4170).
// 여기서는 지형, 범위와 layer를 찾아 렌더 장면 접점에 넘긴다. 모든 빌드에 있다.
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Render/TerrainRenderTexture.h>
#include <Terrain/Render/TerrainWeightmaps.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/World/TerrainWorldSubsystem.h>

#include "../TerrainLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <World/Terrain/RenderTerrainScene.h>
#include <World/Terrain/SceneTerrainTarget.h>
#include <World/World.h>

namespace rocks {

namespace {

// 끝 정점에서 넓히는 거리다(칸). 대상의 크기가 정점의 수와 같으면 texel 하나가 정점 하나다.
constexpr double TerrainTargetEdgeQuads = 0.5;

// 대상의 세 모서리로 나타낸 범위다(지형 정점 좌표).
struct TerrainTargetCorners {
    Vec2d origin;
    Vec2d right;
    Vec2d down;

    // base에서 시작하는 component가 이 범위에 닿을 수 있는지다. 기운 범위는 감싸는 상자로 본다.
    bool MayTouch(IntVec2 base, int32 size) const noexcept {
        const double lowX = origin.x + math::Min(right.x, 0.0) + math::Min(down.x, 0.0);
        const double lowY = origin.y + math::Min(right.y, 0.0) + math::Min(down.y, 0.0);
        const double highX = origin.x + math::Max(right.x, 0.0) + math::Max(down.x, 0.0);
        const double highY = origin.y + math::Max(right.y, 0.0) + math::Max(down.y, 0.0);
        return lowX < base.x + size + TerrainTargetEdgeQuads &&
               highX > base.x - TerrainTargetEdgeQuads &&
               lowY < base.y + size + TerrainTargetEdgeQuads &&
               highY > base.y - TerrainTargetEdgeQuads;
    }
};

// 그릴 component와 그 텍스처다. 텍스처는 그리는 동안만 쓴다.
struct TerrainTargetContent {
    Array<SceneTerrainTargetComponent> components{TerrainAllocator()};
    Array<SceneTerrainTargetSource> sources{TerrainAllocator()};
    // sources와 같은 순서다. 없는 layer는 null이다.
    Array<SharedPtr<TerrainRenderTexture>> textures{TerrainAllocator()};
    // layer마다 어느 component에든 배치가 있었는지다.
    Array<bool> isFound{TerrainAllocator()};
};

// 텍스처를 쓰는 동안 렌더 장면에 있게 하고, 끝나면 놓는다.
class TerrainTargetTextures {
public:
    explicit TerrainTargetTextures(RenderTerrainScene& scene) noexcept
        : scene_(scene), serial_(scene.ConnectionSerial()) {
    }

    TerrainTargetTextures(const TerrainTargetTextures&) = delete;
    TerrainTargetTextures& operator=(const TerrainTargetTextures&) = delete;

    ~TerrainTargetTextures() noexcept {
        while (count_ > 0) {
            if (const SharedPtr<TerrainRenderTexture>& texture = textures_[--count_]) {
                texture->Release(&scene_, serial_);
            }
        }
    }

    // content의 텍스처를 모두 잡고 handle을 채운다. 실패하면 소멸할 때 잡은 것까지 놓는다.
    Result<void> Acquire(TerrainTargetContent& content) noexcept {
        textures_ = content.textures.View();
        for (; count_ < textures_.Size(); ++count_) {
            if (!textures_[count_]) {
                continue;
            }

            if (auto acquired = textures_[count_]->Acquire(scene_); !acquired) {
                return acquired;
            }

            content.sources[count_].texture = textures_[count_]->RenderTexture();
        }

        return Result<void>::Success();
    }

private:
    RenderTerrainScene& scene_;
    uint64 serial_;
    Span<const SharedPtr<TerrainRenderTexture>> textures_;
    // 앞에서부터 잡은 수다.
    usize count_ = 0;
};

Result<void> AddTerrainTargetSource(TerrainTargetContent& content,
                                    const SharedPtr<TerrainRenderTexture>& texture,
                                    uint32 channel) noexcept {
    SceneTerrainTargetSource source;
    source.channel = channel;
    if (auto added = content.sources.TryPushBack(source); !added) {
        return added;
    }

    return content.textures.TryPushBack(texture);
}

Result<void> AddTerrainTargetHeights(TerrainTargetContent& content,
                                     const TerrainComponent& component, bool isDrawn) noexcept {
    const TerrainHeightmapSlot& slot = component.HeightmapSlot();
    if (isDrawn && !slot.heightmap) {
        // 렌더 자료를 아직 만들지 않았다.
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto added = content.components.TryPushBack(
            SceneTerrainTargetComponent{component.sectionBase, slot.texelOffset, isDrawn});
        !added) {
        return added;
    }

    return AddTerrainTargetSource(content,
                                  isDrawn ? slot.heightmap : SharedPtr<TerrainRenderTexture>(), 0);
}

const TerrainWeightmapAllocation* FindTargetLayer(Span<const TerrainWeightmapAllocation> painted,
                                                  Name layer) noexcept {
    for (const TerrainWeightmapAllocation& allocation : painted) {
        if (allocation.layerName == layer) {
            return &allocation;
        }
    }

    return nullptr;
}

Result<void> AddTerrainTargetWeights(TerrainTargetContent& content,
                                     const TerrainComponent& component, bool isDrawn,
                                     Span<const Name> layers) noexcept {
    const SharedPtr<const TerrainWeightmaps>& weightmaps = component.Weightmaps();
    if (isDrawn && !weightmaps && !component.weightmapLayerAllocations.IsEmpty()) {
        // 칠한 layer가 있는데 텍스처를 아직 만들지 않았다.
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto added = content.components.TryPushBack(
            SceneTerrainTargetComponent{component.sectionBase, IntVec2{}, isDrawn});
        !added) {
        return added;
    }

    // 범위 밖에만 칠한 layer도 이름은 안다.
    const Span<const TerrainWeightmapAllocation> painted =
        weightmaps ? weightmaps->allocations.View() : component.weightmapLayerAllocations.View();
    for (usize layer = 0; layer < layers.Size(); ++layer) {
        SharedPtr<TerrainRenderTexture> texture;
        uint32 channel = 0;
        if (const TerrainWeightmapAllocation* found = FindTargetLayer(painted, layers[layer])) {
            content.isFound[layer] = true;
            if (isDrawn) {
                texture = weightmaps->textures[static_cast<usize>(found->textureIndex)];
                channel = static_cast<uint32>(found->channel);
            }
        }

        if (auto added = AddTerrainTargetSource(content, texture, channel); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// layers가 비면 높이를 담는다. corners에 닿지 않는 component(한 변이 size칸)는 이웃으로만 담는다.
Result<void> CollectTerrainTarget(World& world, Span<const ObjectHandle> components,
                                  const TerrainTargetCorners& corners, int32 size,
                                  Span<const Name> layers, TerrainTargetContent& content) noexcept {
    if (auto sized = content.isFound.TryResize(layers.Size()); !sized) {
        return sized;
    }

    for (const ObjectHandle handle : components) {
        auto added = world.With<TerrainComponent>(
            handle, [&content, &corners, size, layers](TerrainComponent& component) noexcept {
                const bool isDrawn = corners.MayTouch(component.sectionBase, size);
                return layers.IsEmpty()
                           ? AddTerrainTargetHeights(content, component, isDrawn)
                           : AddTerrainTargetWeights(content, component, isDrawn, layers);
            });
        if (!added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

void LogUnknownTargetLayer(World& world, const Guid& terrainGuid, Name layer) noexcept {
    NamePool* pool = world.Objects().Names();
    if (pool != nullptr && !layer.IsNone()) {
        if (auto lease = pool->Acquire(layer)) {
            Log::Error(terrain::LogTerrain,
                       "Terrain {Terrain}: the paint layer '{Layer}' to draw to a render target "
                       "is neither a target layer nor painted on a loaded component",
                       terrainGuid, lease.Value().View());
            return;
        }
    }

    Log::Error(terrain::LogTerrain,
               "Terrain {Terrain}: an unnamed paint layer cannot be drawn to a render target",
               terrainGuid);
}

} // namespace

Optional<TerrainTargetArea>
TerrainWorldSubsystem::LoadedTargetArea(const Guid& terrainGuid) noexcept {
    (void)PruneGone(terrainGuid);
    TerrainInfo* info = FindMutableInfo(terrainGuid);
    IntVec2 minimum;
    IntVec2 maximum;
    if (info == nullptr || !info->ComponentBounds(minimum, maximum)) {
        return NullOpt;
    }

    const Optional<Transform> frame = FrameOf(*info);
    if (!frame) {
        return NullOpt;
    }

    const double size = info->ComponentSizeQuads();
    TerrainTargetArea area;
    area.toWorld = *frame;
    area.minimum =
        Vec2d(minimum.x * size - TerrainTargetEdgeQuads, minimum.y * size - TerrainTargetEdgeQuads);
    area.maximum = Vec2d((maximum.x + 1.0) * size + TerrainTargetEdgeQuads,
                         (maximum.y + 1.0) * size + TerrainTargetEdgeQuads);
    return area;
}

bool TerrainWorldSubsystem::IsKnownTargetLayer(TerrainInfo& info, Name layer) noexcept {
    if (layer.IsNone()) {
        return false;
    }

    if (const NamePool* pool = world_->Objects().Names()) {
        auto hole = pool->TryFind(EngineTerrainHoleLayerName);
        if (hole && hole.Value() == layer) {
            return true;
        }
    }

    if (info.owner_.IsNull()) {
        return false;
    }

    auto listed = world_->With<TerrainProxy>(info.owner_, [layer](TerrainProxy& owner) noexcept {
        return owner.targetLayers.Contains(layer);
    });
    return listed && listed.Value();
}

Result<void> TerrainWorldSubsystem::RenderToTarget(const Guid& terrainGuid,
                                                   SceneTerrainTarget& wanted,
                                                   Span<const Name> layers,
                                                   const TerrainTargetArea& area) noexcept {
    using Out = Result<void>;
    RenderTerrainScene* scene = world_->GetRenderTerrainScene();
    if (scene == nullptr || scene->ConnectionSerial() == 0) {
        return Out::Failure(ErrorCode::Unsupported);
    }

    (void)PruneGone(terrainGuid);
    TerrainInfo* info = FindMutableInfo(terrainGuid);
    if (info == nullptr) {
        return Out::Failure(ErrorCode::NotFound);
    }

    TerrainTargetCorners corners;
    if (area.IsWholeTerrain()) {
        IntVec2 minimum;
        IntVec2 maximum;
        if (!info->ComponentBounds(minimum, maximum)) {
            return Out::Failure(ErrorCode::NotFound);
        }

        const double size = info->ComponentSizeQuads();
        corners.origin = Vec2d(minimum.x * size - TerrainTargetEdgeQuads,
                               minimum.y * size - TerrainTargetEdgeQuads);
        corners.right =
            Vec2d((maximum.x + 1.0 - minimum.x) * size + 2.0 * TerrainTargetEdgeQuads, 0.0);
        corners.down =
            Vec2d(0.0, (maximum.y + 1.0 - minimum.y) * size + 2.0 * TerrainTargetEdgeQuads);
    } else {
        const Optional<Transform> frame = FrameOf(*info);
        if (!frame) {
            return Out::Failure(ErrorCode::NotFound);
        }

        const auto toVertices = [&frame, &area](double x, double y, Vec2d& out) noexcept {
            auto local =
                frame->TryInverseTransformPoint(area.toWorld.TransformPoint(Vec3d(x, y, 0.0)));
            if (!local) {
                return false;
            }

            out = Vec2d(local.Value().x, local.Value().y);
            return true;
        };
        Vec2d right;
        Vec2d down;
        if (!toVertices(area.minimum.x, area.minimum.y, corners.origin) ||
            !toVertices(area.maximum.x, area.minimum.y, right) ||
            !toVertices(area.minimum.x, area.maximum.y, down)) {
            return Out::Failure(ErrorCode::InvalidArgument);
        }

        corners.right = right - corners.origin;
        corners.down = down - corners.origin;
    }

    Array<ObjectHandle> components(TerrainAllocator());
    if (auto listed = info->ComponentsInRowMajorOrder(components); !listed) {
        return listed;
    }

    TerrainTargetContent content;
    if (auto collected = CollectTerrainTarget(*world_, components.View(), corners,
                                              info->ComponentSizeQuads(), layers, content);
        !collected) {
        return collected;
    }

    for (usize layer = 0; layer < layers.Size(); ++layer) {
        if (!content.isFound[layer] && !IsKnownTargetLayer(*info, layers[layer])) {
            LogUnknownTargetLayer(*world_, terrainGuid, layers[layer]);
            return Out::Failure(ErrorCode::NotFound);
        }
    }

    TerrainTargetTextures textures(*scene);
    if (auto acquired = textures.Acquire(content); !acquired) {
        return acquired;
    }

    wanted.origin = corners.origin;
    wanted.right = corners.right;
    wanted.down = corners.down;
    wanted.subsectionSizeQuads = info->SubsectionSizeQuads();
    wanted.numSubsections = info->NumSubsections();
    wanted.layerCount = static_cast<uint32>(layers.Size());
    wanted.components = content.components.View();
    wanted.sources = content.sources.View();
    auto drawn = scene->DrawToTarget(wanted);
    wanted.components = {};
    wanted.sources = {};
    return drawn;
}

Result<void> TerrainWorldSubsystem::RenderHeightmap(const Guid& terrainGuid,
                                                    const RenderTargetRef& target,
                                                    const TerrainTargetArea& area,
                                                    TerrainHeightChannels channels) noexcept {
    SceneTerrainTarget wanted;
    wanted.target = target;
    wanted.channels = channels;
    return RenderToTarget(terrainGuid, wanted, {}, area);
}

Result<void> TerrainWorldSubsystem::RenderWeightmap(const Guid& terrainGuid,
                                                    const RenderTargetRef& target, Name layer,
                                                    const TerrainTargetArea& area) noexcept {
    return RenderWeightmaps(terrainGuid, target, Span<const Name>(&layer, 1), area);
}

Result<void> TerrainWorldSubsystem::RenderWeightmaps(const Guid& terrainGuid,
                                                     const RenderTargetRef& target,
                                                     Span<const Name> layers,
                                                     const TerrainTargetArea& area) noexcept {
    if (layers.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SceneTerrainTarget wanted;
    wanted.target = target;
    return RenderToTarget(terrainGuid, wanted, layers, area);
}

} // namespace rocks
