#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/Allocator.h>

// 장면 RH(히트의 표면 — Docs/Design/RayScene 8.3절)다. 머티리얼이 다른 사각형들을 벽 앞에 놓고,
// 같은 view를 Deferred로 그린 GBuffer와 광선이 맞은 자리에서 평가한 표면을 견준다. 다층 표면
// 콘텐츠에서는 머티리얼의 상수에서 구한 값과 견준다. 장치가 광선을 쏘지 못하면 그리지 않는다.
namespace sandbox {

enum : rocks::uint32 {
    // 자원을 준비한다.
    RayHitSceneWarm = 0,
    // GBuffer를 읽는다.
    RayHitSceneRaster = 1,
    // 여기부터 표면의 값 하나씩이다(RaySurfaceKind 순).
    RayHitSceneRays = 2,
    RayHitSceneFrames = 7
};

// 벽 다음이 사각형들이다.
inline constexpr rocks::uint32 RayHitSceneObjects = 7;

enum class RayHitSceneObject : rocks::uint8 {
    // M_LitConstant다.
    Wall,
    // M_PolyteAttributes(기본색이 UV, tangent 공간 법선)와, 크기가 음수라 뒤집힌 같은 사각형이다.
    Attributes,
    Mirrored,
    // 뒤에서 보는 M_LitTwoSided다.
    TwoSided,
    // 텍스처를 읽는 M_UnlitTexture다.
    Texture,
    // 정점을 옮기는 M_Wpo다.
    Offset,
    // 뒤에서 보는 M_LitTwoSided인데 크기가 음수라 뒤집혔다. 법선의 부호를 본다.
    MirroredTwoSided
};

rocks::Mat4d RayHitSceneTransform(RayHitSceneObject object) noexcept;

// 다층 표면 콘텐츠의 사각형이다. 벽은 없다.
enum class RayHitLayeredObject : rocks::uint8 {
    // M_LayerA, M_LayerB, 둘을 섞은 M_LayerMix다.
    Dielectric,
    Metal,
    Mix
};

inline constexpr rocks::uint32 RayHitLayeredObjects = 3;

rocks::Mat4d RayHitLayeredTransform(RayHitLayeredObject object) noexcept;

struct RayHitSceneReadback {
    explicit RayHitSceneReadback(rocks::Allocator& allocator) noexcept
        : gbufferA(allocator), gbufferB(allocator), gbufferC(allocator), frames(allocator) {
    }

    // 장치가 광선을 쏘고 히트의 셰이더가 쿠킹에 있는가다.
    bool traces = false;
    bool present = false;
    bool layered = false;
    // 정사각형 화면의 한 변이다(화각 90도, +X를 본다).
    rocks::int32 size = 0;
    // RayHitSceneRaster 프레임의 GBuffer다.
    rocks::Array<rocks::uint8> gbufferA;
    rocks::Array<rocks::uint8> gbufferB;
    rocks::Array<rocks::uint8> gbufferC;
    // 프레임마다 후처리 앞의 장면 색(RGBA16Float)이다.
    rocks::Array<rocks::Array<rocks::uint8>> frames;
};

using RayHitSceneCheck = void (*)(bool, const char*) noexcept;

void CheckRayHitScene(const RayHitSceneReadback& run, RayHitSceneCheck check) noexcept;

} // namespace sandbox
