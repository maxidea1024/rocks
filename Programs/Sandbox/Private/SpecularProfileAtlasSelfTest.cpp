#include "SpecularProfileAtlasSelfTest.h"

#include "ProfileAtlasTestRig.h"
#include "SandboxShaders.h"
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Platform/PlatformMath.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RenderSpecularProfileTable.h>
#include <Renderer/SpecularProfileAtlas.h>
#include <Renderer/SpecularProfileAtlasGpu.h>
#include <Shared/SpecularProfileLayout.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;

constexpr uint32 Resolution = 64;
// 흰 slice, 곡선 slice, 텍스처 slice다.
constexpr uint32 SliceCount = 3;
constexpr uint32 CurveSlice = 1;
constexpr uint32 TextureSlice = 2;
constexpr uint32 TextureSeed = 5;
// 곡선의 half 반올림과 필터 자리의 반올림이다.
constexpr float TableTolerance = 0.003f;
// 표본 하나가 지평선 이쪽저쪽으로 갈릴 수 있는 정도다.
constexpr float AverageTolerance = 0.02f;
constexpr double MinimumRoughness = 0.02;

struct Angles {
    double first = 0.0;
    double second = 0.0;
};

// 곡선 slice의 색이다. 곡선이 가로 자리의 일차식이라 어느 표본 수에서나 같다.
void CurveColor(double first, double second, double (&out)[3]) noexcept {
    out[0] = first;
    out[1] = first * 0.5 * (1.0 - second);
    out[2] = (1.0 - first) * second;
}

double RadicalInverse(uint32 index) noexcept {
    double value = 0.0;
    double digit = 0.5;
    for (; index != 0; index >>= 1) {
        value += (index & 1u) != 0 ? digit : 0.0;
        digit *= 0.5;
    }

    return value;
}

// GGX의 보이는 법선이다(셰이더 SampleGgxVisibleNormal과 같은 식 — Heitz 2018).
Vec3d VisibleNormal(const Vec3d& view, double alpha, double u, double v) noexcept {
    const Vec3d stretched =
        Vec3d(alpha * view.x, alpha * view.y, view.z).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
    const double lengthSquared = stretched.x * stretched.x + stretched.y * stretched.y;
    const double scale = lengthSquared > 0.0 ? 1.0 / math::Sqrt(lengthSquared) : 0.0;
    const Vec3d t1 = lengthSquared > 0.0 ? Vec3d(-stretched.y * scale, stretched.x * scale, 0.0)
                                         : Vec3d(1.0, 0.0, 0.0);
    const Vec3d t2 = Cross(stretched, t1);
    const double radius = math::Sqrt(u);
    const double phi = 2.0 * 3.14159265358979323846 * v;
    const double p1 = radius * platform::PlatformMath::Cos(phi);
    const double share = 0.5 * (1.0 + stretched.z);
    const double p2 = (1.0 - share) * math::Sqrt(math::Max(1.0 - p1 * p1, 0.0)) +
                      share * radius * platform::PlatformMath::Sin(phi);
    const double p3 = math::Sqrt(math::Max(1.0 - p1 * p1 - p2 * p2, 0.0));
    const Vec3d normal = t1 * p1 + t2 * p2 + stretched * p3;
    return Vec3d(alpha * normal.x, alpha * normal.y, math::Max(normal.z, 0.0))
        .NormalizedOr(Vec3d(0.0, 0.0, 1.0));
}

// 환경광 표의 텍셀 하나를 CPU로 평균한 값이다.
void AverageColor(double viewCosine, double roughness, double (&out)[3]) noexcept {
    const double alpha = roughness * roughness;
    const Vec3d view(math::Sqrt(math::Max(1.0 - viewCosine * viewCosine, 0.0)), 0.0, viewCosine);
    double count = 0.0;
    out[0] = out[1] = out[2] = 0.0;
    for (uint32 index = 0; index < render::SpecularProfileFilterSamples; ++index) {
        const Vec3d normal = VisibleNormal(
            view, alpha, static_cast<double>(index) / render::SpecularProfileFilterSamples,
            RadicalInverse(index));
        const double lightCosine = 2.0 * Dot(view, normal) * normal.z - view.z;
        if (lightCosine <= 0.0) {
            continue;
        }

        double color[3];
        CurveColor(viewCosine, math::Min(lightCosine, 1.0), color);
        for (uint32 channel = 0; channel < 3; ++channel) {
            out[channel] += color[channel];
        }

        count += 1.0;
    }

    for (double& value : out) {
        value /= math::Max(count, 1.0);
    }
}

