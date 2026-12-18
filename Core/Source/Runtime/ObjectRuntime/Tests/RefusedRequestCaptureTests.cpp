#include <Object/RefusedRequestCapture.h>
#include <TestSupport/Test.h>

// 거부 알림 창 시험이다(Docs/Design/ScriptRuntime/42-LS3.ko.md 34.3절 ls3-D2): 창은 스레드별이고
// 겹쳐 열 수 있다. 안쪽 창이 닫히면 바깥 창이 다시 현재다. 첫 거부의 대상·code만 남고 뒤의 거부는
// 수만 센다.
using namespace rocks;
namespace refused_request_capture_tests_file {

namespace {

constexpr ObjectHandle FirstTarget{1, 1, 1};
constexpr ObjectHandle SecondTarget{1, 2, 1};
constexpr StringView FirstCode = "FirstRefusal";
constexpr StringView SecondCode = "SecondRefusal";

} // namespace

TEST(RefusedRequestCapture_KeepsFirstAndCounts) {
    CHECK(RefusedRequestCapture::Current() == nullptr);
    RefusedRequestCapture capture;
    CHECK(RefusedRequestCapture::Current() == &capture);
    CHECK(!capture.Refused());
    CHECK(capture.Target().IsNull());
    CHECK(capture.Code().IsEmpty());
    capture.Note(FirstTarget, FirstCode);
    capture.Note(SecondTarget, SecondCode);
    CHECK(capture.Refused());
    CHECK(capture.Target() == FirstTarget);
    CHECK(capture.Code() == FirstCode);
    CHECK(capture.Count() == 2);
}

TEST(RefusedRequestCapture_NestsAndRestores) {
    RefusedRequestCapture outer;
    {
        RefusedRequestCapture inner;
        CHECK(RefusedRequestCapture::Current() == &inner);
        RefusedRequestCapture::Current()->Note(SecondTarget, SecondCode);
        CHECK(inner.Count() == 1);
    }

    CHECK(RefusedRequestCapture::Current() == &outer);
    CHECK(!outer.Refused());
    RefusedRequestCapture::Current()->Note(FirstTarget, FirstCode);
    CHECK(outer.Target() == FirstTarget);
}

TEST(RefusedRequestCapture_ClosedLeavesNone) {
    {
        RefusedRequestCapture capture;
    }

    CHECK(RefusedRequestCapture::Current() == nullptr);
}

} // namespace refused_request_capture_tests_file
