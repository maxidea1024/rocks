#include "TerrainTargetPlan.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/DeviceTypes.h>
#include <WorldIntegration/Textures/TerrainTargetFormats.h>

namespace rocks {

namespace {

// 이웃 component가 없는 쪽에서 끝 정점의 값이 이어지는 거리다(칸).
constexpr double EdgeQuads = 0.5;
// 두 변이 이루는 넓이가 변의 곱에 견줘 이보다 작으면 옆에서 본 것이다.
constexpr double MinimumAreaRatio = 1.0e-6;
// 사각형을 이만큼 넓게 잡는다(픽셀). 셰이더가 component 밖의 픽셀을 버리므로 넓어도 된다.
constexpr double ScissorMargin = 1.0 / 64.0;

// 대상의 픽셀과 지형 정점 좌표 사이의 변환이다.
struct TargetMapping {
    Vec2d origin;
    // 픽셀 하나마다 달라지는 정점 좌표다.
    Vec2d alongX;
    Vec2d alongY;
    double determinant = 0.0;

    Vec2d ToVertices(double x, double y) const noexcept {
        return Vec2d(origin.x + alongX.x * x + alongY.x * y,
                     origin.y + alongX.y * x + alongY.y * y);
    }

    Vec2d ToPixels(double x, double y) const noexcept {
        const double localX = x - origin.x;
        const double localY = y - origin.y;
        return Vec2d((alongY.y * localX - alongY.x * localY) / determinant,
                     (alongX.x * localY - alongX.y * localX) / determinant);
    }
};

// component가 맡는 칸 좌표의 범위와 대각선 이웃이다.
struct ComponentExtent {
    double minX = 0.0;
    double minY = 0.0;
    double maxX = 0.0;
    double maxY = 0.0;
    uint32 corners = 0;
};

bool IsFiniteVector(const Vec2d& value) noexcept {
    return math::IsFinite(value.x) && math::IsFinite(value.y);
}

Result<TargetMapping> MapTarget(const SceneTerrainTarget& wanted,
                                const RenderTargetWriteTarget& target) noexcept {
    using Out = Result<TargetMapping>;
    if (!IsFiniteVector(wanted.origin) || !IsFiniteVector(wanted.right) ||
        !IsFiniteVector(wanted.down) || target.width == 0 || target.height == 0) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    const double area = wanted.right.x * wanted.down.y - wanted.right.y * wanted.down.x;
    const double sides =
        math::Sqrt(wanted.right.x * wanted.right.x + wanted.right.y * wanted.right.y) *
        math::Sqrt(wanted.down.x * wanted.down.x + wanted.down.y * wanted.down.y);
    // 넘쳐서 무한이 된 값도 여기서 걸린다.
    if (!math::IsFinite(sides) || !(math::Abs(area) > sides * MinimumAreaRatio)) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    TargetMapping out;
    out.origin = wanted.origin;
    out.alongX = Vec2d(wanted.right.x / target.width, wanted.right.y / target.width);
    out.alongY = Vec2d(wanted.down.x / target.height, wanted.down.y / target.height);
    out.determinant = out.alongX.x * out.alongY.y - out.alongX.y * out.alongY.x;
    return Out::Success(out);
}

// 형식과 차원이 맞는지 보고 층마다 담는 layer의 수를 준다(높이는 0).
Result<uint32> CheckTarget(const SceneTerrainTarget& wanted,
                           const RenderTargetWriteTarget& target) noexcept {
    using Out = Result<uint32>;
    using graphics::TextureDimension;
    if (wanted.layerCount == 0) {
        return target.dimension == TextureDimension::Texture2D &&
                       CanHoldTerrainHeights(target.format, wanted.channels)
                   ? Out::Success(0u)
                   : Out::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 channels = TerrainWeightChannels(target.format);
    const bool isLayered = target.dimension == TextureDimension::Texture2D ||
                           target.dimension == TextureDimension::Texture2DArray;
    if (!isLayered || channels == 0 ||
        uint64{wanted.layerCount} > uint64{channels} * target.slices) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    return Out::Success(channels);
}

// 행 우선(y 다음 x) 순서다.
bool IsBefore(IntVec2 left, IntVec2 right) noexcept {
    return left.y != right.y ? left.y < right.y : left.x < right.x;
}

Result<void> CheckLists(const SceneTerrainTarget& wanted,
                        Span<const render::RenderHandle> textures) noexcept {
    const bool isHeight = wanted.layerCount == 0;
    const usize perComponent = isHeight ? 1u : wanted.layerCount;
    if (wanted.sources.Size() != wanted.components.Size() * perComponent ||
        textures.Size() != wanted.sources.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!wanted.components.IsEmpty() &&
        (wanted.subsectionSizeQuads <= 0 || wanted.numSubsections <= 0)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < textures.Size(); ++index) {
        // 높이가 없는 component를 그리면 구멍이 난다.
        if ((isHeight && textures[index].IsNull() && wanted.components[index].isDrawn) ||
            wanted.sources[index].channel >= render::TerrainTargetSourceCount) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 이웃을 이 순서로 찾는다.
    for (usize index = 1; index < wanted.components.Size(); ++index) {
        if (!IsBefore(wanted.components[index - 1].sectionBase,
                      wanted.components[index].sectionBase)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

bool HasComponentAt(Span<const SceneTerrainTargetComponent> components, IntVec2 base) noexcept {
    usize first = 0;
    usize count = components.Size();
    while (count > 0) {
        const usize half = count / 2;
        if (IsBefore(components[first + half].sectionBase, base)) {
            first += half + 1;
            count -= half + 1;
        } else {
            count = half;
        }
    }

    return first < components.Size() && components[first].sectionBase == base;
}

ComponentExtent ExtentOf(Span<const SceneTerrainTargetComponent> components, IntVec2 base,
                         int32 size) noexcept {
    const auto has = [components, base, size](int32 x, int32 y) noexcept {
        return HasComponentAt(components, IntVec2(base.x + x * size, base.y + y * size));
    };
    ComponentExtent out;
    out.minX = has(-1, 0) ? 0.0 : -EdgeQuads;
    out.minY = has(0, -1) ? 0.0 : -EdgeQuads;
    out.maxX = has(1, 0) ? size : size + EdgeQuads;
    out.maxY = has(0, 1) ? size : size + EdgeQuads;
    out.corners = (has(-1, -1) ? 1u : 0u) | (has(1, -1) ? 2u : 0u) | (has(-1, 1) ? 4u : 0u) |
                  (has(1, 1) ? 8u : 0u);
    return out;
}

// extent를 덮는 대상의 사각형이다. 겹치지 않으면 크기가 0이다.
graphics::ScissorRect ScissorOf(const TargetMapping& mapping, IntVec2 base,
                                const ComponentExtent& extent,
                                const RenderTargetWriteTarget& target) noexcept {
    const double xs[] = {base.x + extent.minX, base.x + extent.maxX};
    const double ys[] = {base.y + extent.minY, base.y + extent.maxY};
    Vec2d low = mapping.ToPixels(xs[0], ys[0]);
    Vec2d high = low;
    for (uint32 corner = 1; corner < 4; ++corner) {
        const Vec2d pixel = mapping.ToPixels(xs[corner & 1u], ys[corner >> 1u]);
        low = Vec2d(math::Min(low.x, pixel.x), math::Min(low.y, pixel.y));
        high = Vec2d(math::Max(high.x, pixel.x), math::Max(high.y, pixel.y));
    }

    // 정수로 바꾸기 전에 대상 안으로 자른다.
    const double width = target.width;
    const double height = target.height;
    const double left = math::Clamp(math::Floor(low.x - ScissorMargin), 0.0, width);
    const double top = math::Clamp(math::Floor(low.y - ScissorMargin), 0.0, height);
    const double right = math::Clamp(math::Ceil(high.x + ScissorMargin), 0.0, width);
    const double bottom = math::Clamp(math::Ceil(high.y + ScissorMargin), 0.0, height);
    graphics::ScissorRect out;
    if (left < right && top < bottom) {
        out.x = static_cast<uint32>(left);
        out.y = static_cast<uint32>(top);
        out.width = static_cast<uint32>(right - left);
        out.height = static_cast<uint32>(bottom - top);
    }

    return out;
}

shader::ShaderFloat4 ToShader(double x, double y, double z, double w) noexcept {
    return {static_cast<float>(x), static_cast<float>(y), static_cast<float>(z),
            static_cast<float>(w)};
}

// 채널을 뺀 나머지 값이다.
render::TerrainTargetDraw MakeDraw(const SceneTerrainTarget& wanted, const TargetMapping& mapping,
                                   const SceneTerrainTargetComponent& component,
                                   const ComponentExtent& extent,
                                   const graphics::ScissorRect& scissor) noexcept {
    render::TerrainTargetDraw draw;
    draw.scissor = scissor;
    // 원점에서 먼 지형도 float로 충분하도록 이 사각형의 첫 픽셀을 기준으로 한다.
    const double pixelX = scissor.x + 0.5;
    const double pixelY = scissor.y + 0.5;
    const Vec2d vertex = mapping.ToVertices(pixelX, pixelY);
    draw.constants.axes =
        ToShader(mapping.alongX.x, mapping.alongY.x, mapping.alongX.y, mapping.alongY.y);
    draw.constants.origin = ToShader(vertex.x - component.sectionBase.x,
                                     vertex.y - component.sectionBase.y, pixelX, pixelY);
    draw.constants.limits = ToShader(extent.minX, extent.minY, extent.maxX, extent.maxY);
    draw.constants.sections = {
        static_cast<uint32>(wanted.subsectionSizeQuads), static_cast<uint32>(wanted.numSubsections),
        static_cast<uint32>(component.texelOffset.x), static_cast<uint32>(component.texelOffset.y)};
    draw.constants.options = {extent.corners, 0u, 0u, 0u};
    return draw;
}

// layer를 담지 않는 채널의 값이다. B까지는 0, 알파는 1이다.
uint32 UnusedChannel(uint32 channel) noexcept {
    return channel == 3 ? render::TerrainTargetChannelOne : render::TerrainTargetChannelZero;
}

render::TerrainTargetHeightEncoding EncodingOf(graphics::PixelFormat format,
                                               TerrainHeightChannels channels) noexcept {
    if (!StoresTerrainHeightInRed(format, channels)) {
        return render::TerrainTargetHeightEncoding::RedGreen;
    }

    return format == graphics::PixelFormat::RGBA16Float
               ? render::TerrainTargetHeightEncoding::RedHalf
               : render::TerrainTargetHeightEncoding::Red;
}

// 층 하나가 담는 첫 layer와 layer의 수다.
struct SliceLayers {
    uint32 first = 0;
    uint32 count = 0;
};

SliceLayers LayersOf(const SceneTerrainTarget& wanted, uint32 slice, uint32 channels) noexcept {
    const uint64 first = uint64{slice} * channels;
    SliceLayers out;
    if (first < wanted.layerCount) {
        out.first = static_cast<uint32>(first);
        out.count = math::Min(wanted.layerCount - out.first, channels);
    }

    return out;
}

// 층 하나의 weight 텍스처와 채널을 draw에 넣는다. 그릴 layer가 하나도 없으면 거짓이다.
bool SetWeights(const SceneTerrainTarget& wanted, usize component, const SliceLayers& layers,
                Span<const render::RenderHandle> textures,
                render::TerrainTargetDraw& draw) noexcept {
    uint32 channels[render::TerrainTargetSourceCount] = {};
    bool hasAny = false;
    for (uint32 index = 0; index < render::TerrainTargetSourceCount; ++index) {
        channels[index] = UnusedChannel(index);
        draw.sources[index] = {};
        if (index >= layers.count) {
            continue;
        }

        const usize source = component * wanted.layerCount + layers.first + index;
        channels[index] = render::TerrainTargetChannelZero;
        if (!textures[source].IsNull()) {
            channels[index] = render::TerrainTargetChannelFirst + wanted.sources[source].channel;
            draw.sources[index] = textures[source];
            hasAny = true;
        }
    }

    draw.constants.channels = {channels[0], channels[1], channels[2], channels[3]};
    return hasAny;
}

// 대상과 겹치는 component 하나다.
struct VisibleComponent {
    usize index = 0;
    render::TerrainTargetDraw draw;
};

} // namespace

Result<void> PlanTerrainTarget(const SceneTerrainTarget& wanted,
                               const RenderTargetWriteTarget& target,
                               Span<const render::RenderHandle> textures,
                               render::TerrainTargetDrawing& out) noexcept {
    const auto channels = CheckTarget(wanted, target);
    if (!channels) {
        return Result<void>::Failure(channels.Error());
    }

    if (auto checked = CheckLists(wanted, textures); !checked) {
        return checked;
    }

    const auto mapping = MapTarget(wanted, target);
    if (!mapping) {
        return Result<void>::Failure(mapping.Error());
    }

    const int32 size = wanted.subsectionSizeQuads * wanted.numSubsections;
    Allocator& allocator = out.draws.GetAllocator();
    Array<VisibleComponent> visible(allocator);
    for (usize index = 0; index < wanted.components.Size(); ++index) {
        const SceneTerrainTargetComponent& component = wanted.components[index];
        if (!component.isDrawn) {
            continue;
        }

        const ComponentExtent extent = ExtentOf(wanted.components, component.sectionBase, size);
        const graphics::ScissorRect scissor =
            ScissorOf(mapping.Value(), component.sectionBase, extent, target);
        if (scissor.width == 0) {
            continue;
        }

        const VisibleComponent item{index,
                                    MakeDraw(wanted, mapping.Value(), component, extent, scissor)};
        if (auto added = visible.TryPushBack(item); !added) {
            return added;
        }
    }

    render::TerrainTargetDrawing drawing(allocator);
    drawing.target = target.handle;
    drawing.desc.dimension = target.dimension;
    drawing.desc.width = target.width;
    drawing.desc.height = target.height;
    drawing.desc.arraySize = target.slices;
    drawing.desc.format = target.format;
    drawing.desc.usage = graphics::TextureUsage::RenderTarget;
    drawing.desc.mipLevels = target.mips;
    drawing.isWeight = wanted.layerCount != 0;
    const uint32 encoding = static_cast<uint32>(EncodingOf(target.format, wanted.channels));
    for (uint32 slice = 0; slice < target.slices; ++slice) {
        const SliceLayers layers = LayersOf(wanted, slice, channels.Value());
        // 지형 밖은 0이다. layer를 담지 않는 알파만 1이다.
        const graphics::ClearColor clear{0.0f, 0.0f, 0.0f, layers.count == 4 ? 0.0f : 1.0f};
        if (auto added = drawing.slices.TryPushBack(clear); !added) {
            return added;
        }

        if (drawing.isWeight && layers.count == 0) {
            continue;
        }

        for (const VisibleComponent& item : visible) {
            render::TerrainTargetDraw draw = item.draw;
            draw.slice = slice;
            if (!drawing.isWeight) {
                draw.sources[0] = textures[item.index];
                draw.constants.channels = {encoding, 0u, 0u, 0u};
            } else if (!SetWeights(wanted, item.index, layers, textures, draw)) {
                continue;
            }

            if (auto added = drawing.draws.TryPushBack(draw); !added) {
                return added;
            }
        }
    }

    out = Move(drawing);
    return Result<void>::Success();
}

} // namespace rocks
