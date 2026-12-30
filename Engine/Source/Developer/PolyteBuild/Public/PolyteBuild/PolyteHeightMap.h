#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>

// 메시를 밀 높이 그림이다(Docs/Design/Polyte 9.8.2절, UE FDisplacementMap).
namespace rocks {

// 그림 밖의 자리를 읽는 방식이다.
enum class PolyteHeightAddress : uint8 {
    Wrap,
    Clamp,
    Mirror,
    // 그림 밖은 PolyteHeightMapSettings::border다.
    Border
};

struct PolyteHeightMapSettings {
    uint32 width = 0;
    uint32 height = 0;
    PolyteHeightAddress addressX = PolyteHeightAddress::Wrap;
    PolyteHeightAddress addressY = PolyteHeightAddress::Wrap;
    float border = 0.0f;
    // 변위는 (높이 − center) × magnitude(cm)다.
    float center = 0.0f;
    float magnitude = 0.0f;
};

struct PolyteHeightRange {
    float minimum = 0.0f;
    float maximum = 0.0f;
};

// 높이를 읽고, UV 상자 안의 최소와 최대를 빠르게 구한다.
//
// 사용 예:
//   PolyteHeightMap map(allocator);
//   if (auto built = map.Build(settings, Move(texels)); !built) { return built; }
//   const float push = map.Displacement(uv);
//
// 스레드: 만든 뒤에는 여러 스레드가 함께 읽어도 된다.
class ROCKS_POLYTEBUILD_API PolyteHeightMap {
public:
    explicit PolyteHeightMap(Allocator& allocator) noexcept
        : texels_(allocator), ranges_(allocator) {
    }

    PolyteHeightMap(PolyteHeightMap&&) noexcept = default;
    PolyteHeightMap& operator=(PolyteHeightMap&&) noexcept = default;

    // texels는 위에서 아래로, 줄마다 왼쪽에서 오른쪽으로 놓은 높이다. 오류: 크기가 0이거나 texels의
    // 수가 다르거나 유한하지 않은 값이면 InvalidArgument, 할당 실패. 실패하면 앞 내용이 그대로다.
    Result<void> Build(const PolyteHeightMapSettings& settings, Array<float>&& texels) noexcept;

    uint32 Width() const noexcept {
        return settings_.width;
    }

    uint32 Height() const noexcept {
        return settings_.height;
    }

    // 네 texel을 섞은 변위(cm)다. texel의 중심은 (번호 + 0.5) / 크기다.
    float Displacement(const Vec2& uv) const noexcept;

    // minimum부터 maximum까지의 상자 안에서 Displacement가 가질 수 있는 값을 모두 담는 범위다.
    PolyteHeightRange DisplacementRange(const Vec2& minimum, const Vec2& maximum) const noexcept;

private:
    // 피라미드의 가장 많은 단계 수다(크기가 uint32이므로 32를 넘지 않는다).
    static constexpr uint32 MaxLevels = 33;

    float Texel(double x, double y) const noexcept;
    Vec2 LevelRange(uint32 level, uint32 x, uint32 y) const noexcept;

    PolyteHeightMapSettings settings_;
    Array<float> texels_;
    // 1단계부터 이어 놓은 최소(x)와 최대(y)다. 0단계는 texels_다.
    Array<Vec2> ranges_;
    usize levelStarts_[MaxLevels] = {};
};

} // namespace rocks
