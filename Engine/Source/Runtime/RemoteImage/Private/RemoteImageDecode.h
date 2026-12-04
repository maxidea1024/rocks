#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/BudgetAllocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Platform/Atomics.h>
#include <RasterCodec/RasterDecode.h>
#include <RemoteImage/RemoteImageOptions.h>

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
    // 디코드 작업 본문이 끝났다(본문 끝에서 세우고 알린다 — 소유 스레드는 이것을 보면 task를
    // 기다려 terminal을 확정한다).
    platform::Atomic<bool> finished{false};
};

// output.encoded(PNG·JPEG)를 straight RGBA8로 디코드하고 maxOutputDimension으로 줄인다(작업
// 스레드). 오류: 형식을 모르면 Unsupported, 깨진 바이트는 CorruptData, 한도·예산 초과는
// CapacityExceeded (예산 거부면 output.budgetDenied), 할당 실패는 OutOfMemory다.
Result<void> DecodeRemoteImage(const RemoteImageOptions& options,
                               RemoteImagePixels& output) noexcept;

// format의 픽셀 area개(source)를 straight RGBA8(out — area × 4 byte)로 바꾼다. 16비트 채널은 가장
// 가까운 8비트로 반올림하고, 회색은 세 색 칸에 복사하며, 알파가 없으면 불투명이다. 형식이 Invalid면
// Unsupported, source·out 크기가 맞지 않으면 InvalidArgument다.
Result<void> ConvertToRgba8(raster::PixelFormat format, Span<const uint8> source, usize area,
                            Span<uint8> out) noexcept;

// output.rgba(width × height)의 긴 변을 limit 이하로 줄인다(0이거나 이미 작으면 그대로). 영역
// 평균이며 색은 알파로 가중한다 — 투명한 픽셀의 색이 번지지 않는다. 할당 실패는 그 오류다(예산
// 거부면 output.budgetDenied).
Result<void> MakeThumbnail(uint32 limit, RemoteImagePixels& output) noexcept;

} // namespace rocks::image::detail
