#pragma once

#include <Core/Math/Vector3.h>

// 표면을 저장했다가 비출 때 남는 확산색의 CPU 기준이다. 장면 LM과 VL이 저장한 색으로 비춘 빛을
// 저장하기 전의 색으로 되돌리는 데 쓴다.
namespace sandbox {

// 빛을 비추기 전에 표면을 저장하는 방식이다.
enum class SurfaceStorage : rocks::uint8 {
    // Forward+다. 저장하지 않고 비춘다.
    None,
    // Deferred의 GBuffer다. base color는 sRGB 8 bit, metallic은 8 bit다.
    GBuffer,
    // 다층 저장이다.
    Layered,
};

// deferred는 경로가 Deferred인가, layered는 다층 저장으로 그렸는가다.
SurfaceStorage SurfaceStorageOf(bool deferred, bool layered) noexcept;

// slab이 하나인 M_LitConstant 같은 머티리얼(specular 0.5, 산란과 fuzz 없음)의 확산색이다. GBuffer는
// 아래의 2만 거치고, 다층 저장은 화면에 닿기까지 두 번 반올림한다.
// 1. 확산색과 F0을 감마 2의 7·7·6 bit로 줄인다. 화소의 잡음 하나가 여섯 채널에서 저마다 이웃한 두
//    값 가운데 하나를 고르므로(LayeredSurfaceTypes.rsh), 나올 수 있는 조합은 일곱뿐이다.
// 2. 그 둘에서 metallic과 base color를 풀어(LayeredClosureSurface.rsh) GBuffer의 8 bit로 적는다.
//    metallic 한 단계가 확산색의 0.5%라, 한 채널의 F0이 다른 채널의 밝기까지 바꾼다.
//
//     const StoredDiffuse stored(BaseColor, Metallic, SurfaceStorage::GBuffer);
//     const Vec3d restored = stored.Restore(lit, expected);
class StoredDiffuse {
public:
    StoredDiffuse(const rocks::Vec3d& baseColor, double metallic, SurfaceStorage storage) noexcept;

    // 저장한 색으로 비춘 빛 lit을 저장하기 전의 색으로 비춘 값으로 되돌린다. expected는 저장하기
    // 전의 색으로 셈한 빛이고, 화소가 어느 조합인지 찾는 데만 쓴다.
    rocks::Vec3d Restore(const rocks::Vec3d& lit, const rocks::Vec3d& expected) const noexcept;
    // 채널마다 저장한 색 ÷ 원래 색의 가장 작은 값이다.
    rocks::Vec3d Lowest() const noexcept;

private:
    static constexpr rocks::uint32 StateCount = 7;
    // 장치가 sRGB 8 bit로 바꿀 때 0.6칸까지 틀릴 수 있어(D3D), 딱 절반에 가까운 값은 두 쪽이 다
    // 맞다. base color 0.5가 187.516칸이라 하드웨어는 188, lavapipe는 187을 적는다.
    static constexpr rocks::uint32 RoundingCount = 2;

    // 저장한 확산색 ÷ 원래 확산색이다.
    rocks::Vec3d ratios_[StateCount][RoundingCount];
};

} // namespace sandbox
