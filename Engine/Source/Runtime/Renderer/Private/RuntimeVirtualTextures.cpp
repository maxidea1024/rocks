#include <Renderer/RuntimeVirtualTextures.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Graphics/Device.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderData/RenderVirtualTextureVolumeDesc.h>
#include <Renderer/RenderVirtualTextureVolumeTable.h>
#include <Renderer/RendererLog.h>
#include <Renderer/RuntimeVirtualTextureSpace.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/VirtualTextureDamage.h>
#include <Renderer/VirtualTextureGpu.h>

#include "PersistentError.h"

// 볼륨에서 런타임 가상 텍스처를 만들고 바꾼다(Docs/Design/VirtualTexture 5.5절, UE
// FRuntimeVirtualTextureSceneProxy).
namespace rocks::render {

namespace {

bool SameTransform(const Transform& left, const Transform& right) noexcept {
    return left.rotation == right.rotation && left.translation == right.translation &&
           left.scale == right.scale;
}

// 만들 수 있는지를 정하는 값이 같은지다. 자리만 옮긴 것은 같다.
bool SameRoom(const RuntimeVirtualTextureShape& left,
              const RuntimeVirtualTextureShape& right) noexcept {
    return left.layout == right.layout && left.tiles == right.tiles &&
           left.maxLevel == right.maxLevel && left.values.isAdaptive == right.values.isAdaptive;
}

RuntimeVirtualTextureShape ShapeOf(const graphics::Device& device,
                                   const RenderVirtualTextureVolumeDesc& volume,
                                   const RuntimeVirtualTextureSettings& settings) noexcept {
    RuntimeVirtualTextureShape shape;
    shape.values = volume.values;
    shape.localToWorld = volume.localToWorld;
    shape.layout = ChooseRuntimeVirtualTextureLayout(device, volume.values);
    shape.tiles = RuntimeVirtualTextureTiles(volume.values, volume.localToWorld.scale.x,
                                             volume.localToWorld.scale.y,
                                             settings.TileCountBias(volume.scalabilityGroup));
    shape.maxLevel = RuntimeVirtualTextureMaxLevel(volume.values, shape.tiles);
    return shape;
}

VirtualTextureDesc SystemDescOf(const RenderSceneId& scene,
                                const RuntimeVirtualTextureShape& shape) noexcept {
    VirtualTextureDesc desc;
    desc.scene = scene;
    desc.columns = static_cast<uint32>(shape.tiles.x);
    desc.rows = static_cast<uint32>(shape.tiles.y);
    desc.maxLevel = shape.maxLevel;
    desc.priority = static_cast<uint8>(RuntimeVirtualTexturePriority(shape.values));
    desc.continuousUpdate = shape.values.continuousUpdate;
    desc.isAdaptive = shape.values.isAdaptive;
    return desc;
}

// 테두리를 더한 페이지 폭의 비율을 축마다 페이지 크기의 비율로 바꾼다. 거리는 두 축에서 같고
// 페이지는 정사각형이 아닐 수 있다.
Vec2 PageMarginOf(const RuntimeVirtualTextureShape& shape, float pageMargin) noexcept {
    if (!(pageMargin > 0.0f)) {
        return Vec2(0.0f, 0.0f);
    }

    const VirtualTexturePoolLayout& pool = shape.layout.pool;
    const RuntimeVirtualTextureSpace space(shape.localToWorld);
    const double across =
        pageMargin * (1.0 + 2.0 * static_cast<double>(pool.border) / pool.tileSize);
    // 크기가 0인 축이 있는 볼륨은 범위를 전체로 바꾼 뒤다(RuntimeVirtualTextureDamageRegion).
    const double width = space.size.x / shape.tiles.x;
    const double height = space.size.y / shape.tiles.y;
    const double down = height > 0.0 ? across * width / height : 0.0;
    return Vec2(static_cast<float>(across), static_cast<float>(down));
}

void ReportCreated(RenderVirtualTextureId texture,
                   const RuntimeVirtualTextureShape& shape) noexcept {
    constexpr uint64 BytesPerMegabyte = 1024 * 1024;
    const VirtualTexturePoolLayout& pool = shape.layout.pool;
    Log::Info(
        LogRenderer,
        "Runtime virtual texture {Asset}: {Content}, {Columns} x {Rows} tiles of {TileSize} "
        "texels, {LayerCount} layers from {Format}, compression {Compression}, {PageTable} page "
        "table, {Megabytes} MB if every tile was in memory",
        texture.asset, VirtualTextureContentName(shape.values.content), shape.tiles.x,
        shape.tiles.y, pool.tileSize, pool.layerCount, graphics::PixelFormatName(pool.layers[0]),
        RuntimeVirtualTextureCompressionName(shape.layout.compression),
        shape.values.isAdaptive ? "adaptive" : "plain",
        RuntimeVirtualTextureByteCount(pool, shape.tiles, shape.maxLevel) / BytesPerMegabyte);
}

} // namespace

bool RuntimeVirtualTextureShape::operator==(
    const RuntimeVirtualTextureShape& other) const noexcept {
    return values == other.values && SameTransform(localToWorld, other.localToWorld) &&
           layout == other.layout && tiles == other.tiles && maxLevel == other.maxLevel;
}

Optional<VirtualTextureRegion>
RuntimeVirtualTextureDamageRegion(const Transform& localToWorld,
                                  const Box<double>& world) noexcept {
    Box<double> local = Box<double>::Empty();
    for (uint32 corner = 0; corner < 8; ++corner) {
        const Vec3d point((corner & 1u) != 0 ? world.max.x : world.min.x,
                          (corner & 2u) != 0 ? world.max.y : world.min.y,
                          (corner & 4u) != 0 ? world.max.z : world.min.z);
        const auto inside = localToWorld.TryInverseTransformPoint(point);
        if (!inside) {
            return VirtualTextureRegion{};
        }

        local = local.ExpandedToInclude(inside.Value());
    }

    if (local.max.z < 0.0 || local.min.z > 1.0) {
        return {};
    }

    VirtualTextureRegion region;
    region.min = Vec2d(local.min.x, local.min.y);
    region.max = Vec2d(local.max.x, local.max.y);
    return region;
}

Optional<VirtualTextureRegion> RuntimeVirtualTextureRegion(const Transform& localToWorld,
                                                           const Box<double>& world) noexcept {
    const Optional<VirtualTextureRegion> touched =
        RuntimeVirtualTextureDamageRegion(localToWorld, world);
    if (!touched || touched->max.x < 0.0 || touched->max.y < 0.0 || touched->min.x > 1.0 ||
        touched->min.y > 1.0) {
        return {};
    }

    VirtualTextureRegion region;
    region.min = Vec2d(math::Max(touched->min.x, 0.0), math::Max(touched->min.y, 0.0));
    region.max = Vec2d(math::Min(touched->max.x, 1.0), math::Min(touched->max.y, 1.0));
    return region;
}

RuntimeVirtualTextures::RuntimeVirtualTextures(Allocator& allocator,
                                               RuntimeVirtualTexturePainter& painter) noexcept
    : allocator_(&allocator), painter_(&painter), entries_(allocator), preloads_(allocator) {
}

const RuntimeVirtualTextures::Entry*
RuntimeVirtualTextures::Find(const RenderSceneId& scene,
                             RenderVirtualTextureId texture) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.scene == scene && entry.texture == texture) {
            return &entry;
        }
    }

    return nullptr;
}

