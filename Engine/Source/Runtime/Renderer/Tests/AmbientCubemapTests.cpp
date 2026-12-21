#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <RenderData/PostSettings.h>
#include <Renderer/AmbientCubemap.h>
#include <TestSupport/Test.h>

// TLV4b 시험이다(Docs/Design/Renderer 52.9절): ambient cubemap 목록 섞기(UE
// FFinalPostProcessSettings::UpdateEntry — lerp·× (1 − w)·거의 검정 제거·자리 없음), mip 식(UE
// SetupAmbientCubemapParameters·ComputeCubemapMipFromRoughness), 평균 색.
using namespace rocks;

namespace ambient_cubemap_tests_file {

render::RenderTextureRef Cube(uint32 index) noexcept {
    return render::RenderTextureRef{SlotHandle{index, 1}};
}

bool Near(float value, float expected) noexcept {
    return math::Abs(value - expected) <= 1.0e-6f;
}

bool Tint(const render::PostAmbientCubemap& entry, float r, float g, float b) noexcept {
    return Near(entry.tintMulScale[0], r) && Near(entry.tintMulScale[1], g) &&
           Near(entry.tintMulScale[2], b);
}

} // namespace ambient_cubemap_tests_file

using namespace ambient_cubemap_tests_file;

TEST(Renderer_AmbientCubemapUpdateEntry) {
    render::PostSettings post;
    CHECK(post.ambientCubemapCount == 0);
    const float white[3] = {1.0f, 1.0f, 1.0f};
    const float red[3] = {2.0f, 0.0f, 0.0f};

    // 빈 목록에 w 0.5: 색 × 0.5로 더한다.
    CHECK(render::UpdatePostAmbientCubemap(post, Cube(1), white, 0.5f));
    REQUIRE(post.ambientCubemapCount == 1);
    CHECK(post.ambientCubemaps[0].cubemap == Cube(1));
    CHECK(Tint(post.ambientCubemaps[0], 0.5f, 0.5f, 0.5f));

    // 같은 cube는 lerp(0.5, 2, 0.5) = (1.25, 0.25, 0.25)다.
    CHECK(render::UpdatePostAmbientCubemap(post, Cube(1), red, 0.5f));
    REQUIRE(post.ambientCubemapCount == 1);
    CHECK(Tint(post.ambientCubemaps[0], 1.25f, 0.25f, 0.25f));

    // 다른 cube: 앞 항목은 × 0.75, 새 항목은 색 × 0.25로 끝에 더한다.
    CHECK(render::UpdatePostAmbientCubemap(post, Cube(2), white, 0.25f));
    REQUIRE(post.ambientCubemapCount == 2);
    CHECK(Tint(post.ambientCubemaps[0], 0.9375f, 0.1875f, 0.1875f));
    CHECK(post.ambientCubemaps[1].cubemap == Cube(2));
    CHECK(Tint(post.ambientCubemaps[1], 0.25f, 0.25f, 0.25f));

    // NaN·0·음수 weight는 바꾸지 않는다(참). 빈 ref는 거짓이다.
    CHECK(render::UpdatePostAmbientCubemap(post, Cube(3), white, 0.0f));
    CHECK(render::UpdatePostAmbientCubemap(post, Cube(3), white, -1.0f));
    CHECK(render::UpdatePostAmbientCubemap(post, Cube(3), white,
                                           platform::PlatformMath::QuietNaN<float>()));
    CHECK(post.ambientCubemapCount == 2);
    CHECK(!render::UpdatePostAmbientCubemap(post, render::RenderTextureRef{}, white, 1.0f));
    CHECK(post.ambientCubemapCount == 2);

    // 1 초과는 1로 자른다: 다른 cube는 × 0이라 거의 검정 — 순서를 지키며 빠지고 새 항목만 남는다.
    CHECK(render::UpdatePostAmbientCubemap(post, Cube(3), white, 4.0f));
    REQUIRE(post.ambientCubemapCount == 1);
    CHECK(post.ambientCubemaps[0].cubemap == Cube(3));
    CHECK(Tint(post.ambientCubemaps[0], 1.0f, 1.0f, 1.0f));
    CHECK(post.ambientCubemaps[1].cubemap.IsNull());

    // 거의 검정(성분 제곱 < 10⁻⁵ — 0.003² = 9 × 10⁻⁶)인 새 항목은 더하지 않는다(참).
    const float dim[3] = {0.006f, 0.006f, 0.006f};
    CHECK(render::UpdatePostAmbientCubemap(post, Cube(4), dim, 0.5f));
    CHECK(post.ambientCubemapCount == 1);
    CHECK(Near(post.ambientCubemaps[0].tintMulScale[0], 0.5f));

    // 가운데 항목이 거의 검정이 되면 순서를 지키며 빠진다: C1 8 → (C1 4, C2 0.004 — 제곱 1.6 ×
    // 10⁻⁵, 남는다) → C3 w 0.5로 C1 2, C2 0.002(제곱 4 × 10⁻⁶ — 빠진다), C3 4다.
    render::PostSettings middle;
    const float bright[3] = {8.0f, 8.0f, 8.0f};
    const float faint[3] = {0.008f, 0.0f, 0.0f};
    CHECK(render::UpdatePostAmbientCubemap(middle, Cube(1), bright, 1.0f));
    CHECK(render::UpdatePostAmbientCubemap(middle, Cube(2), faint, 0.5f));
    REQUIRE(middle.ambientCubemapCount == 2);
    CHECK(Tint(middle.ambientCubemaps[1], 0.004f, 0.0f, 0.0f));
    CHECK(render::UpdatePostAmbientCubemap(middle, Cube(3), bright, 0.5f));
    REQUIRE(middle.ambientCubemapCount == 2);
    CHECK(middle.ambientCubemaps[0].cubemap == Cube(1));
    CHECK(Tint(middle.ambientCubemaps[0], 2.0f, 2.0f, 2.0f));
    CHECK(middle.ambientCubemaps[1].cubemap == Cube(3));
    CHECK(Tint(middle.ambientCubemaps[1], 4.0f, 4.0f, 4.0f));

    // 자리가 없으면(4개) 거짓이고 앞 항목의 갱신(× (1 − w))은 남는다.
    render::PostSettings full;
    for (uint32 index = 0; index < render::PostSettings::MaxAmbientCubemaps; ++index) {
        full.ambientCubemaps[index].cubemap = Cube(10 + index);
        full.ambientCubemaps[index].tintMulScale[0] = 1.0f;
        full.ambientCubemaps[index].tintMulScale[1] = 1.0f;
        full.ambientCubemaps[index].tintMulScale[2] = 1.0f;
    }

    full.ambientCubemapCount = render::PostSettings::MaxAmbientCubemaps;
    CHECK(!render::UpdatePostAmbientCubemap(full, Cube(20), white, 0.5f));
    CHECK(full.ambientCubemapCount == render::PostSettings::MaxAmbientCubemaps);
    CHECK(Tint(full.ambientCubemaps[3], 0.5f, 0.5f, 0.5f));
}

