#pragma once

#include <Core/Containers/SlotArray.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Texture/RenderTargetTexture.h>
#include <World/Textures/RenderTargetRef.h>

namespace rocks {

// 실행 중에 만든 render target의 값이다(Docs/Design/RenderTargetTexture.ko.md 6장 — UE
// UKismetRenderingLibrary::CreateRenderTarget2D가 만드는 UTextureRenderTarget의 설정). 설정과
// 사용자 수만 갖고 렌더를 모른다. 그래서 화면이 없는 실행(전용 서버)에서도 만들고 모양을 바꿀 수
// 있다. GPU 텍스처는 이 저장소를 붙인 TextureRenderCache가 처음 쓰거나 읽을 때 만든다.
//
// World의 것은 RenderTargetScene이 하나 갖는다. World 없이 도는 도구는 스스로 만들어
// TextureRenderCache::AttachStore로 붙인다.
//
// 사용 예(World 없는 도구 — 게임 lane):
//   RuntimeRenderTargetStore targets(allocator);
//   textures.AttachStore(targets);
//   RenderTargetTextureDesc desc;
//   desc.sizeX = 512;
//   desc.sizeY = 512;
//   auto id = targets.Create(desc);
//   auto target = textures.WriteTarget(id.Value());
//   ...
//   (void)targets.Release(id.Value());
//   textures.DetachStore(targets);
//
// 스레드: 게임 lane 전용이다. 수명: 붙인 캐시에서 떼기 전에 없애지 않는다.
class ROCKS_WORLDINTEGRATION_API RuntimeRenderTargetStore {
public:
    struct Record {
        RenderTargetTextureDesc desc;
        uint32 users = 1;
        // 모양이 바뀔 때마다 오른다.
        uint64 version = 1;
    };

    explicit RuntimeRenderTargetStore(Allocator& allocator) noexcept;

    RuntimeRenderTargetStore(const RuntimeRenderTargetStore&) = delete;
    RuntimeRenderTargetStore& operator=(const RuntimeRenderTargetStore&) = delete;

    // 이 저장소의 번호다(RuntimeRenderTargetId::store).
    uint32 StoreId() const noexcept {
        return storeId_;
    }

    // desc로 render target을 만든다. 만든 쪽이 사용자 하나다. 샘플러의 기본값은 bilinear와
    // Wrap이고, cube와 volume의 주소는 무엇을 적어도 Clamp다(UE의 네 타입과 같다). 쿠킹한 텍스처
    // 묶음 설정은 찾지 않는다. 오류: 만들 수 없는 값(CheckRenderTargetDesc)이나 모르는 샘플러 값
    // InvalidArgument, 할당 실패. 장치가 그 형식과 크기를 받는지는 GPU 텍스처를 만들 때 안다.
    Result<RuntimeRenderTargetId> Create(const RenderTargetTextureDesc& desc) noexcept;
    // 사용자를 하나 더하거나 뺀다. 0이 되면 지운다. 오류: 모르는 번호 NotFound.
    Result<void> AddUser(RuntimeRenderTargetId id) noexcept;
    Result<void> Release(RuntimeRenderTargetId id) noexcept;

    // 모양을 바꾼다. 지금과 같으면 무동작이다. 읽는 쪽과 쓰는 쪽의 규칙은 에셋과 같다
    // (TextureRenderCache::ReshapeRenderTarget — 장치가 못 하면 지금 텍스처가 남고 Error를
    // 남긴다). 오류(값은 그대로다): 모르는 번호 NotFound, 만들 수 없는 값 InvalidArgument.
    Result<void> Reshape(RuntimeRenderTargetId id, const RenderTargetShape& shape) noexcept;

    // id의 기록이다(모르는 번호면 null). 다음 Create와 Release까지 유효하다.
    const Record* Find(RuntimeRenderTargetId id) const noexcept;

    uint32 Count() const noexcept {
        return static_cast<uint32>(records_.Size());
    }

private:
    Record* FindRecord(RuntimeRenderTargetId id) noexcept;

    uint32 storeId_ = 0;
    SlotArray<Record> records_;
};

} // namespace rocks
