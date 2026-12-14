#include <Core/Containers/Array.h>
#include <Core/Math/Float16.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <Renderer/LightProfileAtlas.h>
#include <Renderer/RectLightLtc.h>
#include <TestSupport/Test.h>

// RS9e3 광원 profile atlas CPU 시험이다(Docs/Design/Renderer 32.14.6절 — slice 0 LTC 표, 1부터
// IES): slice 배정·공유·넘침, LTC slice의 끝 texel 복제, IES 없는 자리 1, 배치 비교.
using namespace rocks;

namespace light_profile_atlas_tests_file {

namespace {

render::LightProfileAtlasSource Profile(uint32 slot, uint32 mips = 1) noexcept {
    return render::LightProfileAtlasSource{render::RenderTextureRef{SlotHandle{slot, 1}}, mips};
}

uint16 HalfAt(const Array<uint8>& bytes, usize texel, uint32 channel) noexcept {
    uint16 value = 0;
    platform::MemoryCopy(&value, bytes.Data() + texel * 8 + channel * 2, sizeof(value));
    return value;
}

} // namespace

// slice는 처음 넣은 순서로 1부터, 같은 texture는 같은 slice, 상한을 넘으면 NoSlice, null은 거부다.
TEST(LightProfileAtlas_SlicesShareAndOverflow) {
    SystemAllocator allocator;
    render::LightProfileAtlasLayout layout(allocator);
    CHECK(layout.SliceCount() == 1);
    CHECK(render::AddLightProfileAtlasSource(layout, Profile(7)).Value() == 1);
    CHECK(render::AddLightProfileAtlasSource(layout, Profile(3)).Value() == 2);
    CHECK(render::AddLightProfileAtlasSource(layout, Profile(7)).Value() == 1);
    CHECK(layout.SliceCount() == 3);
    // 상한 2: 셋째 profile은 넘친다(이미 있는 것은 그대로 받는다).
    CHECK(render::AddLightProfileAtlasSource(layout, Profile(9), 2).Value() ==
          render::LightProfileAtlasNoSlice);
    CHECK(render::AddLightProfileAtlasSource(layout, Profile(3), 2).Value() == 2);
    CHECK(render::AddLightProfileAtlasSource(layout, render::LightProfileAtlasSource{}).Error() ==
          ErrorCode::InvalidArgument);

    render::LightProfileAtlasLayout other(allocator);
    layout.resolution = render::LightProfileAtlasResolution;
    other.resolution = render::LightProfileAtlasResolution;
    CHECK(!render::SameLightProfileAtlasLayout(layout, other));
    REQUIRE(render::AddLightProfileAtlasSource(other, Profile(7)));
    REQUIRE(render::AddLightProfileAtlasSource(other, Profile(3)));
    CHECK(render::SameLightProfileAtlasLayout(layout, other));
    // mip 수가 달라도 다른 텍스처다(다시 그린다).
    other.sources[1].mips = 2;
    CHECK(!render::SameLightProfileAtlasLayout(layout, other));
}

// LTC slice: 표 안은 그대로, 오른쪽·아래 밖은 끝 열·행 texel이다(GPU 채우기 LTC 모드와 같다). IES
// 없는 자리는 (1, 0, 0, 0)이다. 크기가 틀리면 InvalidArgument다.
TEST(LightProfileAtlas_LtcAndUnitSlices) {
    SystemAllocator allocator;
    const uint32 resolution = render::LightProfileAtlasResolution;
    Array<uint8> ltc(allocator);
    REQUIRE(ltc.TryResize(usize{render::LtcTableSize} * render::LtcTableTextureHeight * 8));
    REQUIRE(render::BuildLtcTableTexels(ltc.View()));
    Array<uint8> slice(allocator);
    REQUIRE(slice.TryResize(render::LightProfileAtlasSliceBytes(resolution)));
    CHECK(slice.Size() == usize{resolution} * resolution * 8);
    REQUIRE(render::BuildLightProfileAtlasLtcSlice(ltc.View(), resolution, slice.View()));
    const auto ltcTexel = [&](uint32 x, uint32 y) noexcept {
        return usize{y} * render::LtcTableSize + x;
    };
    const auto atlasTexel = [&](uint32 x, uint32 y) noexcept { return usize{y} * resolution + x; };
    bool same = true;
    for (uint32 channel = 0; channel < 4; ++channel) {
        same = same &&
               HalfAt(slice, atlasTexel(5, 9), channel) == HalfAt(ltc, ltcTexel(5, 9), channel);
        same = same && HalfAt(slice, atlasTexel(63, 127), channel) ==
                           HalfAt(ltc, ltcTexel(63, 127), channel);
        // 열 64·마지막 열은 열 63, 행 128·마지막 행은 행 127이다.
        same = same &&
               HalfAt(slice, atlasTexel(64, 10), channel) == HalfAt(ltc, ltcTexel(63, 10), channel);
        same = same && HalfAt(slice, atlasTexel(resolution - 1, 70), channel) ==
                           HalfAt(ltc, ltcTexel(63, 70), channel);
        same = same && HalfAt(slice, atlasTexel(12, 128), channel) ==
                           HalfAt(ltc, ltcTexel(12, 127), channel);
        same = same && HalfAt(slice, atlasTexel(resolution - 1, resolution - 1), channel) ==
                           HalfAt(ltc, ltcTexel(63, 127), channel);
    }

    CHECK(same);
    CHECK(render::BuildLightProfileAtlasLtcSlice(ltc.View(), 64, slice.View()).Error() ==
          ErrorCode::InvalidArgument);

    REQUIRE(render::BuildLightProfileAtlasUnitSlice(resolution, slice.View()));
    const uint16 one = Float16::FromFloat(1.0f).bits;
    CHECK(HalfAt(slice, 0, 0) == one && HalfAt(slice, 0, 1) == 0 && HalfAt(slice, 0, 3) == 0);
    CHECK(HalfAt(slice, atlasTexel(resolution - 1, resolution - 1), 0) == one);
    CHECK(render::BuildLightProfileAtlasUnitSlice(resolution / 2, slice.View()).Error() ==
          ErrorCode::InvalidArgument);
}

} // namespace light_profile_atlas_tests_file