RuntimeVirtualTextures::Entry*
RuntimeVirtualTextures::Find(const RenderSceneId& scene, RenderVirtualTextureId texture) noexcept {
    for (Entry& entry : entries_) {
        if (entry.scene == scene && entry.texture == texture) {
            return &entry;
        }
    }

    return nullptr;
}

VirtualTextureId RuntimeVirtualTextures::Visible(const RenderSceneId& scene,
                                                 RenderVirtualTextureId texture) const noexcept {
    const Entry* entry = Find(scene, texture);
    return entry != nullptr && entry->visible ? entry->visible->id : VirtualTextureId{};
}

const RuntimeVirtualTextureSurface*
RuntimeVirtualTextures::VisibleSurface(const RenderSceneId& scene,
                                       RenderVirtualTextureId texture) const noexcept {
    const Entry* entry = Find(scene, texture);
    return entry != nullptr && entry->visible ? &entry->visible->surface : nullptr;
}

VirtualTextureId RuntimeVirtualTextures::Preparing(const RenderSceneId& scene,
                                                   RenderVirtualTextureId texture) const noexcept {
    const Entry* entry = Find(scene, texture);
    return entry != nullptr && entry->preparing ? entry->preparing->id : VirtualTextureId{};
}

uint32 RuntimeVirtualTextures::Count(const RenderSceneId& scene) const noexcept {
    uint32 count = 0;
    for (const Entry& entry : entries_) {
        count += entry.scene == scene && (entry.visible || entry.preparing) ? 1u : 0u;
    }

    return count;
}

