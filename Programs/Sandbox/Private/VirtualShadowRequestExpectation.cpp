#include "VirtualShadowRequestExpectation.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <Platform/PlatformMath.h>
#include <RenderData/MaterialEnums.h>
#include <Renderer/VirtualShadowDetail.h>
#include <Renderer/VirtualShadowProjection.h>
#include <Renderer/VirtualShadowTables.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/VirtualShadowPageLayout.h>

namespace sandbox {

using namespace rocks;
using namespace rocks::render;
using namespace rocks::render::virtual_shadow_layout;

namespace virtual_shadow_request_expectation {

// 길이의 비(0–1)와 로그 값에서 GPU의 float 오차로 뒤집힐 수 있는 폭이다.
constexpr double RatioTolerance = 1.0e-4;
constexpr double LevelTolerance = 1.0e-3;
constexpr double LevelSlack[] = {-LevelTolerance, LevelTolerance};
// texel 자리의 오차다.
constexpr double TexelTolerance = 0.05;
// 페이지의 가장자리에서 이 안이면 이웃 페이지도 요청한다(VirtualShadowRequest.rsf).
constexpr double Border = 0.05 * VirtualShadowPageTexels;
// mask 한 칸(uint)의 bit가 모두 켜진 값이다.
constexpr uint32 AllCells = NumericLimits<uint32>::Max();
constexpr uint8 Required = 1;
constexpr uint8 Allowed = 2;

uint32 BitCount(uint32 value) noexcept {
    uint32 count = 0;
    for (; value != 0; value &= value - 1) {
        ++count;
    }

    return count;
}

bool IsModel(uint32 model, ShadingModel wanted) noexcept {
    return model == static_cast<uint32>(wanted);
}

} // namespace virtual_shadow_request_expectation

VirtualShadowRequestExpectation::VirtualShadowRequestExpectation(Allocator& allocator) noexcept
    : requests_(allocator), mask_(allocator) {
}

Result<void> VirtualShadowRequestExpectation::Begin(const VirtualShadowMapList& maps,
                                                    const Vec3d& camera, bool orthographic,
                                                    bool includeCoarseOnly) noexcept {
    maps_ = &maps;
    camera_ = camera;
    orthographic_ = orthographic;
    includeCoarseOnly_ = includeCoarseOnly;
    requests_.Clear();
    mask_.Clear();
    if (auto sized = requests_.TryResize(maps.Blocks().Size() * VirtualShadowBlockCells); !sized) {
        return sized;
    }

    return mask_.TryResize(maps.FlagWords());
}

VirtualShadowRequestExpectation::Answer
VirtualShadowRequestExpectation::AnswerOf(double margin, double tolerance) noexcept {
    if (margin > tolerance) {
        return Answer::Yes;
    }

    return margin < -tolerance ? Answer::No : Answer::Either;
}

VirtualShadowRequestExpectation::Answer VirtualShadowRequestExpectation::Both(Answer a,
                                                                              Answer b) noexcept {
    return static_cast<uint8>(a) < static_cast<uint8>(b) ? a : b;
}

VirtualShadowRequestExpectation::Answer
VirtualShadowRequestExpectation::Receives(const VirtualShadowRequestPixel& pixel,
                                          const Vec3d& toLight,
                                          const RenderLightDesc& light) noexcept {
    using namespace virtual_shadow_request_expectation;
    Answer answer = Answer::Yes;
    const double distance = toLight.Length();
    if (light.kind != RenderLightKind::Directional) {
        answer = AnswerOf(1.0 - distance / light.attenuationRadius, RatioTolerance);
        const double along = Dot(toLight, light.direction) / distance;
        if (light.kind == RenderLightKind::Spot) {
            answer = Both(answer, AnswerOf(along - light.cosOuterCone, RatioTolerance));
        } else if (light.kind == RenderLightKind::Rect) {
            answer = Both(answer, AnswerOf(along, RatioTolerance));
        }
    }

    // 등진 면이 늘 검은 모델만 등진 화소를 뺀다.
    const bool blackBack =
        !pixel.layered &&
        (IsModel(pixel.shadingModel, ShadingModel::DefaultLit) ||
         IsModel(pixel.shadingModel, ShadingModel::Cloth) ||
         (IsModel(pixel.shadingModel, ShadingModel::SubsurfaceProfile) && !light.transmission));
    if (blackBack) {
        const double extent =
            static_cast<double>(light.sourceRadius) + light.softSourceRadius + light.sourceLength;
        answer = Both(answer,
                      AnswerOf((Dot(pixel.normal, toLight) + extent) / distance, RatioTolerance));
    }

    return answer;
}

void VirtualShadowRequestExpectation::PushPlace(uint32 map, uint32 mip,
                                                const Vec2d& texel) noexcept {
    for (uint32 index = 0; index < placeCount_; ++index) {
        if (places_[index].map == map && places_[index].mip == mip) {
            return;
        }
    }

    if (placeCount_ < MaxPlaces) {
        places_[placeCount_++] = {map, mip, texel};
    }
}

VirtualShadowRequestExpectation::Answer
VirtualShadowRequestExpectation::AddPlace(uint32 number,
                                          const VirtualShadowRequestPixel& pixel) noexcept {
    using namespace virtual_shadow_request_expectation;
    const VirtualShadowMap& map = maps_->Maps()[number];
    const Vec4d clip = VirtualShadowClipOf(map.projection, camera_ + pixel.position);
    Answer inside = Answer::Yes;
    if (!map.clipmap) {
        inside = AnswerOf(clip.w / map.projection.nearZ - 1.0, RatioTolerance);
        if (inside == Answer::No) {
            return inside;
        }
    }

    const Vec2d texel = VirtualShadowTexelOf(clip);
    const double edge =
        math::Min(math::Min(texel.x, texel.y),
                  static_cast<double>(VirtualShadowMapTexels) - math::Max(texel.x, texel.y));
    inside = Both(inside, AnswerOf(edge, TexelTolerance));
    if (inside == Answer::No) {
        return inside;
    }

    if (map.clipmap) {
        PushPlace(number, 0, texel);
        return inside;
    }

    const double mip =
        VirtualShadowLocalMip(map.projection, clip.w, pixel.pixelSize, map.detailBias);
    for (const double slack : LevelSlack) {
        const uint32 chosen = static_cast<uint32>(
            math::Clamp(math::FloorToInt32(mip + slack), static_cast<int32>(map.firstMip),
                        static_cast<int32>(VirtualShadowMipCount) - 1));
        PushPlace(number, chosen, texel * (1.0 / static_cast<double>(1u << chosen)));
    }

    return inside;
}

// 화소가 읽는 자리의 후보를 places_에 모은다. 맵이 화소를 담는지를 돌려준다.
VirtualShadowRequestExpectation::Answer
VirtualShadowRequestExpectation::FindPlaces(const VirtualShadowRequestPixel& pixel,
                                            const VirtualShadowRequestLight& light) noexcept {
    using namespace virtual_shadow_request_expectation;
    placeCount_ = 0;
    const VirtualShadowMap& first = maps_->Maps()[light.firstMap];
    if (first.clipmap) {
        const double distance = pixel.position.Length();
        Answer inside = Answer::Yes;
        for (const double slack : LevelSlack) {
            const double bias = first.detailBias + slack;
            const int32 level = orthographic_
                                    ? math::Max(math::FloorToInt32(bias),
                                                VirtualShadowClipmapLevelAt(distance, slack))
                                    : VirtualShadowClipmapLevelAt(distance, bias);
            const int32 step =
                math::Clamp(level - first.level, 0, static_cast<int32>(first.stepsLeft));
            inside = Both(inside, AddPlace(light.firstMap + static_cast<uint32>(step), pixel));
        }

        return inside;
    }

    if (light.desc.kind == RenderLightKind::Spot) {
        return AddPlace(light.firstMap, pixel);
    }

    // 가장 긴 축의 면이다. 두 축이 거의 같으면 두 면이 모두 후보다. 그 경계에서는 어느 면이든 점을
    // 담거나 가장자리에 걸친다.
    const Vec3d away = camera_ + pixel.position - light.desc.position;
    const double axes[6] = {-away.x, away.x, -away.y, away.y, -away.z, away.z};
    double longest = 0.0;
    for (const double axis : axes) {
        longest = math::Max(longest, axis);
    }

    Answer inside = Answer::Yes;
    uint32 faces = 0;
    for (uint32 face = 0; face < 6; ++face) {
        if (axes[face] >= longest * (1.0 - RatioTolerance)) {
            ++faces;
            inside = Both(inside, AddPlace(light.firstMap + face, pixel));
        }
    }

    // 면이 둘이면 한 면의 밖이라는 답이 다른 면까지 빼지 않는다.
    return faces > 1 ? Answer::Either : inside;
}

void VirtualShadowRequestExpectation::MarkPage(const Place& place, const Vec2d& texel,
                                               bool certain) noexcept {
    using namespace virtual_shadow_request_expectation;
    const VirtualShadowMap& map = maps_->Maps()[place.map];
    const uint32 side = VirtualShadowMapPages >> place.mip;
    const double last = static_cast<double>((VirtualShadowMapTexels >> place.mip) - 1);
    const auto pageOf = [last](double value) noexcept {
        return static_cast<uint32>(math::Clamp(value, 0.0, last)) / VirtualShadowPageTexels;
    };
    const uint32 lowX = pageOf(texel.x - TexelTolerance);
    const uint32 lowY = pageOf(texel.y - TexelTolerance);
    const uint32 highX = pageOf(texel.x + TexelTolerance);
    const uint32 highY = pageOf(texel.y + TexelTolerance);
    const bool sure = certain && lowX == highX && lowY == highY;
    for (uint32 y = lowY; y <= highY; ++y) {
        for (uint32 x = lowX; x <= highX; ++x) {
            const uint32 cell =
                map.table + VirtualShadowMipOffset(map.firstMip, place.mip) + y * side + x;
            requests_[cell] |= sure ? static_cast<uint8>(Required | Allowed) : Allowed;
        }
    }
}

void VirtualShadowRequestExpectation::MarkMaskPage(const VirtualShadowMap& map, int32 pageX,
                                                   int32 pageY, bool certain) noexcept {
    using namespace virtual_shadow_request_expectation;
    constexpr int32 Pages = static_cast<int32>(VirtualShadowMapPages);
    if (pageX < 0 || pageY < 0 || pageX >= Pages || pageY >= Pages) {
        return;
    }

    const uint32 place =
        map.mask + static_cast<uint32>(pageY * Pages + pageX) * VirtualShadowMaskWords;
    for (uint32 word = 0; word < VirtualShadowMaskWords; ++word) {
        mask_[place + word].allowed = AllCells;
        mask_[place + word].required = certain ? AllCells : mask_[place + word].required;
    }
}

void VirtualShadowRequestExpectation::MarkMaskCells(const VirtualShadowMap& map, const Vec2d& texel,
                                                    double radius, bool certain) noexcept {
    if (radius < 0.0) {
        return;
    }

    constexpr double Last = static_cast<double>(VirtualShadowMapTexels - 1);
    const auto cellOf = [](double value) noexcept {
        return static_cast<uint32>(math::Clamp(value, 0.0, Last)) / VirtualShadowMaskCellTexels;
    };
    const uint32 highX = cellOf(texel.x + radius);
    const uint32 highY = cellOf(texel.y + radius);
    for (uint32 y = cellOf(texel.y - radius); y <= highY; ++y) {
        for (uint32 x = cellOf(texel.x - radius); x <= highX; ++x) {
            const uint32 page =
                y / VirtualShadowMaskCells * VirtualShadowMapPages + x / VirtualShadowMaskCells;
            const uint32 bit =
                y % VirtualShadowMaskCells * VirtualShadowMaskCells + x % VirtualShadowMaskCells;
            MaskCell& cell = mask_[map.mask + page * VirtualShadowMaskWords + bit / 32];
            cell.allowed |= 1u << (bit % 32);
            cell.required |= certain ? 1u << (bit % 32) : 0u;
        }
    }
}

void VirtualShadowRequestExpectation::MarkMask(const Place& place, bool transmissive,
                                               bool certain) noexcept {
    using namespace virtual_shadow_request_expectation;
    const VirtualShadowMap& map = maps_->Maps()[place.map];
    if (map.mask == VirtualShadowNone) {
        return;
    }

    if (!transmissive) {
        MarkMaskCells(map, place.texel, map.maskRadius + TexelTolerance, false);
        if (certain) {
            MarkMaskCells(map, place.texel, map.maskRadius - TexelTolerance, true);
        }

        return;
    }

    const auto pageOf = [](double value) noexcept {
        return math::FloorToInt32(value / VirtualShadowPageTexels);
    };
    const int32 lowX = pageOf(place.texel.x - TexelTolerance);
    const int32 lowY = pageOf(place.texel.y - TexelTolerance);
    const int32 highX = pageOf(place.texel.x + TexelTolerance);
    const int32 highY = pageOf(place.texel.y + TexelTolerance);
    const bool sure = certain && lowX == highX && lowY == highY;
    for (int32 y = lowY - 1; y <= highY + 1; ++y) {
        for (int32 x = lowX - 1; x <= highX + 1; ++x) {
            MarkMaskPage(map, x, y, sure);
        }
    }
}

void VirtualShadowRequestExpectation::Add(const VirtualShadowRequestPixel& pixel,
                                          const VirtualShadowRequestLight& light) noexcept {
    using namespace virtual_shadow_request_expectation;
    // 여러 겹 화소와 물은 광선 추적 광원의 페이지도 요청한다.
    const bool skipsLight = light.shadowed && maps_->Maps()[light.firstMap].coarseOnly &&
                            !includeCoarseOnly_ && !pixel.layered && !pixel.water;
    if (!light.shadowed || skipsLight || IsModel(pixel.shadingModel, ShadingModel::Unlit)) {
        return;
    }

    const Vec3d toLight = light.desc.kind == RenderLightKind::Directional
                              ? light.desc.direction
                              : light.desc.position - camera_ - pixel.position;
    const Answer received = Receives(pixel, toLight, light.desc);
    if (received == Answer::No) {
        return;
    }

    const Answer inside = FindPlaces(pixel, light);
    const bool certain = received == Answer::Yes && inside == Answer::Yes && placeCount_ == 1;
    const uint32 model = pixel.shadingModel;
    const bool transmissive =
        ((SubsurfaceShadowShadingModels >> model) & 1u) != 0 ||
        (IsModel(model, ShadingModel::SubsurfaceProfile) && light.desc.transmission);
    for (uint32 index = 0; index < placeCount_; ++index) {
        const Place& place = places_[index];
        MarkPage(place, place.texel, certain);
        MarkPage(place, place.texel + pixel.side * Border, certain);
        MarkMask(place, transmissive, certain);
    }
}

VirtualShadowRequestExpectation::Difference
VirtualShadowRequestExpectation::CompareRequests(Span<const uint32> requests) const noexcept {
    using namespace virtual_shadow_request_expectation;
    constexpr uint32 Wanted = VirtualShadowRequested | VirtualShadowRequestDetail;
    Difference difference;
    for (usize cell = 0; cell < requests_.Size(); ++cell) {
        const bool marked = requests[cell] == Wanted;
        const bool required = (requests_[cell] & Required) != 0;
        const bool allowed = (requests_[cell] & Allowed) != 0;
        difference.missing += required && !marked ? 1u : 0u;
        // 두 bit가 함께 켜지지 않은 값도 틀린 것이다.
        difference.unexpected += requests[cell] != 0 && !(marked && allowed) ? 1u : 0u;
        difference.marked += marked ? 1u : 0u;
        difference.uncertain += marked && !required ? 1u : 0u;
    }

    return difference;
}

VirtualShadowRequestExpectation::Difference
VirtualShadowRequestExpectation::CompareMask(Span<const uint32> flags) const noexcept {
    using namespace virtual_shadow_request_expectation;
    Difference difference;
    for (const VirtualShadowMap& map : maps_->Maps()) {
        if (map.mask == VirtualShadowNone) {
            continue;
        }

        // 뒤의 mip들은 페이지를 준 뒤에 이 mip에서 줄여 만든다.
        constexpr uint32 Words =
            VirtualShadowMapPages * VirtualShadowMapPages * VirtualShadowMaskWords;
        for (uint32 word = 0; word < Words; ++word) {
            const MaskCell& cell = mask_[map.mask + word];
            const uint32 bits = flags[map.mask + word];
            difference.missing += BitCount(cell.required & ~bits);
            difference.unexpected += BitCount(bits & ~cell.allowed);
            difference.marked += BitCount(bits);
            difference.uncertain += BitCount(bits & ~cell.required);
        }
    }

    return difference;
}

} // namespace sandbox
