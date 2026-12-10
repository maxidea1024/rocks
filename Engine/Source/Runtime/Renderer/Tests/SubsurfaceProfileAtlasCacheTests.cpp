#include <Core/Containers/Span.h>
#include <Core/Memory/SystemAllocator.h>
#include <MaterialSchema/SubsurfaceProfileMath.h>
#include <MaterialSchema/SubsurfaceProfileSettings.h>
#include <RenderData/RenderSubsurfaceProfileDesc.h>
#include <Renderer/RenderSubsurfaceProfileTable.h>
#include <Renderer/SubsurfaceProfileAtlas.h>
#include <Renderer/SubsurfaceProfileAtlasCache.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// RS9b1b2b 시험이다(Docs/Design/Renderer 32.6.10절): atlas CPU 값은 처음에 모든 행을, 그 뒤에는
// profile 표의 바뀐 행만 다시 계산한다. 표본 채널·인코딩·높이가 바뀌면 모두 다시 계산한다. 높이는
// 최소 64행이고 표 밖 행은 0이다. 할당 실패·준비 안 된 표는 아무것도 바꾸지 않는다. 텍스처 형식은
// RGBA16Unorm의 표본·필터 능력으로 고른다.
using namespace rocks;

namespace subsurface_profile_atlas_cache_tests_file {

using render::RenderSubsurfaceProfileTable;
using render::SubsurfaceAtlasEncoding;
using render::SubsurfaceProfileAtlasCache;
using render::SubsurfaceSamplingChannel;

constexpr auto ByMfp = SubsurfaceSamplingChannel::MaxMeanFreePath;
constexpr auto ByDmfp = SubsurfaceSamplingChannel::MaxDiffuseMeanFreePath;
constexpr usize RowValues = render::SubsurfaceAtlasRowValues;

render::RenderSubsurfaceProfileId Profile(uint32 index) noexcept {
    return render::RenderSubsurfaceProfileId{SlotHandle{index, 1}};
}

// meanFreePathDistance로 구별하는 profile 값이다(Wide가 아닌 값 — 두 표본 채널이 다른 행이 되게
// MFP 색은 채널마다 다르다).
material::SubsurfaceProfileSettings Settings(float distance) noexcept {
    material::SubsurfaceProfileSettings settings;
    settings.meanFreePathDistance = distance;
    settings.surfaceAlbedo = LinearColor(0.2f, 0.95f, 0.6f, 1.0f);
    settings.meanFreePathColor = LinearColor(1.0f, 0.5f, 0.05f, 1.0f);
    return settings;
}

bool AddProfile(RenderSubsurfaceProfileTable& table, uint32 index,
                const material::SubsurfaceProfileSettings& settings) noexcept {
    render::RenderSubsurfaceProfileAdd add;
    add.id = Profile(index);
    add.desc.settings = &settings;
    return table.Reserve(Span<const render::RenderSubsurfaceProfileAdd>(&add, 1)).IsOk() &&
           table.Add(add.id, add.desc).IsOk();
}

// 캐시의 row 행이 settings를 직접 계산한 행과 같은가다.
bool RowMatches(const SubsurfaceProfileAtlasCache& cache, uint32 row,
                const material::SubsurfaceProfileSettings& settings,
                SubsurfaceSamplingChannel channel, SubsurfaceAtlasEncoding encoding) noexcept {
    uint16 expected[RowValues] = {};
    if (!render::BuildSubsurfaceProfileRow(settings, channel, encoding, expected)) {
        return false;
    }

    const Span<const uint16> values = cache.Values();
    for (usize index = 0; index < RowValues; ++index) {
        if (values[static_cast<usize>(row) * RowValues + index] != expected[index]) {
            return false;
        }
    }

    return true;
}

bool RowIsZero(const SubsurfaceProfileAtlasCache& cache, uint32 row) noexcept {
    const Span<const uint16> values = cache.Values();
    for (usize index = 0; index < RowValues; ++index) {
        if (values[static_cast<usize>(row) * RowValues + index] != 0) {
            return false;
        }
    }

    return true;
}

// 첫 Update는 모든 행을 계산한다(행 0 기본 사람 피부). 높이는 64행이고 표 밖 행은 0이다. 바뀐 행은
// 비워진다.
TEST(SubsurfaceProfileAtlasCache_FirstUpdateBuildsAllRows) {
    SystemAllocator allocator;
    RenderSubsurfaceProfileTable table(allocator);
    SubsurfaceProfileAtlasCache cache(allocator);
    CHECK(cache.Height() == 0);
    CHECK(cache.Revision() == 0);
    CHECK(cache.Values().IsEmpty());
    REQUIRE(cache.Update(table, ByMfp, SubsurfaceAtlasEncoding::Unorm16));
    CHECK(cache.Height() == render::SubsurfaceAtlasMinRowCount);
    CHECK(cache.Values().Size() == render::SubsurfaceAtlasMinRowCount * RowValues);
    CHECK(cache.Revision() == 1);
    CHECK(cache.RowsBuilt() == 1);
    CHECK(cache.Encoding() == SubsurfaceAtlasEncoding::Unorm16);
    CHECK(table.ChangedRows().IsEmpty());
    CHECK(RowMatches(cache, 0, material::DefaultSkinSubsurfaceProfile(), ByMfp,
                     SubsurfaceAtlasEncoding::Unorm16));
    CHECK(RowIsZero(cache, 1));
    CHECK(RowIsZero(cache, render::SubsurfaceAtlasMinRowCount - 1));
}

// 추가·갱신·제거는 그 행만 다시 계산한다. 바뀐 것이 없으면 revision이 그대로다. 지운 행은 기본
// profile 값(SubsurfaceProfileSettings{} — UE 빈 행)이다.
TEST(SubsurfaceProfileAtlasCache_RebuildsOnlyChangedRows) {
    SystemAllocator allocator;
    RenderSubsurfaceProfileTable table(allocator);
    SubsurfaceProfileAtlasCache cache(allocator);
    REQUIRE(cache.Update(table, ByMfp, SubsurfaceAtlasEncoding::Unorm16));
    const material::SubsurfaceProfileSettings a = Settings(1.0f);
    const material::SubsurfaceProfileSettings b = Settings(2.0f);
    REQUIRE(AddProfile(table, 1, a));
    REQUIRE(AddProfile(table, 2, b));
    REQUIRE(cache.Update(table, ByMfp, SubsurfaceAtlasEncoding::Unorm16));
    CHECK(cache.Revision() == 2);
    CHECK(cache.RowsBuilt() == 3);
    CHECK(RowMatches(cache, 1, a, ByMfp, SubsurfaceAtlasEncoding::Unorm16));
    CHECK(RowMatches(cache, 2, b, ByMfp, SubsurfaceAtlasEncoding::Unorm16));

    REQUIRE(cache.Update(table, ByMfp, SubsurfaceAtlasEncoding::Unorm16));
    CHECK(cache.Revision() == 2);
    CHECK(cache.RowsBuilt() == 3);

    const material::SubsurfaceProfileSettings c = Settings(5.0f);
    render::RenderSubsurfaceProfileDesc update;
    update.settings = &c;
    REQUIRE(table.Update(Profile(1), update));
    REQUIRE(cache.Update(table, ByMfp, SubsurfaceAtlasEncoding::Unorm16));
    CHECK(cache.Revision() == 3);
    CHECK(cache.RowsBuilt() == 4);
    CHECK(RowMatches(cache, 1, c, ByMfp, SubsurfaceAtlasEncoding::Unorm16));
    CHECK(RowMatches(cache, 2, b, ByMfp, SubsurfaceAtlasEncoding::Unorm16));

    REQUIRE(table.Remove(Profile(2)));
    REQUIRE(cache.Update(table, ByMfp, SubsurfaceAtlasEncoding::Unorm16));
    CHECK(cache.Revision() == 4);
    CHECK(cache.RowsBuilt() == 5);
    CHECK(RowMatches(cache, 2, material::SubsurfaceProfileSettings{}, ByMfp,
                     SubsurfaceAtlasEncoding::Unorm16));
    CHECK(table.ChangedRows().IsEmpty());
}

// 표본 채널이나 인코딩이 바뀌면 모든 행을 다시 계산한다(값이 그 기준으로 바뀐다).
TEST(SubsurfaceProfileAtlasCache_ChannelOrEncodingRebuildsAll) {
    SystemAllocator allocator;
    RenderSubsurfaceProfileTable table(allocator);
    SubsurfaceProfileAtlasCache cache(allocator);
    const material::SubsurfaceProfileSettings a = Settings(20.0f);
    REQUIRE(AddProfile(table, 1, a));
    REQUIRE(cache.Update(table, ByMfp, SubsurfaceAtlasEncoding::Unorm16));
    CHECK(cache.RowsBuilt() == 2);

    REQUIRE(cache.Update(table, ByDmfp, SubsurfaceAtlasEncoding::Unorm16));
    CHECK(cache.Revision() == 2);
    CHECK(cache.RowsBuilt() == 4);
    CHECK(RowMatches(cache, 0, material::DefaultSkinSubsurfaceProfile(), ByDmfp,
                     SubsurfaceAtlasEncoding::Unorm16));
    CHECK(RowMatches(cache, 1, a, ByDmfp, SubsurfaceAtlasEncoding::Unorm16));
    CHECK(!RowMatches(cache, 1, a, ByMfp, SubsurfaceAtlasEncoding::Unorm16));

    REQUIRE(cache.Update(table, ByDmfp, SubsurfaceAtlasEncoding::Float16));
    CHECK(cache.Revision() == 3);
    CHECK(cache.RowsBuilt() == 6);
    CHECK(cache.Encoding() == SubsurfaceAtlasEncoding::Float16);
    CHECK(RowMatches(cache, 1, a, ByDmfp, SubsurfaceAtlasEncoding::Float16));
}

// 행 수가 64를 넘으면 높이가 행 수가 되고 모든 행을 다시 계산한다.
TEST(SubsurfaceProfileAtlasCache_GrowsPastMinimumRows) {
    SystemAllocator allocator;
    RenderSubsurfaceProfileTable table(allocator);
    SubsurfaceProfileAtlasCache cache(allocator);
    REQUIRE(cache.Update(table, ByMfp, SubsurfaceAtlasEncoding::Unorm16));
    const material::SubsurfaceProfileSettings a = Settings(1.0f);
    for (uint32 index = 1; index <= render::SubsurfaceAtlasMinRowCount; ++index) {
        REQUIRE(AddProfile(table, index, a));
    }

    REQUIRE(table.RowCount() == render::SubsurfaceAtlasMinRowCount + 1);
    REQUIRE(cache.Update(table, ByMfp, SubsurfaceAtlasEncoding::Unorm16));
    CHECK(cache.Height() == render::SubsurfaceAtlasMinRowCount + 1);
    CHECK(cache.Values().Size() == (render::SubsurfaceAtlasMinRowCount + 1) * RowValues);
    CHECK(cache.RowsBuilt() == 1 + render::SubsurfaceAtlasMinRowCount + 1);
    CHECK(RowMatches(cache, render::SubsurfaceAtlasMinRowCount, a, ByMfp,
                     SubsurfaceAtlasEncoding::Unorm16));
}

// 준비되지 않은 표(기본 행 할당 실패)는 NotReady다. 할당 실패는 OutOfMemory이고 값·높이·revision과
// 표의 바뀐 행이 그대로다(다음 Update가 다시 한다).
TEST(SubsurfaceProfileAtlasCache_FailuresChangeNothing) {
    SystemAllocator system;
    test::NFailAllocator failing(system);
    failing.FailOnAttempt(1);
    RenderSubsurfaceProfileTable unready(failing);
    failing.DisableFailure();
    REQUIRE(!unready.Ready());
    SubsurfaceProfileAtlasCache cache(failing);
    CHECK(cache.Update(unready, ByMfp, SubsurfaceAtlasEncoding::Unorm16).Error() ==
          ErrorCode::NotReady);
    CHECK(cache.Revision() == 0);

    RenderSubsurfaceProfileTable table(system);
    failing.FailOnAttempt(1);
    CHECK(cache.Update(table, ByMfp, SubsurfaceAtlasEncoding::Unorm16).Error() ==
          ErrorCode::OutOfMemory);
    CHECK(cache.Revision() == 0);
    CHECK(cache.Height() == 0);
    CHECK(table.ChangedRows().Size() == 1);
    failing.DisableFailure();
    REQUIRE(cache.Update(table, ByMfp, SubsurfaceAtlasEncoding::Unorm16));
    CHECK(cache.Revision() == 1);

    // 높이를 키우는 전체 재계산의 실패도 옛 값을 남긴다.
    const material::SubsurfaceProfileSettings a = Settings(1.0f);
    for (uint32 index = 1; index <= render::SubsurfaceAtlasMinRowCount; ++index) {
        REQUIRE(AddProfile(table, index, a));
    }

    failing.FailOnAttempt(1);
    CHECK(cache.Update(table, ByMfp, SubsurfaceAtlasEncoding::Unorm16).Error() ==
          ErrorCode::OutOfMemory);
    CHECK(cache.Revision() == 1);
    CHECK(cache.Height() == render::SubsurfaceAtlasMinRowCount);
    CHECK(RowIsZero(cache, 1));
    CHECK(table.ChangedRows().Size() == render::SubsurfaceAtlasMinRowCount);
    failing.DisableFailure();
    REQUIRE(cache.Update(table, ByMfp, SubsurfaceAtlasEncoding::Unorm16));
    CHECK(cache.Height() == render::SubsurfaceAtlasMinRowCount + 1);
    CHECK(RowMatches(cache, 1, a, ByMfp, SubsurfaceAtlasEncoding::Unorm16));
}

// 텍스처 형식: RGBA16Unorm을 표본·선형 필터할 수 있어야 그 형식이고 아니면 RGBA16Float다.
TEST(SubsurfaceProfileAtlasCache_FormatFollowsDeviceCaps) {
    using graphics::PixelFormat;
    using graphics::PixelFormatCaps;
    CHECK(render::SubsurfaceProfileAtlasFormat(
              PixelFormatCaps::Sampled | PixelFormatCaps::Filterable) == PixelFormat::RGBA16Unorm);
    CHECK(render::SubsurfaceProfileAtlasFormat(PixelFormatCaps::Sampled) ==
          PixelFormat::RGBA16Float);
    CHECK(render::SubsurfaceProfileAtlasFormat(PixelFormatCaps::None) == PixelFormat::RGBA16Float);
    CHECK(render::SubsurfaceAtlasEncodingFor(PixelFormat::RGBA16Unorm) ==
          SubsurfaceAtlasEncoding::Unorm16);
    CHECK(render::SubsurfaceAtlasEncodingFor(PixelFormat::RGBA16Float) ==
          SubsurfaceAtlasEncoding::Float16);
}

} // namespace subsurface_profile_atlas_cache_tests_file
