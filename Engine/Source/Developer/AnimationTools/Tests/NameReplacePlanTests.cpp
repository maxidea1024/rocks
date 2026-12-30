#include <AnimationTools/NameReplacePlan.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 이름 찾기와 바꾸기 계획의 시험이다(Docs/Design/MeshEditor 17.12절 MX9h1 4): 전체·부분·대소문자,
// 이어 바뀌는 이름, 겹침과 이어지는 거절, 이름이 될 수 없는 글, 할당 실패.
namespace name_replace_plan_tests_file {

using namespace rocks;

namespace {

struct PlanRig {
    PlanRig() noexcept : names(allocator), source(allocator), plan(allocator) {
        CHECK(names.Initialize());
    }

    bool Use(Span<const StringView> texts) noexcept {
        source.Clear();
        for (const StringView text : texts) {
            const auto name = names.TryIntern(text);
            if (!name || !source.TryPushBack(name.Value())) {
                return false;
            }
        }

        return true;
    }

    bool Make(StringView find, StringView replace, NameReplacePlan::Options options = {}) noexcept {
        options.match.find = find;
        options.replace = replace;
        return plan.Make(names, source.View(), options).IsOk();
    }

    // source의 새 이름을 쉼표로 이은 글이 expected인지다. 대소문자도 본다.
    bool Gives(StringView expected) noexcept {
        String text(allocator);
        for (const Name name : source) {
            const auto now = names.Acquire(plan.Resolve(name));
            if (!now || (!text.IsEmpty() && !text.TryAppend(",")) ||
                !text.TryAppend(now.Value().View())) {
                return false;
            }
        }

        return text.View() == expected;
    }

    bool Refuses(usize index, StringView name, NameRefusal reason) noexcept {
        if (index >= plan.Refusals().Size()) {
            return false;
        }

        const NameReplacePlan::Refused& refused = plan.Refusals()[index];
        const auto text = names.Acquire(refused.name);
        return text && text.Value().View() == name && refused.reason == reason;
    }

