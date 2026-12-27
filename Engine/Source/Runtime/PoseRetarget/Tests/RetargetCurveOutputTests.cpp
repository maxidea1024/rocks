#include "RetargetTestScene.h"

#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <PoseRetarget/RetargetCurveOutput.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 대상에 넘길 커브를 고른다(Docs/Design/PoseRetarget 4.4절).
namespace rocks::retarget_curve_output_tests_file {

namespace {

using namespace rocks::retarget_test;

struct CurveScene : RetargetScene {
    CurveScene() noexcept : output(allocator), out(allocator) {
        const RetargetCurve all[] = {{Intern("smile"), 1.0f},
                                     {Intern("blink"), 2.0f},
                                     {Intern("jaw"), 3.0f},
                                     {Intern("broken"), platform::PlatformMath::QuietNaN<float>()}};
        for (usize index = 0; index < 4; ++index) {
            source[index] = all[index];
        }
    }

    void AddMap(StringView from, StringView to) noexcept {
        const auto nameOf = [&](StringView text) noexcept {
            return text.IsEmpty() ? Name{} : Intern(text);
        };
        ready = ready && output.maps.TryPushBack({nameOf(from), nameOf(to)}).IsOk();
    }

    // 넘긴 값이다. 없으면 −1이다. 두 번 넘기면 실패한다.
    float ValueOf(StringView name) noexcept {
        float value = -1.0f;
        for (const RetargetCurve& curve : out) {
            if (curve.name == Intern(name)) {
                CHECK(value == -1.0f);
                value = curve.value;
            }
        }

        return value;
    }

    RetargetCurveOutput output;
    RetargetCurve source[4];
    Array<RetargetCurve> out;
};

} // namespace

TEST(RetargetCurveOutput_PassesNothingByDefault) {
    CurveScene scene;
    REQUIRE(scene.out.TryPushBack({scene.Intern("old"), 9.0f}));
    REQUIRE(MapRetargetCurves(scene.output, scene.source, scene.out));
    CHECK(scene.out.IsEmpty());
}

TEST(RetargetCurveOutput_MapsAndCopies) {
    for (const bool copies : {false, true}) {
        CurveScene scene;
        scene.output.copiesSource = copies;
        scene.AddMap("smile", "mouth_up");
        // 한 커브를 여러 이름으로 넘기고, 원본의 다른 커브의 이름을 써도 된다.
        scene.AddMap("smile", "jaw");
        // 앞에서 적은 이름이다.
        scene.AddMap("blink", "mouth_up");
        // 원본에 없거나 유한하지 않거나 이름이 비었다. 같은 이름의 원본은 그대로 넘어간다.
        scene.AddMap("wink", "blink");
        scene.AddMap("broken", "brow");
        scene.AddMap("smile", "");
        scene.AddMap("", "cheek");
        scene.AddMap("blink", "cheek");
        REQUIRE(scene.ready);
        REQUIRE(MapRetargetCurves(scene.output, scene.source, scene.out));
        CHECK(scene.ValueOf("mouth_up") == 1.0f);
        CHECK(scene.ValueOf("jaw") == 1.0f);
        CHECK(scene.ValueOf("cheek") == 2.0f);
        CHECK(scene.ValueOf("brow") == -1.0f);
        CHECK(scene.ValueOf("broken") == -1.0f);
        CHECK(scene.ValueOf("smile") == (copies ? 1.0f : -1.0f));
        CHECK(scene.ValueOf("blink") == (copies ? 2.0f : -1.0f));
        CHECK(scene.out.Size() == (copies ? 5u : 3u));
    }
}

// 앞의 줄의 커브가 이번 프레임에 없어도 뒤의 줄로 바뀌지 않는다. 값이 튀지 않게 한다.
TEST(RetargetCurveOutput_DoesNotFallBackToALaterMap) {
    CurveScene scene;
    scene.AddMap("wink", "mouth_up");
    scene.AddMap("smile", "mouth_up");
    REQUIRE(MapRetargetCurves(scene.output, scene.source, scene.out));
    CHECK(scene.out.IsEmpty());
}

// 원본에 같은 이름이 둘이면 앞의 것이다. 앞의 것을 쓸 수 없어도 뒤의 것으로 바꾸지 않는다.
TEST(RetargetCurveOutput_TakesTheFirstOfARepeatedName) {
    CurveScene scene;
    scene.output.copiesSource = true;
    scene.AddMap("smile", "mouth_up");
    scene.AddMap("broken", "brow");
    scene.source[1] = {scene.Intern("smile"), 7.0f};
    scene.source[2] = scene.source[3];
    scene.source[3] = {scene.Intern("broken"), 5.0f};
    REQUIRE(MapRetargetCurves(scene.output, scene.source, scene.out));
    CHECK(scene.ValueOf("mouth_up") == 1.0f);
    CHECK(scene.ValueOf("smile") == 1.0f);
    CHECK(scene.out.Size() == 2);
}

TEST(RetargetCurveOutput_ReusesTheMemory) {
    CurveScene scene;
    scene.output.copiesSource = true;
    scene.AddMap("smile", "mouth_up");
    test::NFailAllocator counted(scene.allocator);
    Array<RetargetCurve> out(counted);
    REQUIRE(MapRetargetCurves(scene.output, scene.source, out));
    CHECK(out.Size() == 4);
    counted.FailFromAttempt(1);
    CHECK(MapRetargetCurves(scene.output, scene.source, out).IsOk());
    CHECK(out.Size() == 4);
    for (const bool copies : {false, true}) {
        scene.output.copiesSource = copies;
        if (copies) {
            scene.output.maps.Clear();
        }

        Array<RetargetCurve> empty(counted);
        CHECK(MapRetargetCurves(scene.output, scene.source, empty).Error() ==
              ErrorCode::OutOfMemory);
    }
}

} // namespace rocks::retarget_curve_output_tests_file
