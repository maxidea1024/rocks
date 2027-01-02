#pragma once

#include <Base/Types.h>

// 미리보기에서 무엇을 보일지다(Docs/Design/Foliage 21.5절). 다시 계산하지 않고 켜고 끈다.
namespace rocks::plant {

enum class PlantPreviewPart : uint8 {
    Trunk,
    Leaves,
    // 점과, 점을 잇는 가지의 선이다.
    Skeleton,
    Bones,
    // 경계 상자다.
    Bounds,
    // 키 180 cm의 사람 모형이다.
    Person,
    // 높이와 폭의 자다.
    Ruler
};

// 사용 예:
//   PlantPreviewView view = PlantPreviewView::Final();
//   view.Set(PlantPreviewPart::Skeleton, true);
class PlantPreviewView {
public:
    // 줄기와 잎이다.
    static constexpr PlantPreviewView Final() noexcept {
        return Of(PlantPreviewPart::Trunk) | Of(PlantPreviewPart::Leaves);
    }

    static constexpr PlantPreviewView Of(PlantPreviewPart part) noexcept {
        return PlantPreviewView(1u << static_cast<uint32>(part));
    }

    constexpr bool Shows(PlantPreviewPart part) const noexcept {
        return (bits_ & Of(part).bits_) != 0;
    }

    constexpr void Set(PlantPreviewPart part, bool isShown) noexcept {
        bits_ = isShown ? bits_ | Of(part).bits_ : bits_ & ~Of(part).bits_;
    }

    // 식물을 그리는 것(줄기, 잎, 뼈대, 본)만 other를 따르고 경계, 사람, 자는 그대로다.
    constexpr PlantPreviewView WithLayersOf(PlantPreviewView other) const noexcept {
        return PlantPreviewView((bits_ & ~LayerBits) | (other.bits_ & LayerBits));
    }

    friend constexpr PlantPreviewView operator|(PlantPreviewView a, PlantPreviewView b) noexcept {
        return PlantPreviewView(a.bits_ | b.bits_);
    }

    bool operator==(const PlantPreviewView& other) const noexcept = default;

private:
    static constexpr uint32 LayerBits = 0b1111;

    explicit constexpr PlantPreviewView(uint32 bits) noexcept : bits_(bits) {
    }

    uint32 bits_ = 0;
};

} // namespace rocks::plant