void RuntimeVirtualTextures::Invalidate(const RenderSceneId& scene,
                                        const VirtualTextureDamage& damage,
                                        VirtualTextureGpu& textures, uint64 frame) const noexcept {
    const auto mark = [&](RenderVirtualTextureId texture, const VirtualTextureDamage::Area* area,
                          VirtualTextureDirty dirty) noexcept {
        ForEach(scene, texture,
                [&](VirtualTextureId id, const RuntimeVirtualTextureSurface& surface) noexcept {
                    Optional<VirtualTextureRegion> region =
                        area == nullptr ? Optional<VirtualTextureRegion>(VirtualTextureRegion{})
                                        : RuntimeVirtualTextureDamageRegion(
                                              surface.shape.localToWorld, area->box);
                    if (region) {
                        if (area != nullptr) {
                            region->pageMargin = PageMarginOf(surface.shape, area->pageMargin);
                        }

                        textures.Invalidate(id, *region, dirty, frame);
                    }
                });
    };
    if (damage.IsEverything()) {
        for (const Entry& entry : entries_) {
            if (entry.scene == scene) {
                mark(entry.texture, nullptr, VirtualTextureDirty::Normal);
            }
        }

        return;
    }

    for (const VirtualTextureDamage::Texture& texture : damage.Textures()) {
        if (texture.all[1]) {
            mark(texture.texture, nullptr, VirtualTextureDirty::High);
        }

        if (texture.all[0]) {
            mark(texture.texture, nullptr, VirtualTextureDirty::Normal);
        }

        for (const VirtualTextureDamage::Area& area : texture.Areas(true)) {
            mark(texture.texture, &area, VirtualTextureDirty::High);
        }

        for (const VirtualTextureDamage::Area& area : texture.Areas(false)) {
            mark(texture.texture, &area, VirtualTextureDirty::Normal);
        }
    }
}

void RuntimeVirtualTextures::RemoveScene(const RenderSceneId& scene) noexcept {
    for (usize index = entries_.Size(); index > 0; --index) {
        if (entries_[index - 1].scene == scene) {
            (void)entries_.TryRemoveAt(index - 1);
        }
    }

    for (usize index = preloads_.Size(); index > 0; --index) {
        if (preloads_[index - 1].scene == scene) {
            (void)preloads_.TryRemoveAt(index - 1);
        }
    }
}

void RuntimeVirtualTextures::TakePreloads(const RenderSceneId& scene,
                                          Array<VirtualTexturePreloadRequest>& requests) noexcept {
    for (VirtualTexturePreloadRequest& request : requests) {
        Preload preload;
        preload.scene = scene;
        preload.request = request;
        if (auto added = preloads_.TryPushBack(Move(preload)); !added) {
            request.source->Fail(added.Error());
        }
    }

    requests.Clear();
}

