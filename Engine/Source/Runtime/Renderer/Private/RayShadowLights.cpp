#include <Renderer/RayShadowLights.h>

#include <Core/Math/MathUtility.h>
#include <Renderer/LightGrid.h>
#include <Renderer/RayShadowSettings.h>
#include <Renderer/RenderLightTable.h>
#include <Renderer/RenderView.h>

namespace rocks::render {

namespace {

// 광원 데이터에서 contact shadow·층의 칸이다(LightGrid.h의 표).
constexpr uint32 LightContactRow = 9;

// 고를 광원 하나와 그 순서다.
struct Candidate {
    RayShadowLight light;
    double importance = 0.0;
};

bool KindEnabled(RenderLightKind kind, const RayShadowSettings& settings) noexcept {
    switch (kind) {
    case RenderLightKind::Directional:
        return settings.directional;
    case RenderLightKind::Point:
        return settings.point;
    case RenderLightKind::Spot:
        return settings.spot;
    case RenderLightKind::Rect:
        return settings.rect;
    }

    return false;
}

uint32 SampleCount(const RenderLightDesc& light, const RayShadowSettings& settings) noexcept {
    const uint32 wanted =
        settings.samples < 0 ? light.rayShadowSamples : static_cast<uint32>(settings.samples);
    return wanted < RenderLightMaxRayShadowSamples ? wanted : RenderLightMaxRayShadowSamples;
}

} // namespace

bool LightTracesRayShadow(const RenderLightDesc& light, bool castShadows,
                          const RayShadowSettings& settings) noexcept {
    const bool wanted =
        light.rayShadow == RenderRayShadowMode::Enabled ||
        (light.rayShadow == RenderRayShadowMode::UseProjectSetting && settings.enabled);
    return castShadows && wanted && KindEnabled(light.kind, settings) &&
           SampleCount(light, settings) > 0;
}

bool RayShadowLightHasSize(const RenderLightDesc& light) noexcept {
    switch (light.kind) {
    case RenderLightKind::Directional:
        return light.sourceRadius * light.shadowSourceAngleFactor > 0.0f;
    case RenderLightKind::Point:
    case RenderLightKind::Spot:
        return light.sourceRadius > 0.0f || light.sourceLength > 0.0f;
    case RenderLightKind::Rect:
        return true;
    }

    return false;
}

bool ViewReadsRayShadows(const RenderView& view) noexcept {
    return view.renderPath == RenderPath::Deferred && view.lighting && view.directLighting &&
           !view.IsViewModePass() && !view.pathTraced;
}

Result<void> SelectRayShadowLights(const RenderView& view, const ViewLights& lights,
                                   const RenderLightTable& table, const RayShadowSettings& settings,
                                   ViewLightGrid& grid, Array<RayShadowLight>& out,
                                   uint32& dropped) noexcept {
    out.Clear();
    dropped = 0;
    Candidate kept[RayShadowMaxLights];
    const usize limit = math::Min(settings.maxLights, RayShadowMaxLights);
    usize count = 0;
    const uint32 total = grid.directionalCount + grid.localCount;
    for (uint32 index = 0; index < total; ++index) {
        const bool directional = index < grid.directionalCount;
        const uint32 row =
            directional ? lights.directional[index] : lights.local[index - grid.directionalCount];
        const RenderLightDesc& light = table.Desc(row);
        const float packedFlags =
            grid.forwardLightData[index * ForwardLightFloat4Count + ForwardLightFlagsRow].z;
        const uint32 flags = static_cast<uint32>(packedFlags + 0.5f);
        // 그림자가 구운 mask뿐인 광원은 동적 그림자가 없다(Docs/Design/RayScene 7.1절).
        const bool castsDynamicShadows =
            (flags & ForwardLightFlagShadows) != 0 && (flags & ForwardLightFlagMaskOnly) == 0;
        if (!LightTracesRayShadow(light, castsDynamicShadows, settings)) {
            continue;
        }

        Candidate candidate;
        candidate.light.id = table.IdOf(row);
        candidate.light.lightIndex = index;
        candidate.light.kind = light.kind;
        candidate.light.samples = SampleCount(light, settings);
        candidate.light.transmission = (flags & ForwardLightFlagTransmission) != 0;
        candidate.light.sourceScale = directional ? light.shadowSourceAngleFactor : 1.0f;
        candidate.light.denoise = RayShadowLightHasSize(light);
        // 지역 광원은 1을 넘지 않으므로 방향광이 늘 먼저다.
        const double distance = (light.position - view.cameraLocation).Length();
        candidate.importance =
            directional ? 2.0
                        : light.attenuationRadius / math::Max(distance, light.attenuationRadius);
        // 번호 순서로 오므로 같은 값은 뒤에 넣는다.
        usize place = count;
        while (place > 0 && kept[place - 1].importance < candidate.importance) {
            --place;
        }

        if (place >= limit) {
            ++dropped;
            continue;
        }

        if (count == limit) {
            ++dropped;
        } else {
            ++count;
        }

        for (usize slot = count - 1; slot > place; --slot) {
            kept[slot] = kept[slot - 1];
        }

        kept[place] = candidate;
    }

    if (auto reserved = out.TryEnsureCapacity(count); !reserved) {
        return reserved;
    }

    for (usize layer = 0; layer < count; ++layer) {
        const RayShadowLight& light = kept[layer].light;
        if (auto pushed = out.TryPushBack(light); !pushed) {
            return pushed;
        }

        float& cell =
            grid.forwardLightData[light.lightIndex * ForwardLightFloat4Count + LightContactRow].w;
        cell = PackRayShadowCell(cell > 0.5f, static_cast<uint32>(layer) + 1);
    }

    return Result<void>::Success();
}

} // namespace rocks::render
