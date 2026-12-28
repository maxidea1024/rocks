// "나머지" 방식의 weight 풀기(Docs/Design/Terrain 8.10.6절).
#include <TerrainTools/Files/TerrainLayeredWeightResolve.h>

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Result.h>
#include <TerrainTools/Files/TerrainLayeredWeights.h>

namespace rocks {

namespace {

constexpr uint32 LayeredFullWeight = 255;
// 남은 몫 전체다. weight와 곱해도 32 bit를 넘지 않는 가장 큰 2의 거듭제곱 몫이다.
constexpr uint32 LayeredFullRest = LayeredFullWeight << 15;

constexpr uint32 LayeredDivide(uint32 value, uint32 divisor) noexcept {
    return (value + divisor / 2) / divisor;
}

} // namespace

Result<void> ResolveLayeredWeights(Span<const TerrainLayeredWeights> layers) noexcept {
    for (const TerrainLayeredWeights& layer : layers) {
        if (layer.values.Size() != layers[0].values.Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const usize vertexCount = layers.IsEmpty() ? 0 : layers[0].values.Size();
    for (usize vertex = 0; vertex < vertexCount; ++vertex) {
        uint32 rest = LayeredFullRest;
        for (usize index = layers.Size(); index-- > 0;) {
            if (!layers[index].isBlended) {
                continue;
            }

            // 남은 몫은 줄이기 전의 값(파일의 값)으로 이어 곱한다.
            uint8& weight = layers[index].values[vertex];
            const uint32 share = weight;
            weight = static_cast<uint8>(LayeredDivide(share * rest, LayeredFullRest));
            rest = LayeredDivide(rest * (LayeredFullWeight - share), LayeredFullWeight);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
