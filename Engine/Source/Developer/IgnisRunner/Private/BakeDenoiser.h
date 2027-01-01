#pragma once

#include <Core/CancelToken.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <IgnisCore/Backend/BakeMemoryBudget.h>
#include <IgnisCore/Backend/BakeWorkSplitter.h>
#include <IgnisCore/Lightmap/LightmapLayers.h>
#include <IgnisCore/Lightmap/LightmapTexelValue.h>
#include <IgnisCore/Scene/BakeSceneSettings.h>

#include "BakeDenoiseBatch.h"

namespace rocks::ignis {

// denoise할 라이트맵 하나다. 할당 전체이거나 tile 하나다.
struct BakeDenoiseImage {
    // 줄 순서의 texel이다. 결과로 바꿔 쓴다. 덮음은 바꾸지 않는다.
    Array<LightmapTexelValue>& texels;
    uint32 width = 0;
    uint32 height = 0;
    LightmapLayers layers;
};

// 누적이 끝난 라이트맵의 잡음을 줄이는 방법이다(Docs/Design/Ignis 10.3·14.15.4·14.15.6절).
//
// 스레드: Denoise는 그림이 다르면 함께 부른다. PrepareBatch는 도는 Denoise가 없을 때 부른다. 결과는
// 스레드 수와 부르는 순서에 관계없이 같다.
//
// 예:
//   const BakeImageSize size{256, 128};
//   Result<uint32> parallel = denoiser.PrepareBatch(BakeDenoiseBatch{Span(&size, 1), threads});
//   // 스레드 parallel.Value()개에서
//   ErrorCode error = denoiser.Denoise(BakeDenoiseImage{texels, 256, 128, layers}, splitter,
//   allocator);
class BakeDenoiser {
public:
    virtual ~BakeDenoiser() = default;

    // 방법과 판을 적은 글자다. 할당 파일의 조건이 된다.
    virtual StringView Identity() const noexcept = 0;

    // 이만한 그림들을 거를 준비를 하고, 기다리지 않고 함께 부를 수 있는 수(1..parallel)를 돌려준다.
    // 메모리가 모자라면 그 수를 줄인다. 그림마다 메모리를 잡는 쪽은 이 수만큼만 함께 불러야 상한을
    // 지킨다. 크기가 더 큰 그림을 넘기기 전에 다시 부른다.
    //
    // 실패: OutOfMemory(하나도 거를 수 없음), DependencyFailed(라이브러리의 오류).
    virtual Result<uint32> PrepareBatch(const BakeDenoiseBatch& batch) noexcept = 0;

    // splitter로 안쪽을 나눈다. scratch는 스레드 여럿이 함께 쓴다.
    virtual ErrorCode Denoise(const BakeDenoiseImage& image, BakeWorkSplitter& splitter,
                              Allocator& scratch) noexcept = 0;

    // PrepareBatch가 잡은 메모리를 상한에 돌려준다. 도는 Denoise가 없을 때 부르고, 다시 거르려면
    // PrepareBatch부터 부른다. 거르는 사이에 메모리를 많이 쓰는 계산을 할 때 쓴다.
    virtual void ReleaseBatch() noexcept {
    }
};

// 장면 설정이 고른 방법을 만든다. denoise가 None이면 아무것도 하지 않는 것이다. budget에는 할당자를
// 거치지 않는 메모리를 센다. 시험이 부르므로 export한다.
//
// 실패: Unsupported(이 CPU에서 돌 수 없는 denoiser), OutOfMemory.
ROCKS_IGNISRUNNER_API Result<UniquePtr<BakeDenoiser>>
MakeBakeDenoiser(const BakeSceneSettings& settings, BakeMemoryBudget& budget,
                 Allocator& allocator) noexcept;

} // namespace rocks::ignis
