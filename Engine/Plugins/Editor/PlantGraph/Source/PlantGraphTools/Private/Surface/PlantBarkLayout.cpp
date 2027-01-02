// 나무껍질 시트의 띠를 놓는다(Docs/Design/Foliage 20.5절).
#include <Core/Math/MathUtility.h>
#include <PlantGraphTools/Surface/PlantBarkLayout.h>

namespace rocks::plant {

namespace {

PlantBarkFault CheckStrip(const PlantBarkStrip& strip) noexcept {
    if (strip.textures.IsEmpty()) {
        return PlantBarkFault::EmptyStrip;
    }

    for (usize at = 0; at < strip.textures.Size(); ++at) {
        const PlantBarkTexture& texture = strip.textures[at];
        if (texture.channel == PlantBarkChannel::Custom && texture.customName.IsEmpty()) {
            return PlantBarkFault::UnnamedChannel;
        }

        for (usize before = 0; before < at; ++before) {
            if (texture.IsSameChannel(strip.textures[before])) {
                return PlantBarkFault::RepeatedChannel;
            }
        }
    }

    return PlantBarkFault::None;
}

} // namespace

PlantBarkProblem CheckPlantBark(const PlantBarkSheetSettings& settings) noexcept {
    if (settings.strips.IsEmpty()) {
        return {.fault = PlantBarkFault::NoStrips};
    }

    for (usize at = 0; at < settings.strips.Size(); ++at) {
        const PlantBarkFault fault = CheckStrip(settings.strips[at]);
        if (fault != PlantBarkFault::None) {
            return {.fault = fault, .strip = static_cast<uint32>(at)};
        }
    }

    return {};
}

Result<void> PlacePlantBark(const PlantBarkSheetSettings& settings,
                            Span<const PlantImageSize> sizes, Array<PlantBarkArea>& areas,
                            PlantBarkProblem& problem) noexcept {
    areas.Clear();
    problem = {};
    const double side = PixelsOf(settings.resolution);
    // 반올림한 경계가 아니라 너비를 더한다. 그래야 띠가 많아도 밀리지 않는다.
    double end = 0.0;
    for (usize at = 0; at < settings.strips.Size(); ++at) {
        const PlantBarkStrip& strip = settings.strips[at];
        PlantBarkArea area;
        area.left = at == 0 ? 0 : areas[at - 1].right;
        end += static_cast<double>(strip.width) * side * sizes[at].width / sizes[at].height;
        problem.strip = static_cast<uint32>(at);
        if (math::Floor(end + 0.5) > side) {
            problem.fault = PlantBarkFault::TooWide;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        area.right = static_cast<uint32>(math::Floor(end + 0.5));
        const auto margin = static_cast<uint32>(
            math::Floor(static_cast<double>(strip.padding) * (area.right - area.left) + 0.5));
        area.innerLeft = area.left + margin;
        area.innerRight = area.right - margin;
        if (area.innerRight < area.innerLeft + static_cast<uint32>(strip.tilesAround)) {
            problem.fault = PlantBarkFault::TooNarrow;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto added = areas.TryPushBack(area); !added) {
            return added;
        }
    }

    problem = {};
    return Result<void>::Success();
}

} // namespace rocks::plant
