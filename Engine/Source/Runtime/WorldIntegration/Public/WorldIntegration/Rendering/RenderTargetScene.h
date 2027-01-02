#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <RenderBase/RenderNotices.h>
#include <Texture/RenderTargetTexture.h>
#include <World/Materials/SceneMaterialRef.h>
#include <World/Textures/RenderTargetRef.h>
#include <WorldIntegration/Rendering/RenderTargetDrawing.h>
#include <WorldIntegration/Textures/RenderTargetReads.h>
#include <WorldIntegration/Textures/RenderTargetSource.h>
#include <WorldIntegration/Textures/RuntimeRenderTargetStore.h>

namespace rocks {

class TextureRenderCache;

// World에서 render target을 만들고 쓰는 창구다(Docs/Design/RenderTargetTexture 6장 — UE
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

    // material을 2D render target 전체의 사각형에 그린다(7장 — UE DrawMaterialToRenderTarget). 있는
    // 내용 위에 블렌드하므로 새로 시작하려면 먼저 Clear를 부른다. 바로 그리지 않고 다음 packet에
    // 싣는다. 같은 프레임에 이 대상을 읽는 이 World의 view는 그린 결과를 본다. 머티리얼의 값과
    // 장면의 시간은 부른 때의 것이다. 부른 순서대로 그리고, 앞 요청이 셰이더나 텍스처를 기다리면
    // 뒤 요청도 기다린다. 끝날 때까지 대상과 머티리얼의 사용자로 남으므로 부른 뒤 놓아도 된다.
    //
    // Surface 머티리얼은 Usage의 Render Target Quad를 켜야 한다. UserInterface 머티리얼은 그대로
    // 된다. 색은 Emissive이고 알파는 덮은 정도다(7.2절의 표).
    //
    // done은 끝나면 한 번 부른다(비워도 된다). 틱에서 프레임을 열기 전에 불리고, 그 안에서
    // DrawMaterial, CancelDraw, Read를 불러도 된다. World를 닫을 때는 부르지 않는다. done이 받는
    // 오류: 그릴 수 없는 영역이거나 그 대상을 읽는 머티리얼 InvalidArgument, 용도를 켜지 않은
    // 머티리얼 UnsupportedCapability, 그사이 모양이 바뀐 대상 StaleHandle, 연결을 뗌 Cancelled,
    // 통지를 잃어 그렸는지 모름 Destroyed, 읽지 못한 머티리얼이나 텍스처 DependencyFailed. 실패는
    // done이 없어도 같은 까닭마다 Error를 한 번 남긴다.
    //
    // 돌려주는 값은 CancelDraw에 주는 번호다. 바로 돌려주는 오류: 연결이 없거나 정수 형식이면
    // Unsupported, 블렌드하지 못하는 형식이면 UnsupportedCapability, 모르는 대상이나 머티리얼
    // NotFound, null InvalidArgument, 2D가 아니면 TypeMismatch, 끝나지 않은 요청이 1024개면
    // CapacityExceeded, 할당 실패. BuildFrame과 Commit 사이에 부르면 치명 오류다.
    //
    // 사용 예:
    //   (void)materials->SetScalar(ripple, strengthName, 1.0f);
    //   auto drawn = targets.DrawMaterial(heightTarget, ripple);
    //   if (!drawn) { /* 부른 자리에서 알 수 있는 까닭이다 */ }
    Result<uint64> DrawMaterial(const RenderTargetRef& target, const SceneMaterialRef& material,
                                RenderTargetDrawDone done = {}) noexcept;
    // 다른 모듈의 pass로 target에 그린다(Docs/Design/ScreenCanvas 7장). 순서, done, 취소, 돌려주는
    // 값과 오류는 DrawMaterial과 같다. passes는 요청이 끝날 때까지 갖고 지운다. 실패해도 지운다.
    // passes가 target을 읽으면 InvalidArgument다. 게임 코드는 보통 이것이 아니라 그 모듈의 함수를
    // 부른다(ScreenCanvasSubsystem::DrawToRenderTarget).
    Result<uint64> DrawPasses(const RenderTargetRef& target,
                              UniquePtr<RenderTargetPassSource> passes,
                              RenderTargetDrawDone done = {}) noexcept;
    // done을 부르지 않게 하고, 아직 보내지 않은 요청이면 버린다. 이미 보낸 요청은 그려질 수 있다.
    // 모르는 번호나 끝난 번호는 무시한다.
    void CancelDraw(uint64 number) noexcept;
    // source의 mip 0을 destination에 옮긴다. DrawMaterial의 요청과 한 줄에 서고 쓰기도 스스로
    // 끝낸다. 둘 다 2D이고 크기와 형식이 같아야 한다. 오류: DrawMaterial의 대상과 같고(형식의
    // 제한은 없다), 같은 대상 둘이면 InvalidArgument. 크기나 형식이 다른 것은 뒤에 알고 Error를
    // 남긴다.
    Result<void> Copy(const RenderTargetRef& destination, const RenderTargetRef& source) noexcept;

