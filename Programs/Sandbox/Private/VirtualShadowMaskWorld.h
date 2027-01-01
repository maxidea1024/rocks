#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Renderer/RenderView.h>
#include <Renderer/VirtualShadowScreen.h>

namespace sandbox {

// 가상 그림자의 화면 마스크 시험이 쓰는 세계다: 땅과 상자, 그것을 보는 화면, 화면의 GBuffer.
// 광원과 그림자 맵은 VirtualShadowMaskScene과 VirtualShadowLocalMaskScene이 이 위에 만든다. 화면도
// 그림자 맵도 같은 표면의 식(Trace)으로 채운다. 장치를 쓰지 않는다.
//
// 사용 예(판마다):
//   ok = world.Build(round);
//   const auto hit = world.Trace(origin, direction, 0.0);
class VirtualShadowMaskWorld {
public:
    // view 사각형은 텍스처의 구석이 아니고 크기가 홀수다.
    static constexpr rocks::int32 ViewLeft = 6;
    static constexpr rocks::int32 ViewTop = 3;
    static constexpr rocks::int32 ViewWidth = 47;
    static constexpr rocks::int32 ViewHeight = 35;
    static constexpr rocks::int32 SceneWidth = 56;
    static constexpr rocks::int32 SceneHeight = 40;
    static constexpr rocks::uint32 ScenePixels = 56 * 40;
    static constexpr rocks::usize ViewPixels = 47 * 35;

    // 화면 화소 하나의 GBuffer다.
    struct Texels {
        float depth = 0.0f;
        rocks::uint32 a = 0;
        rocks::uint8 b[4] = {};
        // D의 첫 층이다.
        rocks::uint8 d[4] = {};
    };

    // 직선이 처음 닿은 표면이다. distance는 방향의 길이로 잰 거리다.
    struct Hit {
        bool found = false;
        double distance = 0.0;
        rocks::Vec3d normal;
    };

    // seed는 장면마다 다른 난수의 시작이다.
    VirtualShadowMaskWorld(rocks::Allocator& allocator, rocks::uint32 seed) noexcept;

    // round째 판의 화면과 물체를 만든다. 할당이 실패하면 거짓이다.
    bool Build(rocks::uint32 round) noexcept;

    const rocks::render::RenderView& View() const noexcept {
        return view_;
    }

    const rocks::render::VirtualShadowScreen& Screen() const noexcept {
        return screen_;
    }

    // 투과하는 표면의 불투명도(GBuffer D)가 있는 판인가다. 없으면 Texels::d가 0이고, D 텍스처를
    // 주지 않는다.
    bool HasOpacity() const noexcept {
        return hasOpacity_;
    }

    // SceneWidth × SceneHeight다. 사각형 밖도 채워 있다.
    rocks::Span<const Texels> Pixels() const noexcept {
        return pixels_.View();
    }

    // 화면 사각형의 왼쪽 위가 0인 화소다.
    const Texels& PixelAt(const rocks::IntVec2& pixel) const noexcept {
        return pixels_[static_cast<rocks::usize>((pixel.y + ViewTop) * SceneWidth + pixel.x +
                                                 ViewLeft)];
    }

    // 땅 위의 한 점이다. 장면이 그 둘레에 있다.
    const rocks::Vec3d& Base() const noexcept {
        return base_;
    }

    // 카메라에서 땅까지의 거리다. 장면의 크기가 여기에 비례한다.
    double ViewDistance() const noexcept {
        return viewDistance_;
    }

    // 화면의 자리(NDC)와 깊이의 점이다. 카메라가 원점이다.
    rocks::Vec3d Unproject(double x, double y, double depth) const noexcept;

    // 화소의 표면의 점이다. 카메라가 원점이다. 깊이가 0인 화소는 뜻이 없다.
    rocks::Vec3d PositionOf(const rocks::IntVec2& pixel) const noexcept;

    // first보다 뒤에서 처음 닿는 표면이다. origin은 세계의 점이다.
    Hit Trace(const rocks::Vec3d& origin, const rocks::Vec3d& direction,
              double first) const noexcept;

    // 판을 만드는 난수다. 광원을 만드는 쪽도 이어서 쓴다.
    float Next(float low, float high) noexcept {
        return random_.NextFloatInRange(low, high);
    }

    rocks::uint32 NextBelow(rocks::uint32 bound) noexcept {
        return random_.NextUInt32Below(bound);
    }

private:
    static constexpr rocks::uint32 MaxBoxes = 5;

    // 축에 나란한 상자다. 세계의 원점은 base_다.
    struct Box {
        rocks::Vec3d low;
        rocks::Vec3d high;
    };

    bool BuildView(rocks::uint32 round) noexcept;
    void BuildBoxes() noexcept;
    bool BuildPixels() noexcept;

    rocks::RandomStream random_;
    rocks::render::RenderView view_;
    rocks::render::VirtualShadowScreen screen_;
    bool hasOpacity_ = true;
    rocks::Vec3d base_;
    double viewDistance_ = 0.0;
    Box boxes_[MaxBoxes];
    rocks::Array<Texels> pixels_;
};

// 고도 pitch와 방위 yaw(radian)의 단위 벡터다.
rocks::Vec3d DirectionFromAngles(double pitch, double yaw) noexcept;

} // namespace sandbox
