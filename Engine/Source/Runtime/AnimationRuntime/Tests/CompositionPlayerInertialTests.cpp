#include "CompositionPlayerTestSupport.h"

#include <Animation/Composition/CompositionBlendMode.h>
#include <AnimationRuntime/Composition/AnimationCompositionInertialRequest.h>
#include <AnimationRuntime/Composition/AnimationCompositionPlayer.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// 재생기가 관성 블렌드를 요청하는 규칙의 시험이다(Docs/Design/AnimationComposition 7.4절). 자세
// 차이를 줄이는 계산은 PoseInertializerTests.cpp에 있다.
namespace rocks::test {
namespace composition_player_inertial_tests_file {

using namespace composition_player_fixture;

struct ExpectedRequest {
    StringView group;
    float duration = 0.0f;
    StringView profile;
};

struct InertialRequestFixture : PlayerFixture {
    // 관성 블렌드를 쓰는 방향의 블렌드 시간은 in, out이다. 음수면 0.25초 Linear 그대로다.
    MutableData MakeInertial(StringView group, float in, float out) noexcept {
        MutableData data = Make(group);
        if (data && in >= 0.0f) {
            data->blendIn.mode = CompositionBlendMode::Inertial;
            data->blendIn.time = in;
            data->blendIn.boneProfile = N("In");
        }

        if (data && out >= 0.0f) {
            data->blendOut.mode = CompositionBlendMode::Inertial;
            data->blendOut.time = out;
            data->blendOut.boneProfile = N("Out");
        }

        return data;
    }

    // 지금까지의 요청이 expected와 같은지 보고 비운다.
    bool Takes(std::initializer_list<ExpectedRequest> expected) noexcept {
        const Span<const AnimationCompositionInertialRequest> requests = player.InertialRequests();
        bool same = requests.Size() == expected.size();
        usize index = 0;
        for (const ExpectedRequest& entry : expected) {
            same = same && requests[index].slotGroup == N(entry.group) &&
                   requests[index].duration == entry.duration &&
                   requests[index].boneProfile ==
                       (entry.profile.IsEmpty() ? Name{} : N(entry.profile));
            ++index;
        }

        player.ClearInertialRequests();
        return same && player.InertialRequests().IsEmpty();
    }

