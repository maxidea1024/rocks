#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/BudgetAllocator.h>
#include <RemoteImage/RemoteImageService.h>

namespace rocks::image::detail {

// 작업 스레드가 단독으로 채우고, 작업이 종료된 후 소유 스레드가 게시한다.
// budget을 먼저 선언하여 서비스 종료 후에도 마지막 픽셀이 먼저 해제되도록 한다.
struct RemoteImagePixels {
    RemoteImagePixels(SharedPtr<BudgetAllocator> memory, Array<uint8>&& source) noexcept
        : budget(Move(memory)), rgba(*budget), encoded(Move(source)) {
    }

    SharedPtr<BudgetAllocator> budget;
    Array<uint8> rgba;
    // 예산을 회수한 뒤 같은 응답으로 한 번 더 디코딩할 수 있다. 성공 시 게시 전에 해제한다.
    Array<uint8> encoded;
    uint32 width = 0;
    uint32 height = 0;
    bool budgetDenied = false;
};

Result<void> DecodeRemoteImage(const RemoteImageOptions& options,
                               RemoteImagePixels& output) noexcept;

} // namespace rocks::image::detail
