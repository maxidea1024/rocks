#include <Renderer/RendererPolyte.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RendererLog.h>
#include <Shared/PolyteLayout.h>
#include <TraceCapture/TraceCpuScope.h>

namespace rocks::render {

namespace {

constexpr uint64 PolyteSlotBytes = uint64{polyte_layout::PolyteStreamingPageWords} * sizeof(uint32);
constexpr uint32 PolyteSlotsPerMebibyte = static_cast<uint32>(1024ull * 1024ull / PolyteSlotBytes);
// 셰이더가 버퍼를 32 bit byte 위치로 읽는다.
constexpr uint64 PolyteMaxPageBufferBytes = 4ull * 1024ull * 1024ull * 1024ull - PolyteSlotBytes;

} // namespace

RendererPolyte::RendererPolyte(Allocator& allocator) noexcept
    : streaming_(allocator), allocator_(&allocator), sections_(allocator) {
}

void RendererPolyte::SetSettings(const PolyteSettings& settings) noexcept {
    const float quality = settings_.streamingQuality;
    settings_ = settings;
    settings_.streamingQuality = quality;
    streaming_.SetLoadAll(settings.loadAllPages);
    ApplyCapacity();
}

void RendererPolyte::SetCaps(const PolyteCaps& caps) noexcept {
    if (caps_ == caps) {
        return;
    }

    caps_ = caps;
    ApplyCapacity();
}

RenderPolyteUse RendererPolyte::Use() const noexcept {
    return RenderPolyteUse{settings_.enabled && settings_.allowSkinned && IsUsable() &&
                               !unavailable_,
                           settings_.allowMasked, OverrideRules().enabled};
}

PolyteOverrideRules RendererPolyte::OverrideRules() const noexcept {
    return PolyteOverrideRules{IsUsable() && settings_.materialOverrides, settings_.allowMasked,
                               settings_.allowSkinned};
}

uint32 RendererPolyte::PageSlotLimit() const noexcept {
    return static_cast<uint32>(math::Min(caps_.maxBufferBytes, PolyteMaxPageBufferBytes) /
                               PolyteSlotBytes);
}

void RendererPolyte::ApplyCapacity() noexcept {
    const uint32 slots = PageSlotLimit();
    streaming_.SetCapacity(slots,
                           math::Min(settings_.streamingPoolMb * PolyteSlotsPerMebibyte, slots));
}

Result<void> RendererPolyte::Update(uint64 frame) noexcept {
    ROCKS_TRACE_CPU_SCOPE("Renderer.PolyteStreaming");
    streaming_.CollectReleased();
    const bool requested = settings_.enabled && streaming_.HasMeshes();
    const bool usable = HasDeviceSupport();
    if (requested && !usable && !unsupportedReported_) {
        unsupportedReported_ = true;
        Log::Info(LogRenderer, "Polyte {Reason}; its fallback meshes are drawn (reported once)",
                  caps_.supported ? "is drawn by Deferred views, and the project has no Deferred "
                                    "shaders"
                                  : "needs a device with 64-bit image atomics (D3D12 or Vulkan)");
    }

    if (!requested || !usable || unavailable_) {
        if (active_) {
            active_ = false;
            updatedFrame_ = NumericLimits<uint64>::Max();
            streaming_.Reset();
        }

        return Result<void>::Success();
    }

    active_ = true;
    if (frame == updatedFrame_) {
        return Result<void>::Success();
    }

    updatedFrame_ = frame;
    settings_.streamingQuality = streaming_.Quality();
    return streaming_.Update();
}

Result<void> RendererPolyte::UpdateSections(RenderScene& scene, const RenderMeshTable& meshes,
                                            const RenderMaterialTable& materials) noexcept {
    ROCKS_TRACE_CPU_SCOPE("Renderer.PolyteSections");
    PolyteSectionTable* table = FindSections(scene.Id());
    if (table == nullptr) {
        auto created = UniquePtr<SceneSections>::TryMake(*allocator_, *allocator_, scene.Id());
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        table = &created.Value()->table;
        if (auto pushed = sections_.TryPushBack(Move(created.Value())); !pushed) {
            return pushed;
        }
    }

    if (auto updated = table->Update(scene, meshes, materials, settings_.tessellation); !updated) {
        return updated;
    }

    // 장치나 설정이 Polyte를 쓰지 않으면 셰이더가 없는 것이 정상이다.
    if (active_) {
        table->ReportMissingShaders(materials);
    }

    scene.ClearChangedSectionRows();
    return Result<void>::Success();
}

PolyteSectionTable* RendererPolyte::FindSections(RenderSceneId scene) noexcept {
    for (UniquePtr<SceneSections>& entry : sections_) {
        if (entry->scene == scene) {
            return &entry->table;
        }
    }

    return nullptr;
}

const PolyteSectionTable* RendererPolyte::FindSections(RenderSceneId scene) const noexcept {
    for (const UniquePtr<SceneSections>& entry : sections_) {
        if (entry->scene == scene) {
            return &entry->table;
        }
    }

    return nullptr;
}

void RendererPolyte::RemoveScene(RenderSceneId scene) noexcept {
    for (usize index = 0; index < sections_.Size(); ++index) {
        if (sections_[index]->scene == scene) {
            (void)sections_.TryRemoveAt(index);
            return;
        }
    }
}

void RendererPolyte::MarkUnavailable(const char* reason) noexcept {
    if (!unavailable_) {
        unavailable_ = true;
        Log::Error(LogRenderer,
                   "Polyte cannot draw ({Reason}); Polyte meshes are drawn with their fallback "
                   "meshes until the engine shaders are opened again",
                   reason);
    }
}

} // namespace rocks::render
