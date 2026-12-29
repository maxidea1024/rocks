#pragma once

#include <Collision/MaterialMaskAddress.h>
#include <Collision/MaterialMaskColor.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {

// 마스크 한 변의 텍셀 수 상한이다.
inline constexpr uint32 MaxMaterialMaskSize = 8192;
// 마스크가 읽을 수 있는 메시 UV 채널의 상한이다(메시의 UV 채널은 여덟이다).
inline constexpr uint32 MaxMaterialMaskUvChannel = 7;

// 물리 재질 마스크의 텍셀이다(Docs/Design/PhysicsModule 14.3절, UE FChaosPhysicsMaterialMask).
// 텍셀마다 색 번호(MaterialMaskColor) 4 bit를 갖는다. 질의가 맞은 점의 UV로 색을 찾아 물리 재질을
// 고른다.
//
// 배치: 위 행부터 있고 한 행은 MaterialMaskRowBytes(width) byte다. 낮은 4 bit가 왼쪽 텍셀이다. 폭이
// 홀수면 행의 마지막 4 bit는 MaterialMaskNoColor다.
//
// 사용 예:
//   const uint8 color = mask.ColorAt(uv.x, uv.y);
//   if (color != MaterialMaskNoColor) { /* materials[color] */ }
//
// 스레드: 값 타입이다. 만든 뒤 바꾸지 않으면 여러 스레드가 함께 읽어도 된다.
struct ROCKS_COLLISION_API MaterialMaskData {
    explicit MaterialMaskData(Allocator& allocator) noexcept : cells(allocator) {
    }

    uint32 width = 0;
    uint32 height = 0;
    // 읽을 메시 UV 채널이다.
    uint32 uvChannel = 0;
    MaterialMaskAddress addressX = MaterialMaskAddress::Wrap;
    MaterialMaskAddress addressY = MaterialMaskAddress::Wrap;
    Array<uint8> cells;

    // UV (u, v)의 색 번호다. (0, 0)은 왼쪽 위 텍셀이다. 여덟 색이 아닌 텍셀, 유한하지 않은 좌표, 빈
    // 마스크는 MaterialMaskNoColor다. 계약: cells의 길이가 크기와
    // 맞는다(ValidateMaterialMaskCells).
    uint8 ColorAt(double u, double v) const noexcept;
};

// 폭이 width인 마스크 한 행의 byte 수다.
constexpr usize MaterialMaskRowBytes(uint32 width) noexcept {
    return (static_cast<usize>(width) + 1) / 2;
}

// 크기가 width × height인 마스크의 텍셀 자료를 검사한다. 오류: 크기가 0이거나
// MaxMaterialMaskSize를 넘음, 길이가 크기와 다름, 색 번호가 0–7도 MaterialMaskNoColor도 아님, 홀수
// 폭의 남는 4 bit가 MaterialMaskNoColor가 아니면 CorruptData다.
ROCKS_COLLISION_API Result<void> ValidateMaterialMaskCells(uint32 width, uint32 height,
                                                           Span<const uint8> cells) noexcept;

} // namespace rocks