bool RuntimeVirtualTextures::AdvancePreload(Preload& preload,
                                            const RenderVirtualTextureVolumeTable& volumes,
                                            bool enabled,
                                            VirtualTextureGpu& textures) const noexcept {
    const VirtualTexturePreloadRequest& request = preload.request;
    if (!request.source->IsWaiting()) {
        textures.CancelPreload(preload.running);
        return true;
    }

    if (!enabled) {
        request.source->Fail(ErrorCode::Unsupported);
        return true;
    }

    const Entry* const entry = Find(preload.scene, request.texture);
    if (entry == nullptr) {
        // 쓰는 볼륨이 있는데 자리가 없으면 다음 Update가 목록에 넣는다.
        if (volumes.FindActive(request.texture) != nullptr) {
            return false;
        }

        request.source->Fail(ErrorCode::NotFound);
        return true;
    }

    if (!entry->visible) {
        if (entry->preparing || entry->error == ErrorCode::None) {
            return false;
        }

        request.source->Fail(entry->error);
        return true;
    }

    // 곧 바뀐다. 지금 것에 만들면 바뀌면서 사라진다.
    if (entry->preparing) {
        return false;
    }

    const VirtualTextureId visible = entry->visible->id;
    if (preload.target == visible) {
        if (textures.System().IsPreloading(preload.running)) {
            return false;
        }

        request.source->Finish();
        return true;
    }

    const Optional<VirtualTextureRegion> region =
        RuntimeVirtualTextureRegion(entry->visible->surface.shape.localToWorld, request.world);
    if (!region) {
        // 볼륨 밖이라 만들 것이 없다.
        request.source->Finish();
        return true;
    }

    auto started = textures.Preload(visible, *region, request.level);
    if (!started) {
        request.source->Fail(started.Error());
        return true;
    }

    preload.target = visible;
    preload.running = started.Value();
    return false;
}

void RuntimeVirtualTextures::UpdatePreloads(const RenderSceneId& scene,
                                            const RenderVirtualTextureVolumeTable& volumes,
                                            bool enabled, VirtualTextureGpu& textures) noexcept {
    for (usize index = 0; index < preloads_.Size();) {
        if (preloads_[index].scene == scene &&
            AdvancePreload(preloads_[index], volumes, enabled, textures)) {
            (void)preloads_.TryRemoveAt(index);
        } else {
            ++index;
        }
    }
}

void RuntimeVirtualTextures::Drop(UniquePtr<Instance>& instance, VirtualTextureGpu& textures,
                                  Array<RenderHandle>& retired) noexcept {
    if (!instance) {
        return;
    }

    textures.Remove(instance->id, retired);
    instance.Reset();
}

void RuntimeVirtualTextures::DropUnused(const RenderSceneId& scene,
                                        const RenderVirtualTextureVolumeTable& volumes,
                                        bool enabled, VirtualTextureGpu& textures,
                                        Array<RenderHandle>& retired) noexcept {
    for (usize index = entries_.Size(); index > 0; --index) {
        Entry& entry = entries_[index - 1];
        if (!(entry.scene == scene) || (enabled && volumes.FindActive(entry.texture) != nullptr)) {
            continue;
        }

        Drop(entry.preparing, textures, retired);
        Drop(entry.visible, textures, retired);
        (void)entries_.TryRemoveAt(index - 1);
    }
}

void RuntimeVirtualTextures::DropUnfillable(const SceneGpuFrame& frame,
                                            UniquePtr<Instance>& instance,
                                            VirtualTextureGpu& textures) noexcept {
    if (!instance) {
        return;
    }

    if (const auto opened = painter_->Open(frame, instance->surface.shape);
        !opened && IsPersistentError(opened.Error())) {
        Drop(instance, textures, frame.retired);
    }
}

Result<void> RuntimeVirtualTextures::Create(const SceneGpuFrame& frame, Entry& entry,
                                            VirtualTextureGpu& textures) noexcept {
    if (auto opened = painter_->Open(frame, entry.wanted); !opened) {
        return opened;
    }

    VirtualTextureDesc desc = SystemDescOf(entry.scene, entry.wanted);
    const VirtualTexturePoolLayout& pool = entry.wanted.layout.pool;
    Result<void> room = textures.CheckRoom(frame.device, pool, desc);
    if (!room && entry.visible) {
        Drop(entry.visible, textures, frame.retired);
        room = textures.CheckRoom(frame.device, pool, desc);
    }

    if (!room) {
        return room;
    }

    const RuntimeVirtualTextureSurface surface{entry.texture, entry.scene, entry.wanted};
    auto instance = UniquePtr<Instance>::TryMake(*allocator_, surface, *painter_);
    if (!instance) {
        return Result<void>::Failure(instance.Error());
    }

    desc.producer = instance.Value().Get();
    auto added = textures.Add(frame.device, pool, desc, frame.number);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    instance.Value()->id = added.Value();
    entry.preparing = Move(instance.Value());
    return Result<void>::Success();
}

