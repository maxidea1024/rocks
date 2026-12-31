#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

// 텍스처 그래프가 계산하는 그림이다(Docs/Design/TextureGraph.ko.md 6.1절). 화소는 선형 RGBA
// float이고 왼쪽 위부터 행 순서다. 색 하나인 그림은 1x1로 둔다. 그런 그림은 어떤 크기로도 읽을 수
// 있다.
//
// 사용 예:
//   TextureImage image(allocator);
//   if (auto sized = image.TryAllocate(256, 256); !sized) { return sized; }
//   image.At(0, 0) = LinearColor::White();
//
// 수명: allocator는 그림보다 오래 산다. 스레드: 값 타입이다(동기화 없음).
namespace rocks::texturegraph {

class TextureImage {
public:
    explicit TextureImage(Allocator& allocator) noexcept : texels_(allocator) {
    }

    // 크기를 정하고 화소를 모두 0으로 채운다. 오류: 크기 0 InvalidArgument, 할당 실패(앞 그림은
    // 지워진다).
    Result<void> TryAllocate(uint32 width, uint32 height) noexcept {
        Reset();
        if (width == 0 || height == 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto sized = texels_.TryResize(static_cast<usize>(width) * height); !sized) {
            return sized;
        }

        width_ = width;
        height_ = height;
        return Result<void>::Success();
    }

    // 색 하나인 1x1 그림으로 만든다. 오류: 할당 실패.
    Result<void> TrySetConstant(const LinearColor& color) noexcept {
        if (auto sized = TryAllocate(1, 1); !sized) {
            return sized;
        }

        texels_[0] = color;
        return Result<void>::Success();
    }

    // 메모리까지 놓는다.
    void Reset() noexcept {
        texels_.Reset();
        width_ = 0;
        height_ = 0;
    }

    uint32 Width() const noexcept {
        return width_;
    }

    uint32 Height() const noexcept {
        return height_;
    }

    bool IsEmpty() const noexcept {
        return texels_.IsEmpty();
    }

    // 색 하나인 그림인지다.
    bool IsConstant() const noexcept {
        return texels_.Size() == 1;
    }

    LinearColor& At(uint32 x, uint32 y) noexcept {
        return texels_[static_cast<usize>(y) * width_ + x];
    }

    const LinearColor& At(uint32 x, uint32 y) const noexcept {
        return texels_[static_cast<usize>(y) * width_ + x];
    }

    // y행의 화소들이다.
    LinearColor* Row(uint32 y) noexcept {
        return texels_.Data() + static_cast<usize>(y) * width_;
    }

    const LinearColor* Row(uint32 y) const noexcept {
        return texels_.Data() + static_cast<usize>(y) * width_;
    }

    Span<const LinearColor> Texels() const noexcept {
        return texels_.View();
    }

private:
    Array<LinearColor> texels_;
    uint32 width_ = 0;
    uint32 height_ = 0;
};

} // namespace rocks::texturegraph
