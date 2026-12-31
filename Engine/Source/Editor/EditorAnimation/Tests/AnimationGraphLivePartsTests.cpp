#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Graph/Live/AnimationGraphLiveBlend.h"
#include "../Private/Graph/Live/AnimationGraphLiveBlends.h"
#include "../Private/Graph/Live/AnimationGraphLiveValueText.h"
#include "AnimationEditsTestSupport.h"

#include <AnimationGraph/AnimationValueSlot.h>
#include <AnimationGraph/AnimationValueType.h>
#include <AnimationRuntime/Blend/AnimationBlendData.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <TestSupport/Test.h>

// 실행 상태를 보이는 작은 부품의 시험이다(Docs/Design/AnimationGraph 26.4절): 값의 글, 도는
// 블렌드의 사본.
namespace animation_graph_live_parts_tests_file {

using namespace rocks;
using namespace rocks::editor;
using Slot = AnimationValueSlot;
using ValueType = AnimationValueType;

namespace {

struct ValueTextBench {
    ValueTextBench() noexcept : names(allocator) {
        ready = names.Initialize().IsOk();
    }

    bool Shows(ValueType type, Slot value, StringView expected) noexcept {
        return animation_edits_test_support::ShowsAs(
            MakeAnimationGraphLiveValueText(type, value, names, allocator), expected);
    }

    SystemAllocator allocator;
    NamePool names;
    bool ready = false;
};

struct BlendsBench {
    using Data = SharedPtr<const AnimationBlendData>;

    // 표본 하나가 x에 있는 블렌드다.
    Data Make(float x) noexcept {
        auto made = SharedPtr<AnimationBlendData>::TryMake(allocator, allocator);
        AnimationBlendSample sample;
        sample.position.x = x;
        const bool filled = made && made.Value()->axes.TryPushBack(AnimationBlendAxis{}) &&
                            made.Value()->samples.TryPushBack(sample);
        CHECK(filled);
        return filled ? Data(made.Value()) : Data();
    }

    // 달라졌으면 1, 그대로면 0, 읽지 못했으면 -1이다.
    int32 Read() noexcept {
        const auto read = blends.Read(shown.View());
        return !read ? -1 : read.Value() ? 1 : 0;
    }

    SystemAllocator allocator;
    Array<Data> shown{allocator};
    AnimationGraphLiveBlends blends{allocator};
};

} // namespace

TEST(EditorAnimation_LiveValueText) {
    ValueTextBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.Shows(ValueType::Bool, Slot::FromBool(true), "true") &&
          bench.Shows(ValueType::Bool, Slot{}, "false"));
    CHECK(bench.Shows(ValueType::Int, Slot::FromInt(-12), "-12"));
    // 소수는 셋까지이고 끝의 0은 없다.
    CHECK(bench.Shows(ValueType::Float, Slot::FromFloat(0.5f), "0.5") &&
          bench.Shows(ValueType::Float, Slot::FromFloat(1.23456f), "1.235") &&
          bench.Shows(ValueType::Float, Slot::FromFloat(3.0f), "3"));
    CHECK(bench.Shows(ValueType::Float, Slot::FromFloat(-0.0001f), "0"));
    CHECK(bench.Shows(ValueType::Vec2, Slot::FromFloat(1.0f, -2.5f), "1, -2.5") &&
          bench.Shows(ValueType::Vec3, Slot::FromFloat(1.0f, 0.0f, 3.25f), "1, 0, 3.25"));

    // 이름은 처음 만든 표시로 보인다.
    const auto name = bench.names.TryIntern("Walk_3");
    REQUIRE(name);
    CHECK(bench.Shows(ValueType::Name, Slot::FromName(name.Value()), "Walk_3") &&
          bench.Shows(ValueType::Name, Slot{}, "None"));
}

// 바뀐 블렌드만 다시 복사한다.
TEST(EditorAnimation_LiveBlendsCopyChanges) {
    BlendsBench bench;
    REQUIRE(bench.Read() == 0 && !bench.blends.Find(0));
    REQUIRE(bench.shown.TryPushBack(bench.Make(1.0f)) && bench.shown.TryPushBack(bench.Make(2.0f)));
    REQUIRE(bench.Read() == 1);
    const SharedPtr<AnimationGraphLiveBlend> first = bench.blends.Find(0);
    const SharedPtr<AnimationGraphLiveBlend> second = bench.blends.Find(1);
    REQUIRE(first && second && !bench.blends.Find(2));
    REQUIRE(second->Samples().Size() == 1 && second->Axes().Size() == 1);
    CHECK(second->Samples()[0].position.x == 2.0f);

    CHECK(bench.Read() == 0 && bench.blends.Find(0) == first && bench.blends.Find(1) == second);
    bench.shown[1] = bench.Make(3.0f);
    CHECK(bench.Read() == 1 && bench.blends.Find(0) == first);
    REQUIRE(bench.blends.Find(1) && !(bench.blends.Find(1) == second));
    CHECK(bench.blends.Find(1)->Samples()[0].position.x == 3.0f);
    // 앞에 준 사본은 그대로 쓸 수 있다.
    CHECK(second->Samples()[0].position.x == 2.0f);

    // 자료가 사라진 자리와 줄어든 목록이다.
    bench.shown[0] = {};
    CHECK(bench.Read() == 1 && !bench.blends.Find(0) && bench.blends.Find(1));
    CHECK(bench.Read() == 0);
    bench.shown.Clear();
    CHECK(bench.Read() == 1 && !bench.blends.Find(1));
}

} // namespace animation_graph_live_parts_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