    bool HasEnded(AnimationCompositionHandle handle) const noexcept {
        return !player.Find(handle);
    }
};

constexpr float NoInertial = -1.0f;

Optional<AnimationCompositionPlayBlend> InertialBlend(float time) noexcept {
    AnimationCompositionPlayBlend blend;
    blend.time = time;
    blend.mode = CompositionBlendMode::Inertial;
    return blend;
}

// 시작: 가중이 바로 1이고 블렌드 시간을 요청한다. 재생 설정의 블렌드가 에셋보다 우선한다.
TEST(CompositionPlayerInertial_BlendIn) {
    InertialRequestFixture fixture;
    const MutableData data = fixture.MakeInertial("Body", 0.5f, NoInertial);
    const AnimationCompositionHandle handle = fixture.Play(data);
    REQUIRE(!handle.IsNull());
    CHECK(fixture.HasWeight(handle, 1.0f) && fixture.player.Find(handle)->blendTime == 0.0f);
    CHECK(fixture.IsIn(handle, BlendPhase::In));
    // 비우지 않으면 프레임이 지나도 남는다.
    REQUIRE(fixture.Frame(0.125));
    CHECK(fixture.NoticesAre({{handle.id, Kind::BlendedIn}}));
    CHECK(fixture.Takes({{"Body", 0.5f, "In"}}));

    AnimationCompositionPlaySettings settings;
    settings.blendIn = InertialBlend(0.125f);
    REQUIRE(!fixture.Play(data, settings).IsNull());
    CHECK(fixture.Takes({{"Body", 0.125f, {}}}));
    settings.blendIn = LinearBlend(0.25f);
    const AnimationCompositionHandle standard = fixture.Play(data, settings);
    CHECK(fixture.Takes({}) && fixture.HasWeight(standard, 0.0f));
}

// 정지: 가중이 바로 0이고 그 프레임에 끝난다. 이미 내려가는 재생은 mode를 보지 않고 시간만 줄인다.
TEST(CompositionPlayerInertial_Stop) {
    InertialRequestFixture fixture;
    const MutableData data = fixture.MakeInertial("Body", NoInertial, 0.5f);
    const AnimationCompositionHandle asset = fixture.Play(data);
    REQUIRE(fixture.Frame(0.5) && fixture.player.Stop(asset));
    CHECK(fixture.HasWeight(asset, 0.0f) && fixture.IsIn(asset, BlendPhase::Stopped));
    CHECK(fixture.Takes({{"Body", 0.5f, "Out"}}));
    fixture.Forget();
    REQUIRE(fixture.Frame(0.125));
    CHECK(fixture.HasEnded(asset) && fixture.player.IsIdle());
    CHECK(fixture.NoticesAre(
        {{asset.id, Kind::BlendingOut, {}, true}, {asset.id, Kind::Ended, {}, true}}));
    CHECK(fixture.Takes({}));

    const AnimationCompositionHandle slow = fixture.Play(data);
    REQUIRE(fixture.Frame(0.5) && fixture.player.Stop(slow, LinearBlend(1.0f)) &&
            fixture.Frame(0.5) && fixture.player.Stop(slow, InertialBlend(0.25f)));
    CHECK(fixture.Takes({}) && fixture.HasWeight(slow, 0.5f));
    CHECK(fixture.player.Find(slow)->blendTime == 0.25f);
    REQUIRE(fixture.Frame(0.125));
    CHECK(fixture.HasWeight(slow, 0.25f));
    // 관성 블렌드로 정지한 재생을 다시 정지해도 요청은 하나다.
    const AnimationCompositionHandle twice = fixture.Play(data);
    REQUIRE(fixture.player.Stop(twice) && fixture.player.Stop(twice, InertialBlend(0.125f)));
    CHECK(fixture.Takes({{"Body", 0.5f, "Out"}}));
}

// 스스로 블렌드 아웃할 때는 블렌드 아웃을 시작하는 시각에 끝난다. 그 뒤의 이벤트는 나지 않는다.
TEST(CompositionPlayerInertial_AutoBlendOut) {
    struct Case {
        float blendOut;
        float triggerTime;
        // 끝나는 시각과 요청하는 시간이다.
        double end;
        float requested;
    };

    // 섹션 B는 1초에 시작하고 2초에 끝난다(5.3절의 표).
    constexpr Case Cases[] = {
        {0.25f, -1.0f, 1.75, 0.25f}, {1.5f, -1.0f, 1.0, 1.0f}, {0.25f, 0.5f, 1.5, 0.25f}};
    for (const Case& entry : Cases) {
        InertialRequestFixture fixture;
        const MutableData data = fixture.MakeInertial("Body", NoInertial, entry.blendOut);
        REQUIRE(data);
        data->blendOutTriggerTime = entry.triggerTime;
        const float end = static_cast<float>(entry.end);
        for (const bool immediate : {false, true}) {
            REQUIRE(fixture.AddEvent(*data, 0.5f, 0.0f, immediate) &&
                    fixture.AddEvent(*data, end + 0.0625f, 0.0f, immediate));
        }

        const AnimationCompositionHandle handle = fixture.Play(data);
        REQUIRE(fixture.Frame(entry.end - 0.125));
        CHECK(fixture.HasWeight(handle, 1.0f) && fixture.Takes({}));
        fixture.Forget();
        REQUIRE(fixture.Frame(0.25));
        CHECK(fixture.HasEnded(handle) && fixture.Takes({{"Body", entry.requested, "Out"}}));
        CHECK(fixture.events.IsEmpty());
        REQUIRE(fixture.notices.Size() >= 2);
        const SeenNotice& last = fixture.notices[fixture.notices.Size() - 1];
        CHECK(last.kind == Kind::Ended && !last.interrupted);
    }
}

// 끊긴 재생은 새 재생의 블렌드로 바로 끝난다. 그룹이 다르면 그룹마다 요청한다.
TEST(CompositionPlayerInertial_Replaced) {
    InertialRequestFixture fixture;
    const MutableData body = fixture.MakeInertial("Body", 0.5f, NoInertial);
    const MutableData face = fixture.MakeInertial("Face", NoInertial, NoInertial);
    REQUIRE(body && face);
    for (const MutableData& data : {body, face}) {
        // 움직임은 첫 트랙에서 읽는다.
        REQUIRE(data->tracks.TryPushBack(AnimationCompositionTrack(fixture.allocator)));
        data->hasRootMotion = true;
    }

    AnimationCompositionPlaySettings standard;
    standard.blendIn = LinearBlend(0.25f);
    const AnimationCompositionHandle first = fixture.Play(face);
    REQUIRE(fixture.Frame(0.5));
    const AnimationCompositionHandle second = fixture.Play(body);
    CHECK(fixture.HasWeight(first, 0.0f) && fixture.HasWeight(second, 1.0f));
    CHECK(fixture.Takes({{"Face", 0.5f, "In"}, {"Body", 0.5f, "In"}}));
    REQUIRE(fixture.Frame(0.125));
    CHECK(fixture.HasEnded(first));

    // 보통의 블렌드로 끊으면 요청하지 않는다.
    const AnimationCompositionHandle third = fixture.Play(body, standard);
    CHECK(fixture.Takes({}) && fixture.HasWeight(second, 1.0f) && fixture.HasWeight(third, 0.0f));
}

// 한 그룹에 여러 번 요청하면 마지막 것만 남는다.
TEST(CompositionPlayerInertial_LastRequestOfGroup) {
    InertialRequestFixture fixture;
    const AnimationCompositionHandle body = fixture.Play(fixture.MakeInertial("Body", 0.5f, 0.25f));
    REQUIRE(!body.IsNull() &&
            !fixture.Play(fixture.MakeInertial("Face", 0.125f, NoInertial)).IsNull() &&
            fixture.player.Stop(body));
    CHECK(fixture.Takes({{"Body", 0.25f, "Out"}, {"Face", 0.125f, "In"}}));
}

// 이어받은 재생은 mode를 보지 않고 받은 시간대로 섞는다. 관성 블렌드로 시작한 재생의 상태는 걸리는
// 시간이 0이라 그대로 이어받는다.
TEST(CompositionPlayerInertial_Resume) {
    InertialRequestFixture fixture;
    const MutableData data = fixture.MakeInertial("Body", 0.5f, 0.5f);
    const AnimationCompositionHandle original = fixture.Play(data);
    REQUIRE(fixture.Frame(0.125) && fixture.Takes({{"Body", 0.5f, "In"}}));
    const auto status = fixture.player.Find(original);
    REQUIRE(status);
    AnimationCompositionPlayResume resume;
    resume.phase = status->phase;
    resume.blend = *InertialBlend(status->blendTime);
    resume.blendFrom = status->blendFrom;
    resume.blendElapsed = status->blendElapsed;
    AnimationCompositionPlaySettings settings;
    settings.startPosition = status->position;
    settings.resume = resume;
    CHECK(fixture.HasWeight(fixture.Play(data, settings), 1.0f) && fixture.Takes({}));

    resume.phase = BlendPhase::Stopped;
    resume.blend.time = 0.5f;
    resume.blend.easing = BlendEasing::Linear;
    resume.blendFrom = 1.0f;
    resume.blendElapsed = 0.125;
    settings.resume = resume;
    CHECK(fixture.HasWeight(fixture.Play(data, settings), 0.75f) && fixture.Takes({}));
}

// 스스로 블렌드 아웃하다가 섹션을 옮기면 블렌드 인의 mode로 되돌아온다.
TEST(CompositionPlayerInertial_Reactivated) {
    InertialRequestFixture fixture;
    const AnimationCompositionHandle handle =
        fixture.Play(fixture.MakeInertial("Body", 0.5f, NoInertial));
    REQUIRE(fixture.Frame(1.8125) && fixture.Takes({{"Body", 0.5f, "In"}}));
    CHECK(fixture.IsIn(handle, BlendPhase::AutoOut) && fixture.HasWeight(handle, 0.75f));
    REQUIRE(fixture.player.JumpToSection(handle, fixture.N("A")));
    CHECK(fixture.IsIn(handle, BlendPhase::In) && fixture.HasWeight(handle, 1.0f));
    CHECK(fixture.Takes({{"Body", 0.5f, "In"}}));
}

// 재생을 시작하지 못하면 요청도 남지 않는다. 끊긴 재생의 요청 자리도 미리 잡는다.
TEST(CompositionPlayerInertial_PlayAllocationFailure) {
    constexpr uint32 MaxAttempts = 100;
    constexpr StringView Groups[] = {"A1", "B1", "C1", "D1", "E1"};
    InertialRequestFixture fixture;
    const MutableData data = fixture.MakeInertial("Body", 0.5f, 0.25f);
    REQUIRE(data);
    data->hasRootMotion = true;
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= MaxAttempts; ++attempt) {
        NFailAllocator failing(fixture.allocator);
        AnimationCompositionPlayer player(failing);
        failing.FailOnAttempt(attempt);
        const AnimationCompositionHandle first = fixture.Play(data, {}, &player);
        failing.DisableFailure();
        if (!first.IsNull()) {
            CHECK(player.InertialRequests().Size() == 1);
            break;
        }

        ++failures;
        CHECK(player.InertialRequests().IsEmpty() && player.IsIdle());
    }

    CHECK(failures > 0 && failures < MaxAttempts);

    // 비우지 않은 요청이 있어도 그룹마다 자리가 있다.
    for (const StringView group : Groups) {
        const MutableData other = fixture.MakeInertial(group, 0.5f, 0.25f);
        REQUIRE(other);
        other->hasRootMotion = true;
        REQUIRE(!fixture.Play(other).IsNull());
    }

    REQUIRE(fixture.player.StopAll());
    CHECK(fixture.player.InertialRequests().Size() == 5);
}

} // namespace composition_player_inertial_tests_file
} // namespace rocks::test
