#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>

namespace rocks::ignis {

// atlas 하나의 빈 자리를 이진 트리로 나눠 가며 사각형을 놓는다(UE FTextureLayout — 2의 거듭제곱,
// 가로 : 세로 = 2 : 1, 4 texel 정렬). 크기는 4 × 4에서 시작해 필요한 만큼 커진다.
class AtlasRectPacker {
public:
    AtlasRectPacker(uint32 maxWidth, uint32 maxHeight, Allocator& allocator) noexcept
        : nodes_(allocator), stack_(allocator), maxWidth_(maxWidth), maxHeight_(maxHeight),
          freeTexels_(static_cast<uint64>(maxWidth) * maxHeight) {
    }

    struct Position {
        uint32 x = 0;
        uint32 y = 0;
        bool isFound = false;
    };

    // width × height(4의 배수)를 놓는다. 지금 크기 안에 자리가 없으면 키워서 놓는다. 어디에도
    // 들어가지 않으면 isFound가 거짓이고 아무것도 바꾸지 않는다. 실패: OutOfMemory.
    ErrorCode Add(uint32 width, uint32 height, Position& out) noexcept;

    uint32 Width() const noexcept {
        return width_;
    }

    uint32 Height() const noexcept {
        return height_;
    }

private:
    static constexpr uint32 NoNode = NumericLimits<uint32>::Max();

    struct Node {
        uint32 x = 0;
        uint32 y = 0;
        uint32 width = 0;
        uint32 height = 0;
        // 두 자식 가운데 앞의 것이다. 뒤의 것은 바로 다음 번호다.
        uint32 firstChild = NoNode;
        bool isUsed = false;
    };

    // 들어갈 잎을 앞에서부터 찾는다. 없으면 NoNode다.
    ErrorCode Find(uint32 width, uint32 height, bool canGrow, uint32& out) noexcept;
    // 잎을 나눠 크기가 정확히 맞는 잎을 만든다.
    ErrorCode Split(uint32 node, uint32 width, uint32 height, uint32& out) noexcept;
    void Grow(uint32 right, uint32 bottom) noexcept;

    Array<Node> nodes_;
    Array<uint32> stack_;
    uint32 maxWidth_;
    uint32 maxHeight_;
    uint32 width_ = 4;
    uint32 height_ = 4;
    uint64 freeTexels_;
    // 마지막으로 들어가지 못한 크기다. 빈 잎은 나뉘기만 하므로 두 변이 모두 이 이상이면 다시 찾지
    // 않는다.
    uint32 failedWidth_ = NumericLimits<uint32>::Max();
    uint32 failedHeight_ = NumericLimits<uint32>::Max();
};

} // namespace rocks::ignis
