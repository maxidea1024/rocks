#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/ControlParameterUnit.h"
#include "../Private/ControlPatchCurve.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// patch 곡선의 점과 단위 글자 시험이다(Docs/Design/AudioSystem 3.65.4절): 값이 엔진과 같고,
// Custom의 키 자리와 계단, 끊기는 값, 엔진이 받지 않는 설정을 본다.
namespace control_patch_curve_tests_file {

using namespace rocks;
using editor::BuildControlPatchCurve;
using editor::ControlPatchCurveParts;

using Points = Array<ui::ChartPoint>;

bool Ascends(const Points& points) noexcept {
    for (usize at = 1; at < points.Size(); ++at) {
        if (points[at].x < points[at - 1].x) {
            return false;
        }
    }

    return !points.IsEmpty() && points[0].x == 0.0 && points[points.Size() - 1].x == 1.0;
}

bool Has(const Points& points, float x, float y) noexcept {
    for (const ui::ChartPoint& point : points) {
        if (point.x == static_cast<double>(x) && point.y == static_cast<double>(y)) {
            return true;
        }
    }

    return false;
}

TEST(EditorAudio_ControlPatchCurveMatchesEngine) {
    SystemAllocator allocator;
    const TangentCurve custom(allocator);
    Points points(allocator);
    for (uint32 kind = 0; kind < static_cast<uint32>(audio::ControlCurveKind::Custom); ++kind) {
        const auto curve = static_cast<audio::ControlCurveKind>(kind);
        for (const float scalar : {0.1f, 2.5f, 10.0f}) {
            REQUIRE(BuildControlPatchCurve(curve, scalar, custom, points));
            REQUIRE(points.Size() == ControlPatchCurveParts + 1 && Ascends(points));
            for (const ui::ChartPoint& point : points) {
                const float value =
                    audio::ApplyControlCurve(curve, scalar, static_cast<float>(point.x));
                CHECK(math::IsFinite(value) ? point.y == static_cast<double>(value)
                                            : math::IsNaN(point.y));
            }
        }
    }

    // 0에서의 Log만 유한하지 않다.
    REQUIRE(BuildControlPatchCurve(audio::ControlCurveKind::Log, 2.5f, custom, points));
    CHECK(math::IsNaN(points[0].y) && !math::IsNaN(points[1].y));
}

TEST(EditorAudio_ControlPatchCurveCustomKeys) {
    SystemAllocator allocator;
    TangentCurve custom(allocator);
    const TangentCurveKey keys[] = {{.time = -1.0f, .value = 0.0f, .interp = CurveInterp::Linear},
                                    {.time = 0.0f, .value = 0.5f, .interp = CurveInterp::Constant},
                                    {.time = 0.3f, .value = 0.9f, .interp = CurveInterp::Linear},
                                    {.time = 0.5f, .value = 0.1f, .interp = CurveInterp::Linear},
                                    {.time = 2.0f, .value = 1.0f, .interp = CurveInterp::Linear}};
    REQUIRE(custom.TrySetKeys(keys));
    Points points(allocator);
    REQUIRE(BuildControlPatchCurve(audio::ControlCurveKind::Custom, 2.5f, custom, points));
    CHECK(Ascends(points));
    // 0.3은 칸 사이라 키 점과 계단 끝 점이 더 있다. 0과 0.5는 칸 자리다.
    CHECK(points.Size() == ControlPatchCurveParts + 3);
    CHECK(Has(points, 0.3f, 0.5f) && Has(points, 0.3f, 0.9f) && Has(points, 0.5f, 0.1f));
    CHECK(points[0].y == 0.5);
    for (const ui::ChartPoint& point : points) {
        if (point.x != static_cast<double>(0.3f)) {
            CHECK(point.y == static_cast<double>(custom.Evaluate(static_cast<float>(point.x))));
        }
    }

    // 키가 없으면 엔진처럼 기본값의 선이다.
    custom.Reset();
    REQUIRE(BuildControlPatchCurve(audio::ControlCurveKind::Custom, 2.5f, custom, points));
    REQUIRE(points.Size() == ControlPatchCurveParts + 1);
    CHECK(points[0].y == 0.0 && points[ControlPatchCurveParts].y == 0.0);
}

TEST(EditorAudio_ControlPatchCurveRejectsBadSettings) {
    SystemAllocator allocator;
    const TangentCurve custom(allocator);
    Points points(allocator);
    REQUIRE(BuildControlPatchCurve(audio::ControlCurveKind::Exp, 2.5f, custom, points));
    for (const float scalar : {0.05f, 10.5f, platform::PlatformMath::QuietNaN<float>()}) {
        CHECK(
            BuildControlPatchCurve(audio::ControlCurveKind::Exp, scalar, custom, points).Error() ==
            ErrorCode::InvalidArgument);
        CHECK(points.IsEmpty());
    }

    CHECK(BuildControlPatchCurve(static_cast<audio::ControlCurveKind>(9), 2.5f, custom, points)
              .Error() == ErrorCode::InvalidArgument);
}

TEST(EditorAudio_ControlParameterValueText) {
    SystemAllocator allocator;
    const auto text = [&](const audio::ControlParameterValues* parameter, double value) noexcept {
        String out(allocator);
        CHECK(editor::AppendControlValue(parameter, value, out));
        return out;
    };
    CHECK(text(nullptr, 0.25).View() == "0.250");
    const auto low = audio::DefaultControlParameter(audio::ControlParameterKind::LowPass);
    CHECK(text(&low, 0.0).View() == "20.0 Hz (0)");
    const auto volume = audio::DefaultControlParameter(audio::ControlParameterKind::Volume);
    CHECK(text(&volume, 1.0).View() == "0 dB (1.00)");
    const auto bipolar = audio::DefaultControlParameter(audio::ControlParameterKind::Bipolar);
    CHECK(text(&bipolar, 1.0).View() == "1.00 (1.00)");
    String out(allocator);
    CHECK(editor::AppendControlValue(nullptr, platform::PlatformMath::QuietNaN<double>(), out)
              .Error() == ErrorCode::InvalidArgument);
}

} // namespace control_patch_curve_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