void RuntimeVirtualTextures::UpdateEntry(const SceneGpuFrame& frame, Entry& entry,
                                         const RuntimeVirtualTextureShape& shape,
                                         VirtualTextureGpu& textures) noexcept {
    const bool still = entry.wanted == shape;
    if (!SameRoom(entry.wanted, shape)) {
        entry.reported = false;
    }

    entry.wanted = shape;
    DropUnfillable(frame, entry.preparing, textures);
    DropUnfillable(frame, entry.visible, textures);
    if (entry.visible && entry.visible->surface.shape == shape) {
        // 바꾸다가 되돌아왔으면 준비하던 것은 쓸 데가 없다.
        Drop(entry.preparing, textures, frame.retired);
        return;
    }

    if (entry.preparing && textures.System().IsReady(entry.preparing->id)) {
        // 볼륨이 그 사이 움직였어도 보인다. 옛것보다 지금 모양에 가깝고, 버리면 움직이는 볼륨은
        // 끝내 보이지 않는다.
        Drop(entry.visible, textures, frame.retired);
        entry.visible = Move(entry.preparing);
        if (entry.visible->surface.shape == shape) {
            return;
        }
    }

    // 끄는 동안에는 프레임마다 모양이 바뀐다. 멈출 때까지 보이던 것과 준비하던 것을 그대로 둔다.
    if (!still && (entry.visible || entry.preparing)) {
        return;
    }

    if (entry.preparing) {
        if (entry.preparing->surface.shape == shape) {
            return;
        }

        Drop(entry.preparing, textures, frame.retired);
    }

    const Result<void> created = Create(frame, entry, textures);
    entry.error = created ? ErrorCode::None : created.Error();
    if (created) {
        entry.reported = false;
        ReportCreated(entry.texture, shape);
        return;
    }

    // 자리가 나거나 할당에 성공할 때까지 프레임마다 다시 본다.
    Drop(entry.visible, textures, frame.retired);
    if (!entry.reported) {
        entry.reported = true;
        Log::Error(LogRenderer,
                   "Runtime virtual texture {Asset} could not be created ({Columns} x {Rows} tiles "
                   "of {TileSize} texels): {Error}. It keeps {Locked} coarse pages in a pool of "
                   "{Megabytes} MB. Materials that read it see no page",
                   entry.texture.asset, shape.tiles.x, shape.tiles.y, shape.layout.pool.tileSize,
                   ErrorCodeName(created.Error()),
                   VirtualTextureSystem::LockedPageCount(SystemDescOf(entry.scene, shape)),
                   textures.Settings().poolSizeMegabytes);
    }
}

void RuntimeVirtualTextures::Update(const SceneGpuFrame& frame, const RenderSceneId& scene,
                                    const RenderVirtualTextureVolumeTable& volumes,
                                    const RuntimeVirtualTextureSettings& settings,
                                    VirtualTextureGpu& textures) noexcept {
    DropUnused(scene, volumes, settings.enabled, textures, frame.retired);
    if (!settings.enabled) {
        UpdatePreloads(scene, volumes, false, textures);
        return;
    }

    for (const VirtualTextureVolumeChoice& choice : volumes.Choices()) {
        const RenderVirtualTextureVolumeDesc& volume = volumes.Desc(choice.row);
        const RuntimeVirtualTextureShape shape = ShapeOf(frame.device, volume, settings);
        Entry* entry = Find(scene, choice.texture);
        if (entry == nullptr) {
            Entry created;
            created.scene = scene;
            created.texture = choice.texture;
            created.wanted = shape;
            if (auto added = entries_.TryPushBack(Move(created)); !added) {
                // 다음 프레임에 다시 시도한다.
                Log::Error(LogRenderer,
                           "Runtime virtual texture {Asset} could not be listed: "
                           "{Error}",
                           choice.texture.asset, ErrorCodeName(added.Error()));
                continue;
            }

            entry = &entries_[entries_.Size() - 1];
        }

        UpdateEntry(frame, *entry, shape, textures);
    }

    UpdatePreloads(scene, volumes, true, textures);
}

} // namespace rocks::render
