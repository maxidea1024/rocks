#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Object/AssetId.h>
#include <Texture/TextureEnums.h>
#include <WorldIntegration/Textures/RenderTargetReads.h>

namespace rocks {

class TextureRenderCache;

} // namespace rocks

namespace rocks::editor {

// render target 하나에서 읽은 mip 0 전체다.
struct RenderTargetImages {
    explicit RenderTargetImages(Allocator& allocator) noexcept : images(allocator) {
    }

    TextureDimension dimension = TextureDimension::Texture2D;
    uint32 width = 0;
    uint32 height = 0;
    graphics::PixelFormat format = graphics::PixelFormat::Unknown;
    // 배열은 층, cube는 +X, -X, +Y, -Y, +Z, -Z 면, volume은 깊이 순서다. 2D는 하나다.
    Array<RenderTargetRead> images;
};

// render target 에셋의 내용을 GPU에서 읽어 온다(Docs/Design/RenderTargetTexture.ko.md 8.1절).
// 요청은 에셋을 잡고, 만들어질 때까지 기다렸다가 이미지를 한 틱에 모두 요청하고, 다 오면 done을
// 부른다.
//
// 사용 예:
//   RenderTargetCaptures captures(allocator, Delegate<TextureRenderCache*()>::CreateLambda(...));
//   (void)captures.Start(asset, RenderTargetCaptures::Done::CreateLambda(
//       [](Result<RenderTargetImages>& result) noexcept { ... }));
//   captures.Tick();                       // 프레임마다
//   captures.Stop();                       // 캐시가 끝나기 전에
//
// 스레드: 게임 lane 전용이다.
class RenderTargetCaptures {
public:
    // 결과를 받는다. 옮겨 가져도 된다. 이 안에서 Start를 불러도 된다. Stop은 부르지 않는다.
    using Done = Delegate<void(Result<RenderTargetImages>&)>;
    // 지금의 텍스처 캐시다. 장면을 그리지 않으면 null이다.
    using FindCache = Delegate<TextureRenderCache*()>;

    RenderTargetCaptures(Allocator& allocator, FindCache&& findCache) noexcept;
    ~RenderTargetCaptures() noexcept;

    RenderTargetCaptures(const RenderTargetCaptures&) = delete;
    RenderTargetCaptures& operator=(const RenderTargetCaptures&) = delete;

    // asset의 내용을 읽기 시작한다. 성공하면 done을 한 번 부른다(Stop으로 버리면 부르지 않는다).
    // done이 받는 오류: 텍스처 원본에 담지 못하는 형식(정수) Unsupported, 텍스처 빌드가 받지 않는
    // 크기 CapacityExceeded(둘 다 읽기 전에 본다), 캐시와 장치의 오류.
    // 오류: 캐시가 없거나 끝남 NotReady, TextureRenderCache::Acquire의 오류, 할당 실패.
    Result<void> Start(const AssetId& asset, Done&& done) noexcept;
    // 요청을 한 걸음씩 나아가게 한다. 끝난 요청의 done은 이 안에서 부른다.
    void Tick() noexcept;
    // 남은 요청을 모두 버리고 잡은 것을 놓는다. 그 뒤에 다시 Start해도 된다.
    void Stop() noexcept;

    bool IsBusy() const noexcept {
        return !jobs_.IsEmpty();
    }

private:
    struct Job {
        explicit Job(Allocator& allocator) noexcept : reads(allocator), result(allocator) {
        }

        AssetId asset;
        // 아직 오지 않은 읽기의 번호다. 앞에서부터 result.images에 옮긴다.
        Array<uint64> reads;
        usize taken = 0;
        bool isAcquired = false;
        RenderTargetImages result;
        Done done;
    };

    TextureRenderCache* Cache() const noexcept;
    // 끝났으면 참이다. 아직이면 NotReady가 아니라 거짓이다.
    Result<bool> Advance(TextureRenderCache& cache, Job& job) noexcept;
    Result<void> RequestAll(TextureRenderCache& cache, Job& job) noexcept;
    Result<bool> TakeAll(TextureRenderCache& cache, Job& job) noexcept;
    // 남은 읽기를 취소하고 에셋을 놓는다. cache가 null이면 캐시가 끝나면서 놓은 것이다.
    static void Close(TextureRenderCache* cache, Job& job) noexcept;

    Allocator& allocator_;
    FindCache findCache_;
    Array<Job> jobs_;
};

} // namespace rocks::editor
