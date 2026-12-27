#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Platform/Atomics.h>

namespace rocks::render {

// 가상 텍스처를 미리 부르는 일의 상태다.
enum class VirtualTexturePreloadState : uint8 {
    // 아직 그리는 중이거나 시작하지 않았다.
    Waiting,
    // 원한 페이지를 모두 한 번씩 만들었다.
    Done,
    // 만들지 못했다. VirtualTexturePreload::Error가 까닭이다.
    Failed,
    Cancelled
};

// 런타임 가상 텍스처의 한 범위를 미리 만드는 요청의 상태다(Docs/Design/VirtualTexture 8.4절).
// VirtualTextureVolumeComponent::RequestPreload가 만들어 돌려준다. 게임이 놓아도 요청은 이어진다.
// 한 번 끝나면 바뀌지 않는다. 장면을 그리는 동안에만 나아간다. 풀이 화면에 보이는 페이지로
// 가득하거나 그릴 머티리얼이 준비되지 않으면 기한 없이 기다리므로, 오래 기다릴 수 없는 게임은
// 스스로 시간을 재고 Cancel을 부른다. 끝난 페이지도 오래 보지 않으면 다른 페이지에 밀려 빠진다.
//
// 사용 예(컷신 앞):
//   auto preload = volume.RequestPreload(Box<double>(low, high), 0);
//   ...
//   if (preload.Value()->State() != render::VirtualTexturePreloadState::Waiting) { StartScene(); }
//
// 스레드: 모든 함수를 아무 스레드에서나 부를 수 있다.
class ROCKS_RENDERDATA_API VirtualTexturePreload {
public:
    VirtualTexturePreload() noexcept = default;

    VirtualTexturePreload(const VirtualTexturePreload&) = delete;
    VirtualTexturePreload& operator=(const VirtualTexturePreload&) = delete;

    VirtualTexturePreloadState State() const noexcept;

    // Failed의 까닭이다. 아니면 None이다.
    // - NotFound: 볼륨이나 장면이 사라졌거나, 이 볼륨의 가상 텍스처를 만들 볼륨이 없다.
    // - Unsupported: 가상 텍스처가 꺼졌거나 장치가 그리지 못한다.
    // - InvalidArgument: 가상 텍스처에 없는 level이다.
    // - CapacityExceeded: 범위가 풀보다 크거나, 가상 텍스처를 만들 자리가 없거나, 기다리는 요청이
    //   너무 많다.
    // - OutOfMemory 등: 만드는 동안의 오류다.
    ErrorCode Error() const noexcept;

    // 그만 기다린다. 아직 만들지 않은 페이지는 만들지 않는다. 끝난 요청이면 무동작이다.
    void Cancel() noexcept;

private:
    friend class VirtualTexturePreloadSource;

    // Waiting일 때만 바꾼다.
    void Settle(VirtualTexturePreloadState state, ErrorCode error) noexcept;

    // 낮은 8비트가 상태, 나머지가 오류다. 둘을 한 번에 바꾼다.
    platform::Atomic<uint32> value_{0};
};

} // namespace rocks::render