bool FillTable(render::RenderSpecularProfileTable& table, Allocator& allocator) noexcept {
    Array<render::RenderSpecularProfileSample> curves(allocator);
    if (!curves.TryResize(render::RenderSpecularProfileSamples)) {
        return false;
    }

    for (uint32 index = 0; index < render::RenderSpecularProfileSamples; ++index) {
        const float position = static_cast<float>(index) /
                               static_cast<float>(render::RenderSpecularProfileSamples - 1);
        curves[index] = render::RenderSpecularProfileSample{
            {position, position * 0.5f, 1.0f - position}, {1.0f, 1.0f - position, position}};
    }

    render::RenderSpecularProfileDesc desc;
    desc.curves = curves.View();
    if (!table.Add(render::RenderSpecularProfileId{SlotHandle{CurveSlice, 1}}, desc)) {
        return false;
    }

    // 둘째 밉이 표와 같은 크기다.
    desc.halfVector = true;
    desc.texture = {render::RenderTextureRef{}, Resolution * 2, Resolution * 2, 2};
    return table.Add(render::RenderSpecularProfileId{SlotHandle{TextureSlice, 1}}, desc).IsOk() &&
           table.RowCount() == SliceCount;
}

bool BuildAtlas(ProfileAtlasTestRig& rig, render::ShaderSet& set,
                const render::SpecularProfileAtlasShaders& opened,
                const render::RenderSpecularProfileTable& table,
                Span<const render::RenderTextureRef> textures, Array<uint16>& out) noexcept {
    render::RenderHandle exported;
    {
        render::RenderGraph graph(rig.Desc());
        // 수가 맞지 않는 입력은 pass를 넣지 않고 거부한다.
        auto rejected =
            render::AddSpecularProfileAtlas(graph, rig.cache, set, &opened, table, {}, Resolution);
        rig.Check(!rejected && rejected.Error() == ErrorCode::InvalidArgument,
                  "a texture list of another size is rejected with InvalidArgument");
        auto atlas = render::AddSpecularProfileAtlas(graph, rig.cache, set, &opened, table,
                                                     textures, Resolution);
        rig.Check(atlas.IsOk(), "the atlas passes are added");
        auto handle = atlas ? graph.ExportTexture(atlas.Value())
                            : Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument);
        const bool executed = rig.Execute(graph, handle.IsOk(), "the atlas graph executes");
        exported = executed ? handle.Value() : render::RenderHandle{};
    }

    return rig.ReadAtlas(exported,
                         render::SpecularProfileSliceValues(Resolution) * table.RowCount(), out);
}

float ValueAt(const Array<uint16>& atlas, uint32 slice, uint32 x, uint32 y,
              uint32 channel) noexcept {
    const usize first = render::SpecularProfileSliceValues(Resolution) * slice;
    return platform::PlatformMath::HalfToFloat(
        atlas[first + (usize{y} * Resolution + x) * 4 + channel]);
}

// slice의 표 하나가 expected(x, y, color)와 같은가다.
template <class Expected>
bool TableMatches(const Array<uint16>& atlas, uint32 slice, uint32 table, float tolerance,
                  Expected expected) noexcept {
    for (uint32 y = 0; y < Resolution; ++y) {
        for (uint32 x = 0; x < Resolution; ++x) {
            double color[3];
            expected(x, y, color);
            for (uint32 channel = 0; channel < 3; ++channel) {
                const float actual = ValueAt(atlas, slice, x, table * Resolution + y, channel);
                // NaN도 어긋난 것이다.
                if (!(math::Abs(actual - static_cast<float>(color[channel])) <= tolerance)) {
                    printf("    slice %u table %u (%u, %u) channel %u: GPU %.6g expected %.6g\n",
                           slice, table, x, y, channel, static_cast<double>(actual),
                           color[channel]);
                    return false;
                }
            }
        }
    }

    return true;
}