    // 여러 쓰기와 읽기를 한 차례로 잇는다(7.7절). EndGroup까지 부른 Upload, Copy, DrawMaterial,
    // Clear, Read가 모두 부른 순서로 돌고, Read는 앞선 요청이 끝난 내용을 읽는다. 같은 프레임
    // 안에서 닫아야 한다(연 채 프레임을 만들면 치명 오류다). 돌려주는 값은 CancelGroup에 주는
    // 번호다. 오류: 이미 열려 있으면 Busy, 연결이 없으면 Unsupported, 할당 실패.
    //
    // 사용 예:
    //   auto group = targets.BeginGroup();
    //   (void)targets.Upload(input, 0, region, rowBytes, Move(pixels));
    //   (void)targets.Copy(output, input);
    //   (void)targets.DrawMaterial(output, brush);   // input을 읽는 머티리얼이다
    //   auto read = targets.Read(output);
    //   (void)targets.EndGroup(Move(done));          // done 안에서 TakeRead(read.Value())
    Result<uint64> BeginGroup() noexcept;
    // 묶음을 닫는다. done은 요청과 읽기가 모두 끝나면 한 번 불리고 첫 오류를 받는다. 곧바로 거절된
    // 부르기도 오류로 센다. 성공이면 읽기를 모두 TakeRead로 가져갈 수 있고, 실패면 읽기는 이미
    // 놓였다. 하나가 실패하면 보내지 않은 나머지를 버린다. 불리는 때는 DrawMaterial의 done과 같다.
    // 오류(done을 부르지 않는다): 열린 묶음이 없으면 InvalidArgument(그사이 연결을 떼었다).
    Result<void> EndGroup(RenderTargetDrawDone done = {}) noexcept;
    // done을 부르지 않게 하고 남은 요청과 읽기를 버린다. 이미 보낸 요청은 그려질 수 있다. 모르는
    // 번호는 무시한다.
    void CancelGroup(uint64 number) noexcept;
    // 열린 묶음에서 곧바로 거절된 부르기의 첫 오류다. 없으면 None이다. 스크립트처럼 돌려주는 값을
    // 볼 수 없는 쪽이 부른 뒤 누가 틀렸는지 가린다.
    ErrorCode GroupError() const noexcept {
        return drawing_.GroupError();
    }
    // 이 객체를 부르기 전에 실패한 쓰기를 열린 묶음의 실패로 적는다. 그러지 않으면 그 그림이 빠진
    // 채로 EndGroup의 done이 성공을 받는다. render target에 그리는 다른 모듈의 함수가 부른다
    // (ScreenCanvasSubsystem::DrawToRenderTarget). 열린 묶음이 없으면 아무 일도 하지 않는다.
    void NoteGroupError(ErrorCode error) noexcept {
        drawing_.NoteGroupError(error);
    }

    // 다음에 부를 때까지 열린 묶음이 target에 쓰는 것을 거절한다(InvalidArgument와 Warning). 빈
    // 값을 주면 푼다. 읽기용으로 준 대상에 스크립트가 그리지 못하게 한다.
    void ProtectInGroup(const RenderTargetRef& target) noexcept;

