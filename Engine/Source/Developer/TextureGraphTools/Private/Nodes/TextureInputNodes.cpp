#include "TextureNodeKernels.h"
#include "TexturePixels.h"

// 입력 노드의 계산이다(Docs/Design/TextureGraph.ko.md 5.1절).
namespace rocks::texturegraph {

namespace {

// 원본의 [begin, end) 구간이다. 결과 화소 하나가 덮는다.
struct SourceRange {
    uint32 begin = 0;
    uint32 end = 1;
};

SourceRange CoveredRange(uint32 at, uint32 count, uint32 sourceCount) noexcept {
    const uint64 begin = static_cast<uint64>(at) * sourceCount / count;
    const uint64 end = (static_cast<uint64>(at) + 1) * sourceCount / count;
    return {static_cast<uint32>(begin), static_cast<uint32>(end > begin ? end : begin + 1)};
}

LinearColor AverageOf(const TextureImage& source, SourceRange columns, SourceRange rows) noexcept {
    LinearColor sum(0.0f, 0.0f, 0.0f, 0.0f);
    for (uint32 y = rows.begin; y < rows.end; ++y) {
        for (uint32 x = columns.begin; x < columns.end; ++x) {
            sum += source.At(x, y);
        }
    }

    const usize count = static_cast<usize>(columns.end - columns.begin) * (rows.end - rows.begin);
    return sum / static_cast<float>(count);
}

// 그림을 그대로 옮긴다.
Result<void> CopyTextureImage(const TextureImage& from, TextureImage& out) noexcept {
    if (auto sized = out.TryAllocate(from.Width(), from.Height()); !sized) {
        return sized;
    }

    for (uint32 y = 0; y < from.Height(); ++y) {
        for (uint32 x = 0; x < from.Width(); ++x) {
            out.At(x, y) = from.At(x, y);
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> RunTextureInputNode(const TextureNodeCall& call, TextureImage& out) noexcept {
    if (call.op == TextureNodeOp::Float || call.op == TextureNodeOp::InputFloat) {
        const float value = call.Float(0);
        // 알파는 색이 아니라 불투명도라 1로 둔다.
        return out.TrySetConstant(GrayColor(value));
    }

    if (call.op == TextureNodeOp::Color || call.op == TextureNodeOp::InputColor) {
        return out.TrySetConstant(call.Color(0));
    }

    if (call.op == TextureNodeOp::InputImage) {
        return CopyTextureImage(*call.images[0], out);
    }

    if (call.op == TextureNodeOp::Vector) {
        return out.TrySetConstant(
            LinearColor(call.Float(0), call.Float(1), call.Float(2), call.Float(3)));
    }

    if (call.texture == nullptr || call.texture->IsEmpty()) {
        return out.TrySetConstant(LinearColor::Black());
    }

    const TextureImage& source = *call.texture;
    // 줄일 때는 덮는 화소의 평균, 늘릴 때는 이웃 화소 사이의 값이다.
    if (source.Width() >= call.width && source.Height() >= call.height) {
        return ShadeTexture(call, out, [&](uint32 x, uint32 y) noexcept {
            return AverageOf(source, CoveredRange(x, call.width, source.Width()),
                             CoveredRange(y, call.height, source.Height()));
        });
    }

    return ShadeTextureUv(
        call, out, [&](float u, float v) noexcept { return SampleTextureWrapped(source, u, v); });
}

} // namespace rocks::texturegraph