TEST(Renderer_AmbientCubemapMips) {
    CHECK(render::AmbientCubemapMipCount(0) == 0.0);
    CHECK(render::AmbientCubemapMipCount(1) == 1.0);
    CHECK(render::AmbientCubemapMipCount(64) == 7.0);
    CHECK(render::AmbientCubemapDiffuseMip(7.0) == 3.0);
    // roughness 1: 단계 3 → 7 − 1 − 3 = 3, roughness 0.5: 단계 4.15 → 1.85다.
    CHECK(math::Abs(render::AmbientCubemapSpecularMip(1.0, 7.0) - 3.0) <= 1.0e-12);
    CHECK(math::Abs(render::AmbientCubemapSpecularMip(0.5, 7.0) - 1.85) <= 1.0e-12);
    // roughness 0은 하한 10⁻⁴(단계 3 + 1.15 × 13.2877)이다.
    const double floor = 7.0 - 1.0 - (3.0 + 1.15 * platform::PlatformMath::Log2(1.0e4));
    CHECK(math::Abs(render::AmbientCubemapSpecularMip(0.0, 7.0) - floor) <= 1.0e-9);

    const Vec3d faces[6] = {Vec3d(6.0, 0.0, 0.0), Vec3d(0.0, 6.0, 0.0), Vec3d(0.0, 0.0, 6.0),
                            Vec3d(6.0, 6.0, 6.0), Vec3d(0.0, 0.0, 0.0), Vec3d(12.0, 0.0, 6.0)};
    const Vec3d average = render::AmbientCubemapAverageColor(faces);
    CHECK(average.x == 4.0 && average.y == 2.0 && average.z == 3.0);
}