// 텍셀 가운데의 두 각도다.
Angles AnglesAt(uint32 x, uint32 y) noexcept {
    return Angles{(x + 0.5) / Resolution, (y + 0.5) / Resolution};
}

void White(uint32, uint32, double (&out)[3]) noexcept {
    out[0] = out[1] = out[2] = 1.0;
}

void CheckSlices(ProfileAtlasTestRig& rig, const Array<uint16>& atlas) noexcept {
    rig.Check(TableMatches(atlas, 0, 0, TableTolerance, White) &&
                  TableMatches(atlas, 0, 1, TableTolerance, White),
              "the default slice is white");
    const auto curves = [](uint32 x, uint32 y, double (&out)[3]) noexcept {
        const Angles angles = AnglesAt(x, y);
        CurveColor(angles.first, angles.second, out);
    };
    rig.Check(TableMatches(atlas, CurveSlice, 0, TableTolerance, curves),
              "the direct light table is the product of the curves");
    const auto average = [](uint32 x, uint32 y, double (&out)[3]) noexcept {
        const Angles angles = AnglesAt(x, y);
        AverageColor(angles.first, math::Max(angles.second, MinimumRoughness), out);
    };
    rig.Check(TableMatches(atlas, CurveSlice, 1, AverageTolerance, average),
              "the environment table averages the visible normals");
    const auto texture = [](uint32 x, uint32 y, double (&out)[3]) noexcept {
        for (uint32 channel = 0; channel < 3; ++channel) {
            out[channel] = ProfileAtlasTestRig::PatternByte(TextureSeed, x, y, channel) / 255.0;
        }
    };
    rig.Check(TableMatches(atlas, TextureSlice, 0, TableTolerance, texture),
              "the texture profile reads the mip that fits the table");
    bool formats = true;
    for (uint32 slice = 0; slice < SliceCount; ++slice) {
        const float format =
            ValueAt(atlas, slice, 0, render::SpecularProfileTables * Resolution, 0);
        formats = formats && format == (slice == TextureSlice ? 1.0f : 0.0f);
    }

    rig.Check(formats, "the last row holds the lookup of each profile");
}

} // namespace

uint32 RunSpecularProfileAtlasChecks(const char* name, graphics::Device& device,
                                     Allocator& allocator) noexcept {
    ProfileAtlasTestRig rig(device, allocator, name, "specular profile atlas");
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        rig.Check(false, "the active engine shader set is ready");
        return rig.Finish();
    }

    render::SpecularProfileAtlasShaders opened;
    rig.Check(render::OpenSpecularProfileAtlas(allocator, *set, opened).IsOk(),
              "the atlas shader opens");
    render::RenderSpecularProfileTable table(allocator);
    const bool filled = FillTable(table, allocator);
    rig.Check(filled, "the profile table is filled");
    if (opened.fillMap == nullptr || !filled) {
        return rig.Finish();
    }

    const render::RenderHandle texture = rig.MakePattern(TextureSeed, Resolution, 2);
    const render::RenderTextureRef textures[SliceCount] = {
        {}, {}, render::RenderTextureRef{texture.slot}};
    Array<uint16> atlas(allocator);
    if (!texture.IsNull() && BuildAtlas(rig, *set, opened, table, textures, atlas)) {
        CheckSlices(rig, atlas);
    }

    // 살아 있는 profile이 없으면 셰이더 없이 흰 slice를 올린다.
    const render::RenderSpecularProfileTable empty(allocator);
    const render::RenderTextureRef none[1] = {};
    if (BuildAtlas(rig, *set, opened, empty, none, atlas)) {
        rig.Check(TableMatches(atlas, 0, 0, TableTolerance, White) &&
                      TableMatches(atlas, 0, 1, TableTolerance, White),
                  "an empty table uploads a white slice");
    }

    rig.Retire(texture);
    return rig.Finish();
}

} // namespace sandbox