    SystemAllocator allocator;
    NamePool names;
    Array<Name> source;
    NameReplacePlan plan;
};

} // namespace

// 부분 일치는 이름 안의 것을 모두, 전체 일치는 같은 이름만 바꾼다. 처음에는 대소문자를 가리지
// 않는다.
TEST(NameReplacePlan_MatchesPartsAndWholeWords) {
    PlanRig rig;
    const StringView texts[] = {"smile", "SmileLeft", "Left_smile_Smile", "Blink"};
    REQUIRE(rig.Use(texts));
    REQUIRE(rig.Make("Smile", "Grin"));
    CHECK(rig.Gives("Grin,GrinLeft,Left_Grin_Grin,Blink"));
    CHECK(rig.plan.Changes().Size() == 3u && rig.plan.Refusals().IsEmpty());

    REQUIRE(rig.Make("Smile", "Grin", {.match = {.matchCase = true}}));
    CHECK(rig.Gives("smile,GrinLeft,Left_smile_Grin,Blink"));

    REQUIRE(rig.Make("Smile", "Grin", {.match = {.wholeWord = true}}));
    CHECK(rig.Gives("Grin,SmileLeft,Left_smile_Smile,Blink"));

    REQUIRE(rig.Make("Smile", "Grin", {.match = {.matchCase = true, .wholeWord = true}}));
    CHECK(rig.plan.Changes().IsEmpty() && rig.plan.Refusals().IsEmpty());

    // 찾는 글이 비면 아무것도 맞지 않는다.
    REQUIRE(rig.Make("", "Grin"));
    CHECK(rig.plan.Changes().IsEmpty());
}

// 바꾼 글 안은 다시 찾지 않고, 그대로인 이름은 바뀐 것에 넣지 않는다. 대소문자만 바꿀 수 있다.
TEST(NameReplacePlan_ReadsOnlyTheOriginalNames) {
    PlanRig rig;
    const StringView texts[] = {"aa", "b"};
    REQUIRE(rig.Use(texts));
    REQUIRE(rig.Make("a", "aa"));
    CHECK(rig.Gives("aaaa,b"));
    REQUIRE(rig.Make("b", "b"));
    CHECK(rig.plan.Changes().IsEmpty());
    REQUIRE(rig.Make("B", "B"));
    CHECK(rig.Gives("aa,B") && rig.plan.Changes().Size() == 1u && rig.plan.Refusals().IsEmpty());
}

// 자리가 함께 비면 이어 바뀐다. 차례가 달라도 결과가 같다.
TEST(NameReplacePlan_ChainsRenames) {
    PlanRig rig;
    for (const bool reversed : {false, true}) {
        const StringView forward[] = {"Smile", "SmileX", "SmileXX"};
        const StringView backward[] = {"SmileXX", "SmileX", "Smile"};
        REQUIRE(
            rig.Use(reversed ? Span<const StringView>(backward) : Span<const StringView>(forward)));
        REQUIRE(rig.Make("Smile", "SmileX"));
        CHECK(rig.Gives(reversed ? "SmileXXX,SmileXX,SmileX" : "SmileX,SmileXX,SmileXXX"));
        CHECK(rig.plan.Refusals().IsEmpty());
    }
}

// 다른 이름이 쓰면 거절하고, 둘이 한 이름이 되면 앞의 것이 남는다.
TEST(NameReplacePlan_RefusesUsedNames) {
    PlanRig rig;
    const StringView taken[] = {"Smile", "grin", "Blink"};
    REQUIRE(rig.Use(taken));
    REQUIRE(rig.Make("Smile", "Grin"));
    CHECK(rig.Gives("Smile,grin,Blink") && rig.plan.Changes().IsEmpty());
    CHECK(rig.plan.Refusals().Size() == 1u && rig.Refuses(0, "Smile", NameRefusal::Used));

    const StringView merging[] = {"xA", "Axx", "A"};
    REQUIRE(rig.Use(merging));
    REQUIRE(rig.Make("x", ""));
    CHECK(rig.Gives("xA,Axx,A") && rig.plan.Refusals().Size() == 2u);

    const StringView pair[] = {"xA", "Axx"};
    REQUIRE(rig.Use(pair));
    REQUIRE(rig.Make("x", ""));
    CHECK(rig.Gives("A,Axx") && rig.Refuses(0, "Axx", NameRefusal::Used));
}

// 바꾸지 않는 이름으로도 바꾸지 않는다. 처음부터 겹쳐 있던 이름은 비켜 갈 수 있다.
TEST(NameReplacePlan_RefusesReservedNames) {
    PlanRig rig;
    const StringView texts[] = {"Smile", "Blink"};
    REQUIRE(rig.Use(texts));
    const auto tint = rig.names.TryIntern("tint");
    const auto smile = rig.names.TryIntern("smile");
    REQUIRE(tint && smile);
    const Name reserved[] = {tint.Value(), tint.Value(), smile.Value()};
    REQUIRE(rig.Make("Smile", "Tint", {.reserved = reserved}));
    CHECK(rig.Gives("Smile,Blink") && rig.plan.Refusals().Size() == 1u &&
          rig.Refuses(0, "Smile", NameRefusal::Used));
    REQUIRE(rig.Make("Smile", "Grin", {.reserved = reserved}));
    CHECK(rig.Gives("Grin,Blink") && rig.plan.Refusals().IsEmpty());
}

// 거절한 이름이 제자리에 남으면 그 자리로 오려던 것도 거절한다.
TEST(NameReplacePlan_RefusalsCascade) {
    PlanRig rig;
    const StringView texts[] = {"S", "SS", "SSSS"};
    REQUIRE(rig.Use(texts));
    NameReplacePlan::Options options;
    options.accepts = Delegate<bool(StringView)>::CreateLambda(
        [](StringView text) noexcept { return text.ByteCount() <= 4; });
    REQUIRE(rig.Make("S", "SS", Move(options)));
    CHECK(rig.Gives("S,SS,SSSS") && rig.plan.Changes().IsEmpty());
    REQUIRE(rig.plan.Refusals().Size() == 3u);
    CHECK(rig.Refuses(0, "SSSS", NameRefusal::Invalid) && rig.Refuses(1, "S", NameRefusal::Used) &&
          rig.Refuses(2, "SS", NameRefusal::Used));
}

// 대소문자만 다른 앞 이름이 있어도 결과가 차례에 달리지 않는다.
TEST(NameReplacePlan_RefusesUsedNamesInAnyOrder) {
    PlanRig rig;
    for (const bool lowerFirst : {true, false}) {
        const StringView lower = lowerFirst ? "smile" : "Smile";
        const StringView upper = lowerFirst ? "Smile" : "smile";
        const StringView texts[] = {lower, upper, "Grin"};
        REQUIRE(rig.Use(texts));
        REQUIRE(rig.Make("Smile", "Grin", {.match = {.matchCase = true, .wholeWord = true}}));
        CHECK(rig.plan.Changes().IsEmpty() && rig.Refuses(0, "Smile", NameRefusal::Used));
    }
}

// 겹쳐도 되는 이름은 모두 바꾼다. 같은 이름이 여러 번 나와도 한 번만 정한다.
TEST(NameReplacePlan_AllowsUsedNames) {
    PlanRig rig;
    const StringView texts[] = {"StepL", "Step", "StepL", "stepl"};
    REQUIRE(rig.Use(texts));
    REQUIRE(rig.Make("StepL", "Step", {.match = {.matchCase = true}, .allowsUsed = true}));
    CHECK(rig.Gives("Step,Step,Step,stepl"));
    CHECK(rig.plan.Changes().Size() == 1u && rig.plan.Refusals().IsEmpty());

    // 겹침을 허용하지 않아도 같은 이름이 여러 번 나온 것은 겹침이 아니다.
    const StringView twice[] = {"Jump", "Jump"};
    REQUIRE(rig.Use(twice));
    REQUIRE(rig.Make("Jump", "Hop"));
    CHECK(rig.Gives("Hop,Hop"));
}

// 이름이 될 수 없는 글은 거절한다.
TEST(NameReplacePlan_RefusesInvalidNames) {
    PlanRig rig;
    const StringView texts[] = {"Smile", "SmileLeft"};
    REQUIRE(rig.Use(texts));
    REQUIRE(rig.Make("Smile", ""));
    CHECK(rig.Gives("Smile,Left") && rig.plan.Refusals().Size() == 1u &&
          rig.Refuses(0, "Smile", NameRefusal::Invalid));
    REQUIRE(rig.Make("Smile", "None", {.match = {.wholeWord = true}}));
    CHECK(rig.Gives("Smile,SmileLeft") && rig.Refuses(0, "Smile", NameRefusal::Invalid));
}

// 맞는 이름을 한 번씩 모은다. 대소문자만 다른 것은 따로 모은다.
TEST(NameReplacePlan_CollectsMatches) {
    PlanRig rig;
    const StringView texts[] = {"Step", "step", "Jump", "Step", "StepL"};
    REQUIRE(rig.Use(texts));
    Array<Name> found(rig.allocator);
    REQUIRE(CollectMatchingNames(rig.names, rig.source.View(), {.find = "step"}, found));
    CHECK(found.Size() == 3u);
    found.Clear();
    REQUIRE(CollectMatchingNames(rig.names, rig.source.View(),
                                 {.find = "step", .matchCase = true, .wholeWord = true}, found));
    CHECK(found.Size() == 1u);
}

// 할당에 실패하면 그 오류를 내고 계획은 비어 있다.
TEST(NameReplacePlan_ReportsOutOfMemory) {
    PlanRig rig;
    const StringView texts[] = {"Smile", "SmileX", "Blink"};
    REQUIRE(rig.Use(texts));
    // 새 이름을 미리 넣어 이름 pool의 할당이 끼지 않게 한다.
    REQUIRE(rig.Make("Smile", "SmileX"));
    bool done = false;
    for (usize attempt = 1; !done && attempt < 64; ++attempt) {
        test::NFailAllocator failing(rig.allocator);
        failing.FailOnAttempt(attempt);
        NameReplacePlan plan(failing);
        const auto made = plan.Make(rig.names, rig.source.View(),
                                    {.match = {.find = "Smile"}, .replace = "SmileX"});
        done = made.IsOk();
        CHECK(done || (made.Error() == ErrorCode::OutOfMemory && plan.Changes().IsEmpty() &&
                       plan.Refusals().IsEmpty()));
        CHECK(!done || plan.Changes().Size() == 2u);
    }

    CHECK(done);
}

} // namespace name_replace_plan_tests_file
