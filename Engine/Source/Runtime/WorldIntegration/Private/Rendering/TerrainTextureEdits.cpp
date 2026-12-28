#include "TerrainTextureEdits.h"

#include <Core/Math/MathUtility.h>

namespace rocks {

namespace {

// 한 축의 양 끝을 포함하는 구간이다. first가 last보다 크면 비었다.
struct TexelRange {
    int32 first = 0;
    int32 last = -1;

    bool IsEmpty() const noexcept {
        return first > last;
    }
};

// component 영역의 한 축이다. subsection은 칸 수보다 texel이 하나 많아서, 이웃한 두 subsection이
// 경계의 정점을 texel 하나씩으로 나눠 갖는다.
class AreaAxis final {
public:
    AreaAxis(const render::TerrainRenderDesc& desc, int32 origin) noexcept
        : quads_(static_cast<int32>(desc.subsectionSizeQuads)),
          subsections_(static_cast<int32>(desc.numSubsections)), origin_(origin) {
    }

    // mip의 [begin, begin + count) 가운데 이 영역에 있는 texel이다(그 mip의 텍스처 texel).
    TexelRange Clip(uint32 mip, uint32 begin, uint32 count) const noexcept {
        const int32 lastTexel = origin_ + subsections_ * (quads_ + 1) - 1;
        return {math::Max(static_cast<int32>(begin), origin_ >> mip),
                math::Min(static_cast<int32>(begin + count - 1), lastTexel >> mip)};
    }

    // mip의 texel들이 덮는 정점이다.
    TexelRange Vertices(uint32 mip, TexelRange texels) const noexcept {
        const int32 area = subsections_ * (quads_ + 1);
        const int32 first = math::Max((texels.first << mip) - origin_, 0);
        const int32 last = math::Min(((texels.last + 1) << mip) - 1 - origin_, area - 1);
        return {VertexOf(first), VertexOf(last)};
    }

    // 정점들의 값이 들어가는 mip의 texel이다. Vertices의 역이고, 경계의 정점은 두 texel을 모두
    // 넣는다.
    TexelRange Texels(uint32 mip, TexelRange vertices) const noexcept {
        const int32 before = vertices.first > 0 ? (vertices.first - 1) / quads_ : 0;
        const int32 after = math::Min(vertices.last / quads_, subsections_ - 1);
        return {(origin_ + vertices.first + before) >> mip,
                (origin_ + vertices.last + after) >> mip};
    }

private:
    int32 VertexOf(int32 texel) const noexcept {
        return texel - texel / (quads_ + 1);
    }

    int32 quads_;
    int32 subsections_;
    int32 origin_;
};

bool Covers(TexelRange outer, TexelRange inner) noexcept {
    return outer.first <= inner.first && outer.last >= inner.last;
}

int32 BiasTexel(float bias, int32 size) noexcept {
    // heightmap의 bias는 texel의 경계이고 weightmap의 것은 texel의 가운데다. 0.25는 나눗셈의
    // 오차보다 크고 반 texel보다 작다.
    constexpr double Tolerance = 0.25;
    const double texels = static_cast<double>(bias) * static_cast<double>(size) + Tolerance;
    return texels > 0.0 ? static_cast<int32>(math::Floor(texels)) : 0;
}

} // namespace

IntVec2 TerrainAreaTexel(const Vec4& scaleBias, IntVec2 textureSize) noexcept {
    return IntVec2(BiasTexel(scaleBias.z, textureSize.x), BiasTexel(scaleBias.w, textureSize.y));
}

bool TerrainAreaReads(const render::TerrainRenderDesc& desc, const Vec4& scaleBias,
                      const TerrainTextureEdit& edit) noexcept {
    const IntVec2 origin = TerrainAreaTexel(scaleBias, edit.textureSize);
    return !AreaAxis(desc, origin.x).Clip(edit.mip, edit.x, edit.width).IsEmpty() &&
           !AreaAxis(desc, origin.y).Clip(edit.mip, edit.y, edit.height).IsEmpty();
}

void AddTerrainTextureEdit(const render::TerrainRenderDesc& desc, const Vec4& scaleBias,
                           const TerrainTextureEdit& edit, bool movesSurface,
                           render::RenderTerrainVirtualTextureEdit& edits) noexcept {
    const IntVec2 origin = TerrainAreaTexel(scaleBias, edit.textureSize);
    const AreaAxis axisX(desc, origin.x);
    const AreaAxis axisY(desc, origin.y);
    const TexelRange texelsX = axisX.Clip(edit.mip, edit.x, edit.width);
    const TexelRange texelsY = axisY.Clip(edit.mip, edit.y, edit.height);
    if (texelsX.IsEmpty() || texelsY.IsEmpty() || desc.subsectionSizeQuads == 0) {
        return;
    }

    // 앞서 모은 것이 weight뿐이면 높이의 낮은 mip이 그 안에 있어도 표면이 움직인 것을 적는다.
    const bool wasEmpty = edits.IsEmpty();
    edits.movesSurface = (!wasEmpty && edits.movesSurface) || movesSurface;
    if (!wasEmpty && Covers(axisX.Texels(edit.mip, {edits.min.x, edits.max.x}), texelsX) &&
        Covers(axisY.Texels(edit.mip, {edits.min.y, edits.max.y}), texelsY)) {
        return;
    }

    const TexelRange verticesX = axisX.Vertices(edit.mip, texelsX);
    const TexelRange verticesY = axisY.Vertices(edit.mip, texelsY);
    const IntVec2 first(verticesX.first, verticesY.first);
    const IntVec2 last(verticesX.last, verticesY.last);
    if (wasEmpty) {
        edits.min = first;
        edits.max = last;
        return;
    }

    edits.min = IntVec2(math::Min(edits.min.x, first.x), math::Min(edits.min.y, first.y));
    edits.max = IntVec2(math::Max(edits.max.x, last.x), math::Max(edits.max.y, last.y));
}

} // namespace rocks
