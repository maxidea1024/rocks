#include <Renderer/RenderTerrainEditorDisplays.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderTypes.h>

namespace rocks::render {

namespace {

// 표시 머티리얼을 그릴 수 있는가다. 받을 수 없으면 reported를 켜고 한 번 알린다. 텍스처나 셰이더
// 컴파일을 기다리는 머티리얼은 곧 그릴 수 있으므로 알리지 않는다. 컴파일 실패는 머티리얼 테이블이
// 머티리얼마다 이미 알렸다.
TerrainMaterialPick PickTerrainDisplayMaterial(uint32 row, RenderMaterialId id,
                                               const RenderMaterialTable& materials, bool overlay,
                                               bool& reported) noexcept {
    TerrainMaterialPick pick;
    const RenderMaterial* material = materials.Find(id);
    if (material == nullptr || material->verdict == RenderMaterialVerdict::Wait ||
        material->reason == RenderMaterialReason::Compiling) {
        pick.outcome = TerrainMaterialOutcome::Wait;
        return pick;
    }

    if (material->reason == RenderMaterialReason::CompileFailed) {
        return pick;
    }

    const material::MaterialShaderTraitsFixed& traits = material->traits;
    const bool translucent = TranslucentPassNeeded(traits);
    const bool fits = traits.domain == MaterialDomain::Surface &&
                      (overlay ? translucent : !translucent && !SingleLayerWaterPassNeeded(traits));
    if (material->verdict == RenderMaterialVerdict::Draw && fits && material->terrainReady) {
        pick.outcome = TerrainMaterialOutcome::Draw;
        pick.id = id;
        pick.material = material;
        return pick;
    }

    if (!reported) {
        reported = true;
        const RenderMaterialReason reason = material->verdict != RenderMaterialVerdict::Draw
                                                ? material->reason
                                                : RenderMaterialReason::NoTerrainShaders;
        Log::Error(LogRenderer,
                   "Terrain row {Row} cannot use material {Material}:{Generation} as an editor "
                   "{Role}: {Reason}",
                   row, id.slot.index, id.slot.generation,
                   StringView(overlay ? "overlay" : "base material"),
                   fits ? StringView(RenderMaterialReasonName(reason))
                        : StringView(overlay ? "it is not a translucent surface material"
                                             : "it is not an opaque or masked surface material"));
    }

    return pick;
}

} // namespace

RenderTerrainEditorDisplays::RenderTerrainEditorDisplays(Allocator& allocator) noexcept
    : allocator_(&allocator), displays_(allocator) {
}

void RenderTerrainEditorDisplays::AddUsers(const Display& display,
                                           RenderMaterialTable& materials) noexcept {
    for (const RenderMaterialId material : display.base) {
        materials.AddUser(material);
    }

    for (const TerrainEditorOverlay& overlay : display.overlays) {
        materials.AddUser(overlay.material);
    }
}

void RenderTerrainEditorDisplays::RemoveUsers(const Display& display,
                                              RenderMaterialTable& materials) noexcept {
    for (const RenderMaterialId material : display.base) {
        materials.RemoveUser(material);
    }

    for (const TerrainEditorOverlay& overlay : display.overlays) {
        materials.RemoveUser(overlay.material);
    }
}

Result<void> RenderTerrainEditorDisplays::Set(uint32 row,
                                              Span<const RenderMaterialId> baseMaterials,
                                              Span<const TerrainEditorOverlay> overlays,
                                              RenderMaterialTable& materials) noexcept {
    if (baseMaterials.IsEmpty() && overlays.IsEmpty()) {
        Remove(row, materials);
        return Result<void>::Success();
    }

    // 새 표시를 모두 만든 뒤 바꾼다(실패하면 앞 표시가 남는다).
    auto made = UniquePtr<Display>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    Display& display = *made.Value();
    if (auto copied = display.base.TryAppend(baseMaterials); !copied) {
        return copied;
    }

    if (auto copied = display.overlays.TryAppend(overlays); !copied) {
        return copied;
    }

    if (auto resized = display.baseReported.TryResize(baseMaterials.Size()); !resized) {
        return resized;
    }

    if (auto resized = display.overlayReported.TryResize(overlays.Size()); !resized) {
        return resized;
    }

    UniquePtr<Display>* previous = displays_.Find(row);
    if (previous != nullptr) {
        AddUsers(display, materials);
        RemoveUsers(**previous, materials);
        *previous = Move(made.Value());
        return Result<void>::Success();
    }

    if (auto reserved = displays_.Reserve(displays_.Count() + 1); !reserved) {
        return reserved;
    }

    AddUsers(display, materials);
    // 용량을 확보했으므로 넣기는 실패하지 않는다.
    (void)displays_.Insert(row, Move(made.Value()));
    return Result<void>::Success();
}

void RenderTerrainEditorDisplays::Remove(uint32 row, RenderMaterialTable& materials) noexcept {
    const Display* display = Find(row);
    if (display == nullptr) {
        return;
    }

    RemoveUsers(*display, materials);
    (void)displays_.Erase(row);
}

void RenderTerrainEditorDisplays::Clear(RenderMaterialTable& materials) noexcept {
    displays_.ForEach([&materials](const uint32&, UniquePtr<Display>& display) noexcept {
        RemoveUsers(*display, materials);
    });
    displays_.Clear();
}

const RenderTerrainEditorDisplays::Display*
RenderTerrainEditorDisplays::Find(uint32 row) const noexcept {
    const UniquePtr<Display>* found = displays_.IsEmpty() ? nullptr : displays_.Find(row);
    return found != nullptr ? found->Get() : nullptr;
}

TerrainMaterialPick
RenderTerrainEditorDisplays::ChooseBase(uint32 row, uint32 lod,
                                        const RenderMaterialTable& materials) const noexcept {
    const Display* display = Find(row);
    if (display == nullptr || display->base.IsEmpty()) {
        return TerrainMaterialPick{};
    }

    const usize index = math::Min(static_cast<usize>(lod), display->base.Size() - 1);
    return PickTerrainDisplayMaterial(row, display->base[index], materials, false,
                                      display->baseReported[index]);
}

uint32 RenderTerrainEditorDisplays::OverlayCount(uint32 row) const noexcept {
    const Display* display = Find(row);
    return display != nullptr ? static_cast<uint32>(display->overlays.Size()) : 0u;
}

TerrainMaterialPick
RenderTerrainEditorDisplays::ChooseOverlay(uint32 row, uint32 index,
                                           const RenderMaterialTable& materials) const noexcept {
    const Display* display = Find(row);
    if (display == nullptr || index >= display->overlays.Size()) {
        return TerrainMaterialPick{};
    }

    return PickTerrainDisplayMaterial(row, display->overlays[index].material, materials, true,
                                      display->overlayReported[index]);
}

bool RenderTerrainEditorDisplays::OverlayWireframe(uint32 row, uint32 index) const noexcept {
    const Display* display = Find(row);
    return display != nullptr && index < display->overlays.Size() &&
           display->overlays[index].wireframe;
}

} // namespace rocks::render
