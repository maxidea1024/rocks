#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <Texture/RenderTargetTexture.h>
#include <World/Textures/RenderTargetRef.h>
#include <WorldIntegration/Textures/RenderTargetReads.h>
#include <WorldIntegration/Textures/RenderTargetSource.h>
#include <WorldIntegration/Textures/RuntimeRenderTargetStore.h>

namespace rocks {

class TextureRenderCache;

// World에서 render target을 만들고 쓰는 창구다(Docs/Design/RenderTargetTexture.ko.md 6장 — UE
// UKismetRenderingLibrary의 render target 함수). 에셋과 실행 중에 만든 것을 같은 함수로 다룬다.
//
// - 실행 중 render target의 설정은 여기 저장소가 갖고, GPU 텍스처는 장면 연결의
//   TextureRenderCache가 갖는다. 연결이 없으면(전용 서버) 만들고 모양을 바꾸고 묻는 것만 되고,
//   쓰기와 읽기는 Unsupported다. 기다려도 되지 않으므로 NotReady가 아니다.
// - 연결을 떼면 GPU의 내용과 끝나지 않은 읽기가 없어진다. 번호와 설정은 남아, 다시 붙으면 clear
//   색으로 다시 만든다.
// - 쓰기와 읽기의 순서, mip, 오류는 TextureRenderCache의 같은 이름 함수가 정한다.
//
// 사용 예(게임 lane):
//   RenderTargetScene& targets = world.GetSubsystem<RenderSceneSubsystem>()->RenderTargets();
//   RenderTargetTextureDesc desc;
//   desc.sizeX = 256;
//   desc.sizeY = 256;
//   auto id = targets.Create(desc);   // 만든 쪽이 사용자 하나다
//   // 머티리얼의 값도 사용자다.
//   (void)materials->SetRenderTarget(material, name, id.Value());
//   const graphics::TextureRegion2D region{0, 0, 256, 256};
//   (void)targets.Upload(id.Value(), 0, region, rowBytes, pixels);
//   (void)targets.FinishWrite(id.Value());
//   (void)targets.Release(id.Value());
//
// 스레드: 게임 lane 전용이다. 수명: RenderSceneSubsystem이 갖는다.
class ROCKS_WORLDINTEGRATION_API RenderTargetScene {
public:
    explicit RenderTargetScene(Allocator& allocator) noexcept;
    ~RenderTargetScene() noexcept;

    RenderTargetScene(const RenderTargetScene&) = delete;
    RenderTargetScene& operator=(const RenderTargetScene&) = delete;

    // 실행 중 render target을 만든다. 오류: RuntimeRenderTargetStore::Create와 같다.
    Result<RuntimeRenderTargetId> Create(const RenderTargetTextureDesc& desc) noexcept;
    // 사용자를 하나 더하거나 뺀다. 에셋도 쓰는 동안 사용자로 있어야 한다. 실행 중 render target은
    // 마지막 사용자가 빠지면 지워진다. 오류: null InvalidArgument, 모르는 번호나 잡지 않은 에셋의
    // Release NotFound, 할당 실패, 에셋 요청의 오류(TextureRenderCache::Acquire).
    Result<void> AddUser(const RenderTargetRef& target) noexcept;
    Result<void> Release(const RenderTargetRef& target) noexcept;

    // 모양을 바꾸거나 묻는다. 실행 중 render target은 연결이 없어도 된다. 오류:
    // TextureRenderCache의 ReshapeRenderTarget, FindRenderTargetShape와 같고, 연결 없이 에셋을 주면
    // Unsupported다.
    Result<void> Reshape(const RenderTargetRef& target, const RenderTargetShape& shape) noexcept;
    Result<RenderTargetShape> FindShape(const RenderTargetRef& target) const noexcept;

    // 아래는 TextureRenderCache의 WriteTarget, UploadRenderTarget, ClearRenderTarget,
    // FinishRenderTargetWrite, ReadRenderTarget, TakeRenderTargetRead, CancelRenderTargetRead다.
    // 연결이 없으면 Unsupported이고, 다른 World가 만든 번호는 NotFound다.
    Result<RenderTargetWriteTarget> WriteTarget(const RenderTargetRef& target) noexcept;
    Result<void> Upload(const RenderTargetRef& target, uint32 mipLevel,
                        const graphics::TextureRegion2D& region, uint64 sourceRowPitch,
                        Span<const uint8> pixels) noexcept;
    Result<void> Clear(const RenderTargetRef& target, const LinearColor& color) noexcept;
    Result<void> FinishWrite(const RenderTargetRef& target,
                             RenderTargetMips mips = RenderTargetMips::Rebuild) noexcept;
    Result<uint64> Read(const RenderTargetRef& target, uint32 layer = 0,
                        uint32 mipLevel = 0) noexcept;
    // 연결을 떼며 놓은 읽기는 NotFound다(다시 붙은 뒤).
    Result<RenderTargetRead> TakeRead(uint64 number) noexcept;
    void CancelRead(uint64 number) noexcept;

    // 실행 중 render target의 값이다(런타임 머티리얼의 값이 사용자를 더하고 뺀다).
    RuntimeRenderTargetStore& Store() noexcept {
        return store_;
    }

    const RuntimeRenderTargetStore& Store() const noexcept {
        return store_;
    }

    // --- RenderSceneSubsystem이 부른다 ---
    // 장면 연결의 캐시를 잇고 뗀다. 이으면 쓰는 중인 에셋을 다시 요청한다(실패는 Error를 남기고 그
    // 에셋의 함수가 NotFound를 준다). 오류(잇지 않는다): TextureRenderCache::AttachStore와 같다.
    Result<void> Attach(TextureRenderCache& textures) noexcept;
    void Detach() noexcept;

private:
    // 창구로 잡은 텍스처 에셋이다.
    struct AssetUse {
        AssetId asset;
        uint32 users = 0;
        // 지금 연결의 캐시에 사용자 하나로 있다.
        bool held = false;
    };

    AssetUse* FindUse(AssetId asset) noexcept;
    // 연결이 있고(없으면 Unsupported) target이 이 World의 것인지다(다른 World의 번호면 NotFound).
    Result<void> CheckUsable(const RenderTargetRef& target) const noexcept;
    // number를 지운다. 없으면 거짓이다.
    bool DropRead(uint64 number) noexcept;

    RuntimeRenderTargetStore store_;
    TextureRenderCache* textures_ = nullptr;
    Array<AssetUse> assets_;
    // 끝나지 않은 읽기다. 번호는 붙은 캐시의 것이라 연결을 떼면 모두 놓는다.
    Array<uint64> reads_;
};

} // namespace rocks