    // 아래는 TextureRenderCache의 WriteTarget, UploadRenderTarget, ClearRenderTarget,
    // FinishRenderTargetWrite, ReadRenderTarget, TakeRenderTargetRead, CancelRenderTargetRead다.
    // 연결이 없으면 Unsupported이고, 다른 World가 만든 번호는 NotFound다. 묶음 안에서 부른 Upload,
    // Clear, Read는 줄에 서고, Upload와 Clear는 쓰기도 스스로 끝낸다.
    //
    // DrawMaterial의 요청이 남아 있는 동안에는 순서를 지키려고 둘이 다르다. 대상과 상관없다. 다른
    // 대상이라도 남은 그리기가 읽을 수 있다.
    // - Upload는 Busy다. 그리기의 done을 기다렸다가 다시 부른다.
    // - Clear는 요청 뒤에 줄을 서고, 쓰기도 스스로 끝낸다(FinishWrite를 불러도 해가 없다). 줄이
    //   차면 CapacityExceeded다. 뒤에 실패하면 Error를 남긴다.
    //
    // 읽는 중인 에셋의 Clear도 NotReady가 아니라 줄에 서서 기다린다. 뒤에 부른 DrawMaterial보다
    // 먼저 지운다. 그때 FinishWrite는 NotReady이고 부르지 않아도 된다.
    Result<RenderTargetWriteTarget> WriteTarget(const RenderTargetRef& target) noexcept;
    Result<void> Upload(const RenderTargetRef& target, uint32 mipLevel,
                        const graphics::TextureRegion2D& region, uint64 sourceRowPitch,
                        Span<const uint8> pixels) noexcept;
    // 픽셀을 복사하지 않고 넘겨받는다. 실패해도 pixels는 없어진다.
    Result<void> Upload(const RenderTargetRef& target, uint32 mipLevel,
                        const graphics::TextureRegion2D& region, uint64 sourceRowPitch,
                        render::RenderBlob&& pixels) noexcept;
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

    // --- RenderTargetDrawing이 부른다. 줄에 선 요청의 차례가 왔다 ---
    Result<void> UploadNow(const RenderTargetRef& target, uint32 mipLevel,
                           const graphics::TextureRegion2D& region, uint64 sourceRowPitch,
                           render::RenderBlob&& pixels) noexcept;
    Result<void> PostHeldRead(uint64 number) noexcept;
    // 결과를 가져가지 않고 본다. 오류: TakeRead와 같다.
    Result<void> CheckRead(uint64 number) const noexcept;

    // --- RenderSceneSubsystem이 부른다 ---
    // 장면 연결의 캐시를 잇고 뗀다. 이으면 쓰는 중인 에셋을 다시 요청한다(실패는 Error를 남기고 그
    // 에셋의 함수가 NotFound를 준다). 오류(잇지 않는다): TextureRenderCache::AttachStore와 같다.
    Result<void> Attach(TextureRenderCache& textures) noexcept;
    void Detach() noexcept;
    // 머티리얼로 그리는 요청이다. 연결에 World를 더한 뒤 Attach하고, World를 빼기 전에 Detach한다.
    RenderTargetDrawing& Drawing() noexcept {
        return drawing_;
    }

    const RenderTargetDrawing& Drawing() const noexcept {
        return drawing_;
    }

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
    // 열린 묶음 안의 부르기가 실패했으면 묶음의 실패로 적는다. result를 그대로 돌려준다.
    template <class T>
    Result<T> NoteInGroup(Result<T>&& result) noexcept {
        if (!result) {
            NoteGroupError(result.Error());
        }

        return Move(result);
    }

    Allocator& allocator_;
    RuntimeRenderTargetStore store_;
    TextureRenderCache* textures_ = nullptr;
    Array<AssetUse> assets_;
    // 끝나지 않은 읽기다. 번호는 붙은 캐시의 것이라 연결을 떼면 모두 놓는다.
    Array<uint64> reads_;
    RenderTargetDrawing drawing_;
};

} // namespace rocks
