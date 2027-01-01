#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Platform/Win64/ComRef.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <d3d12.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::graphics::d3d12 {

using platform::windows::ComRef;

// 다 읽은 readback 버퍼를 모아 다시 준다. 렌더러는 프레임마다 통계와 피드백을 몇 번씩 읽는데,
// committed 버퍼를 만들고 놓는 일은 한 번에 수십에서 수백 us가 드는 커널 호출이다.
//
// - 크기는 64 KiB부터 1 MiB까지 2의 거듭제곱으로 올린다(SizeFor). 더 큰 것은 화면 캡처처럼 드문
//   것이라 모으지 않는다.
// - 크기마다 BytesPerSize까지만 모은다. 넘치면 받지 않으므로 부르는 쪽이 놓는다.
// - 장치의 잠금 안에서만 부른다.
class ReadbackBufferPool {
public:
    explicit ReadbackBufferPool(Allocator& allocator) noexcept : entries_(allocator) {
    }

    // bytes를 담을 버퍼의 크기다.
    static uint64 SizeFor(uint64 bytes) noexcept;
    // 크기가 같고 마지막 복사가 completed까지 끝난 버퍼다. 없으면 null이다.
    ComRef<ID3D12Resource> Take(uint64 size, uint64 completed) noexcept;
    // resource를 받는다. size는 SizeFor가 준 크기, fence는 그 버퍼에 쓰는 마지막 복사의 값이다.
    // 모으지 않는 크기거나 다 찼으면 false이고 resource는 그대로다.
    bool Give(ComRef<ID3D12Resource>& resource, uint64 size, uint64 fence) noexcept;
    void Clear() noexcept;

private:
    static constexpr uint64 MinBytes = uint64{64} << 10;
    static constexpr uint64 MaxBytes = uint64{1} << 20;
    static constexpr uint64 BytesPerSize = uint64{4} << 20;

    struct Entry {
        ComRef<ID3D12Resource> resource;
        uint64 size = 0;
        uint64 fence = 0;
    };

    Array<Entry> entries_;
};

} // namespace rocks::graphics::d3d12
