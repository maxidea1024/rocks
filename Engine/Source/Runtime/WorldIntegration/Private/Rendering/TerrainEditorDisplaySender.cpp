#include <WorldIntegration/Rendering/TerrainEditorDisplaySender.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Move.h>
#include <RenderData/TerrainEditorDisplay.h>
#include <World/Materials/RenderMaterialScene.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>

namespace rocks {

namespace {

inline constexpr LogCategory LogTerrainEditorDisplay{"WorldIntegration.RenderScene"};

} // namespace

TerrainEditorDisplaySender::TerrainEditorDisplaySender(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator) {
}

Result<void> TerrainEditorDisplaySender::UseAll(Materials& materials,
                                                RenderSceneConnection& connection) noexcept {
    if (auto reserved = materials.baseIds.TryEnsureCapacity(materials.base.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = materials.overlayIds.TryEnsureCapacity(materials.overlays.Size());
        !reserved) {
        return reserved;
    }

    // id 수가 잡은 사용자 수다. 도중에 실패하면 잡은 것만 놓는다.
    const auto use = [&connection](const SceneMaterialRef& material,
                                   Array<render::RenderMaterialId>& ids) noexcept -> Result<void> {
        auto used = connection.UseMaterial(material);
        if (!used) {
            return Result<void>::Failure(used.Error());
        }

        return ids.TryPushBack(used.Value());
    };
    for (const SceneMaterialRef& material : materials.base) {
        if (auto used = use(material, materials.baseIds); !used) {
            ReleaseAll(materials, connection);
            return used;
        }
    }

    for (const SceneTerrainOverlay& overlay : materials.overlays) {
        if (auto used = use(overlay.material, materials.overlayIds); !used) {
            ReleaseAll(materials, connection);
            return used;
        }
    }

    return Result<void>::Success();
}

void TerrainEditorDisplaySender::ReleaseBase(Materials& materials,
                                             RenderSceneConnection& connection) noexcept {
    for (usize index = 0; index < materials.baseIds.Size(); ++index) {
        connection.UnuseMaterial(materials.base[index]);
    }

    materials.base.Clear();
    materials.baseIds.Clear();
}

void TerrainEditorDisplaySender::ReleaseAll(Materials& materials,
                                            RenderSceneConnection& connection) noexcept {
    ReleaseBase(materials, connection);
    for (usize index = 0; index < materials.overlayIds.Size(); ++index) {
        connection.UnuseMaterial(materials.overlays[index].material);
    }

    materials.overlays.Clear();
    materials.overlayIds.Clear();
}

Result<void> TerrainEditorDisplaySender::Set(SlotHandle component,
                                             Span<const SceneMaterialRef> baseMaterials,
                                             Span<const SceneTerrainOverlay> overlays,
                                             RenderSceneConnection& connection) noexcept {
    for (const SceneMaterialRef& material : baseMaterials) {
        if (material.IsNull()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (const SceneTerrainOverlay& overlay : overlays) {
        if (overlay.material.IsNull()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    UniquePtr<Entry>* found = entries_.Find(component.index);
    const bool empty = baseMaterials.IsEmpty() && overlays.IsEmpty();
    if (found == nullptr && empty) {
        return Result<void>::Success();
    }

    // 새 머티리얼을 먼저 잡는다(같은 머티리얼이 사용자 0을 지나 적재가 취소되지 않는다).
    Materials next(allocator_);
    if (auto copied = next.base.TryAppend(baseMaterials); !copied) {
        return copied;
    }

    if (auto copied = next.overlays.TryAppend(overlays); !copied) {
        return copied;
    }

    if (found == nullptr) {
        if (auto reserved = entries_.Reserve(entries_.Count() + 1); !reserved) {
            return reserved;
        }

        auto made = UniquePtr<Entry>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto used = UseAll(next, connection); !used) {
            return used;
        }

        made.Value()->component = component;
        made.Value()->next = Move(next);
        made.Value()->dirty = true;
        // 용량을 확보했으므로 넣기는 실패하지 않는다.
        (void)entries_.Insert(component.index, Move(made.Value()));
        return Result<void>::Success();
    }

    if (auto used = UseAll(next, connection); !used) {
        return used;
    }

    Entry& entry = **found;
    ReleaseAll(entry.next, connection);
    entry.next = Move(next);
    entry.dirty = true;
    entry.ready = false;
    if (empty && entry.sent.base.IsEmpty() && entry.sent.overlays.IsEmpty()) {
        // 렌더러에 간 표시가 없으므로 없앨 것도 없다.
        (void)entries_.Erase(component.index);
    }

    return Result<void>::Success();
}

void TerrainEditorDisplaySender::Remove(SlotHandle component,
                                        RenderSceneConnection& connection) noexcept {
    UniquePtr<Entry>* found = entries_.Find(component.index);
    if (found == nullptr || (*found)->component != component) {
        return;
    }

    ReleaseAll((*found)->next, connection);
    ReleaseAll((*found)->sent, connection);
    (void)entries_.Erase(component.index);
}

void TerrainEditorDisplaySender::Prepare(RenderSceneConnection& connection,
                                         const RenderMaterialScene& runtimeMaterials) noexcept {
    const auto nameOf = [&runtimeMaterials](const SceneMaterialRef& material) noexcept {
        return material.IsRuntime() ? runtimeMaterials.RuntimeMaterialParent(material.runtime)
                                    : material.asset;
    };
    const auto failed = [&connection](const SceneMaterialRef& material, bool& ready) noexcept {
        MaterialRenderInfo info;
        if (!connection.FindMaterial(material, info)) {
            ready = false;
            return false;
        }

        ready = ready && (info.state == MaterialRenderState::Ready ||
                          info.state == MaterialRenderState::Failed);
        return info.state == MaterialRenderState::Failed;
    };
    entries_.ForEach([&](const uint32&, UniquePtr<Entry>& held) noexcept {
        Entry& entry = *held;
        if (!entry.dirty || entry.ready) {
            return;
        }

        bool ready = true;
        Materials& next = entry.next;
        // 실패한 머티리얼은 뺀다. 엔진 기본 머티리얼로 바꾸면 지형을 덮는다. 바탕은 LOD 번호가
        // 밀리지 않게 목록째 비운다.
        for (usize index = 0; index < next.base.Size(); ++index) {
            if (failed(next.base[index], ready)) {
                Log::Warning(LogTerrainEditorDisplay,
                             "Terrain editor base material {Asset} could not be loaded; the "
                             "terrain keeps its own materials",
                             nameOf(next.base[index]));
                ReleaseBase(next, connection);
                break;
            }
        }

        usize kept = 0;
        for (usize index = 0; index < next.overlays.Size(); ++index) {
            if (failed(next.overlays[index].material, ready)) {
                Log::Warning(LogTerrainEditorDisplay,
                             "Terrain editor overlay material {Asset} could not be loaded; the "
                             "overlay is not drawn",
                             nameOf(next.overlays[index].material));
                connection.UnuseMaterial(next.overlays[index].material);
                continue;
            }

            next.overlays[kept] = next.overlays[index];
            next.overlayIds[kept++] = next.overlayIds[index];
        }

        (void)next.overlays.TryResize(kept);
        (void)next.overlayIds.TryResize(kept);
        entry.ready = ready;
    });
}

Result<Span<const render::RenderTerrainEditorDisplayUpdate>>
TerrainEditorDisplaySender::Build(FrameArena& arena, RenderSceneConnection& connection,
                                  Span<const uint32> addedComponents) noexcept {
    using Updates = Span<const render::RenderTerrainEditorDisplayUpdate>;
    const usize capacity = PendingCount();
    if (capacity == 0) {
        return Result<Updates>::Success(Updates{});
    }

    auto updates = arena.TryNewArray<render::RenderTerrainEditorDisplayUpdate>(capacity);
    if (!updates) {
        return Result<Updates>::Failure(updates.Error());
    }

    usize count = 0;
    Result<void> built = Result<void>::Success();
    entries_.ForEach([&](const uint32& index, UniquePtr<Entry>& held) noexcept {
        Entry& entry = *held;
        if (!built || !entry.dirty || !entry.ready || index >= addedComponents.Size() ||
            addedComponents[index] != entry.component.generation) {
            return;
        }

        bool sendable = true;
        for (const SceneMaterialRef& material : entry.next.base) {
            sendable = sendable && connection.IsMaterialSendable(material);
        }

        for (const SceneTerrainOverlay& overlay : entry.next.overlays) {
            sendable = sendable && connection.IsMaterialSendable(overlay.material);
        }

        if (!sendable) {
            return;
        }

        auto base = arena.TryNewArray<render::RenderMaterialId>(entry.next.baseIds.Size());
        auto overlays =
            arena.TryNewArray<render::TerrainEditorOverlay>(entry.next.overlayIds.Size());
        if (!base || !overlays) {
            built = Result<void>::Failure(!base ? base.Error() : overlays.Error());
            return;
        }

        for (usize slot = 0; slot < entry.next.baseIds.Size(); ++slot) {
            base.Value()[slot] = entry.next.baseIds[slot];
        }

        for (usize slot = 0; slot < entry.next.overlayIds.Size(); ++slot) {
            overlays.Value()[slot] = render::TerrainEditorOverlay{
                entry.next.overlayIds[slot], entry.next.overlays[slot].wireframe};
        }

        updates.Value()[count++] = render::RenderTerrainEditorDisplayUpdate{
            render::RenderTerrainId{entry.component}, base.Value(), overlays.Value()};
        entry.inFlight = true;
    });
    if (!built) {
        return Result<Updates>::Failure(built.Error());
    }

    return Result<Updates>::Success(Updates(updates.Value().Data(), count));
}

void TerrainEditorDisplaySender::Commit(bool accepted, RenderSceneConnection& connection) noexcept {
    bool anyEmpty = false;
    entries_.ForEach([&](const uint32&, UniquePtr<Entry>& held) noexcept {
        Entry& entry = *held;
        if (!entry.inFlight) {
            return;
        }

        entry.inFlight = false;
        if (!accepted) {
            return;
        }

        // 렌더러가 새 표시를 가졌다. 앞 표시의 머티리얼을 놓고 새 표시의 사용자를 넘겨받는다.
        ReleaseAll(entry.sent, connection);
        entry.sent = Move(entry.next);
        entry.next = Materials(allocator_);
        entry.dirty = false;
        entry.ready = false;
        anyEmpty = anyEmpty || (entry.sent.base.IsEmpty() && entry.sent.overlays.IsEmpty());
    });
    if (anyEmpty) {
        // 순회가 끝났으므로 실패하지 않는다.
        (void)entries_.EraseIf([](const uint32&, const UniquePtr<Entry>& held) noexcept {
            const Entry& entry = *held;
            return !entry.dirty && entry.sent.base.IsEmpty() && entry.sent.overlays.IsEmpty();
        });
    }
}

void TerrainEditorDisplaySender::Clear(RenderSceneConnection& connection) noexcept {
    entries_.ForEach([&connection](const uint32&, UniquePtr<Entry>& held) noexcept {
        ReleaseAll(held->next, connection);
        ReleaseAll(held->sent, connection);
    });
    entries_.Clear();
}

usize TerrainEditorDisplaySender::PendingCount() const noexcept {
    usize count = 0;
    entries_.ForEach([&count](const uint32&, const UniquePtr<Entry>& held) noexcept {
        count += held->dirty ? 1u : 0u;
    });
    return count;
}

} // namespace rocks
