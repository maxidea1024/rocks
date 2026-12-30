#include "TextureStreamerTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Function.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <TestSupport/NFailAllocator.h>

using namespace rocks;
using namespace rocks::texture_streamer_test;

// TextureStreamer를 무작위 변경, worker, 메모리 부족으로 돌린다(Docs/Design/TextureStreaming
// 5.7.8절).
namespace {

constexpr uint32 TextureCount = 12;
constexpr uint32 UserCount = 40;
// 관찰 지점은 앞의 두 World에만 있다. 셋째 World의 사용자는 크기를 끝내 모른다.
constexpr uint32 WorldCount = 3;
constexpr uint32 ViewedWorlds = 2;

// 무작위 장면이다. 같은 씨앗이면 같은 변경을 같은 Tick에 한다.
class RandomScene {
public:
    RandomScene(StreamerRig& rig, uint64 seed) noexcept : rig_(rig), random_(seed) {
        for (uint32 index = 0; index < TextureCount; ++index) {
            StreamedTextureDesc& desc = descs_[index];
            desc = rig.Describe(AssetOf(index + 1), 7 + random_.NextUInt32Below(4), 3);
            desc.group.smallerBias = random_.NextUInt32Below(4) == 0 ? 1 : 0;
            desc.group.qualitySizes[0] = random_.NextUInt32Below(4) == 0 ? 32 : 0;
            desc.plan.optionalMips = random_.NextUInt32Below(4) == 0 ? 1 : 0;
            desc.plan.optionalMipsAvailable = random_.NextBool();
            desc.plan.terrain = random_.NextUInt32Below(8) == 0;
            desc.plan.hierarchicalLod = random_.NextUInt32Below(8) == 0;
            desc.plan.highPriority = random_.NextUInt32Below(8) == 0;
            desc.plan.forceResident = random_.NextUInt32Below(12) == 0;
        }

        for (uint32 world = 0; world < ViewedWorlds; ++world) {
            views_[world] = streaming::residency_test::ViewAt(world * 200.0);
            views_[world].world = world;
        }

        rig.input.viewpoints = views_;
    }

    void Tick(uint32 count = 1) noexcept {
        for (uint32 index = 0; index < count; ++index) {
            rig_.Tick();
            DrawPictures();
        }
    }

    // 더 바뀔 것이 없을 때까지 돈다.
    void Settle() noexcept {
        for (uint32 index = 0; index < 400; ++index) {
            Tick();
            if (rig_.streamer.IsSettled()) {
                return;
            }
        }

        CHECK(false);
    }

    // 정해진 크기로 그려 둔 그림에 흐린 채로 남은 곳이 없다. 지금 mip이 전에 다시 그린 때보다
    // 적으면 그대로 둔 것이 맞다.
    void CheckPictures() noexcept {
        for (uint32 user = 0; user < UserCount; ++user) {
            for (uint32 use = 0; use < useCounts_[user]; ++use) {
                const uint32 current = UsefulMips(user, use, ResidentOf(user, use));
                const uint32 drawn = UsefulMips(user, use, pictures_[user][use].drawnMips);
                const uint32 worst = UsefulMips(user, use, pictures_[user][use].worstMips);
                CHECK(uses_[user][use].kind != TextureUseKind::FixedSize || current == 0 ||
                      worst >= current || current < drawn);
            }
        }
    }

    // 변경 하나를 하고 모형에도 적는다.
    void Step() noexcept {
        const uint32 user = random_.NextUInt32Below(UserCount);
        const uint32 texture = random_.NextUInt32Below(TextureCount);
        switch (random_.NextUInt32Below(15)) {
        case 0:
            if (textures_[texture].IsNull()) {
                StreamedTextureDesc& desc = descs_[texture];
                desc.residentMips = resident_[texture] != 0 ? resident_[texture] : 3;
                textures_[texture] = rig_.Add(desc);
                ForgetPictures(texture);
            }
            break;
        case 1:
            if (!textures_[texture].IsNull() && random_.NextUInt32Below(3) == 0) {
                Remove(texture);
            }
            break;
        case 2:
            rig_.streamer.SetFixedMips(textures_[texture],
                                       random_.NextBool() ? random_.NextUInt32Below(12) : 0);
            break;
        case 3:
            rig_.streamer.RemoveUser(users_[user]);
            users_[user] = {};
            useCounts_[user] = 0;
            break;
        case 4:
            if (!users_[user].IsNull()) {
                places_[user] = RandomPlace();
                CHECK(rig_.streamer.MoveUser(users_[user], places_[user]));
            }
            break;
        case 5:
            // 가끔 끄고, 끈 것은 곧 다시 켠다.
            rig_.streamer.SetEnabled(!rig_.streamer.IsEnabled() || random_.NextUInt32Below(4) != 0);
            break;
        case 6:
            // mip 하나를 한동안 읽지 못한다.
            rig_.mips.source.failPart = random_.NextBool() ? random_.NextUInt32Below(4) : ~0u;
            break;
        case 7:
            // 자리를 모르는 사용자다.
            if (isUsedAnywhere_[texture]) {
                rig_.streamer.RemoveUnmeasuredUser(AssetOf(texture + 1));
            } else {
                CHECK(rig_.streamer.AddUnmeasuredUser(AssetOf(texture + 1)));
            }

            isUsedAnywhere_[texture] = !isUsedAnywhere_[texture];
            break;
        case 8:
            mipBias_ = random_.NextUInt32Below(3);
            rig_.streamer.SetMipBias(mipBias_);
            levels_.quality = random_.NextUInt32Below(3) == 0 ? 0 : -1;
            levels_.memoryTier = random_.NextUInt32Below(2);
            CHECK(rig_.streamer.SetGroupLevels(levels_));
            break;
        case 9: {
            constexpr float Boosts[] = {0.5f, 1.0f, 2.0f};
            boost_ = Boosts[random_.NextUInt32Below(3)];
            CHECK(rig_.streamer.SetBoost(boost_));
            break;
        }
        case 10:
            MoveView(random_.NextUInt32Below(ViewedWorlds));
            break;
        default:
            SetUses(user);
            break;
        }
    }

    // 켜고, 실패를 잊는다. 이 뒤의 계획은 지금의 장면만으로 정해진다.
    void Recover() noexcept {
        rig_.mips.source.failPart = ~0u;
        rig_.streamer.SetEnabled(true);
        // 이미 실패한 전송의 결과를 받은 뒤에 잊는다.
        Tick(2);
        rig_.streamer.ClearFailures();
    }

    // 계획이 본 요구가, 지금의 장면을 처음부터 넣은 계획의 것과 같은지다.
    void CheckAgainstFreshPlan() noexcept {
        SystemAllocator allocator;
        streaming::ResidencyPlanner planner(allocator);
        streaming::ResidencySettings settings = rig_.settings;
        settings.framesPerUpdate = 1;
        REQUIRE(planner.SetSettings(settings));
        streaming::StreamingViewpoint views[ViewedWorlds];
        for (uint32 world = 0; world < ViewedWorlds; ++world) {
            views[world] = views_[world];
            views[world].boost *= boost_;
        }

        usize planned = 0;
        usize planUses = 0;
        uint64 fixedBytes = 0;
        uint64 plannedBytes = 0;
        bool canDrop = false;
        for (uint32 index = 0; index < TextureCount; ++index) {
            const StreamedTextureId id = textures_[index];
            if (id.IsNull()) {
                continue;
            }

            const uint32 resident = rig_.streamer.ResidentMips(id);
            CHECK(rig_.DeviceMips(descs_[index].handle) == resident);
            auto actual = rig_.streamer.FindResidency(id);
            if (!actual) {
                CHECK(actual.Error() == ErrorCode::NotFound);
                fixedBytes += descs_[index].plan.BytesFor(resident);
                continue;
            }

            ++planned;
            // 멈춘 뒤에는 예산을 나눈 결과가 그대로 올라와 있다.
            CHECK(actual.Value().budgetedMips == resident);
            plannedBytes += descs_[index].plan.BytesFor(resident);
            canDrop =
                canDrop || (!descs_[index].plan.terrain && !descs_[index].plan.hierarchicalLod &&
                            resident > actual.Value().minMips);
            usize uses = 0;
            bool hasSizedUse = isUsedAnywhere_[index];
            streaming::StreamingTextureDesc desc = descs_[index].plan;
            desc.globalMipBias = desc.terrain || desc.hierarchicalLod ? 0 : mipBias_;
            desc.mipBias = levels_.memoryTier == 1 ? descs_[index].group.smallerBias : 0;
            // 32 texel이면 mip 6개다.
            desc.groupMaxMips =
                levels_.quality == 0 && descs_[index].group.qualitySizes[0] != 0 ? 6 : 0;
            desc.usedAnywhere = isUsedAnywhere_[index];
            auto texture = planner.AddTexture(desc, resident);
            REQUIRE(texture);
            for (uint32 user = 0; user < UserCount; ++user) {
                for (uint32 use = 0; use < useCounts_[user]; ++use) {
                    const TextureUse& each = uses_[user][use];
                    if (each.texture == descs_[index].asset) {
                        CHECK(planner.AddUse(texture.Value(), PlanUseOf(user, each)));
                        hasSizedUse = hasSizedUse || each.kind != TextureUseKind::Ignored;
                        ++uses;
                    }
                }
            }

            planUses += uses;
            streaming::ResidencyInput input;
            input.viewpoints = views;
            REQUIRE(planner.Begin(input));
            REQUIRE(planner.Advance());
            auto expected = planner.FindResidency(texture.Value());
            REQUIRE(expected);
            // 크기를 정하지 않는 쓰임만 있으면, 지금 화면 밖이어도 보인 적이 있는 것은 숨은 것으로
            // 친다(전체이거나 한 mip 아래). 처음부터 넣은 계획은 보인 적을 모른다.
            const uint32 ideal = actual.Value().idealMips;
            const bool wasSeen = !hasSizedUse && uses != 0 &&
                                 expected.Value().visibleMips == expected.Value().minMips &&
                                 ideal + 1 >= expected.Value().maxMips;
            CHECK(ideal == expected.Value().idealMips || wasSeen);
            CHECK(actual.Value().maxMips == expected.Value().maxMips);
        }

        const TextureStreamerStats stats = rig_.streamer.Stats();
        CHECK(stats.plannedTextures == planned && stats.pendingChanges == 0);
        CHECK(stats.fixedBytes == fixedBytes);
        // 고정과 계획 사이를 어떻게 오갔든, 풀에서 지금의 고정분만 뺀 것이 예산이다. 더 깎을 것이
        // 있는데 예산을 넘겨 두지 않는다.
        const uint64 pool = rig_.settings.poolBytes;
        const uint64 budget = pool > fixedBytes ? pool - fixedBytes : 0;
        CHECK(planned == 0 || stats.plan.effectiveBudgetBytes == budget);
        CHECK(plannedBytes <= budget || !canDrop);
        CHECK(planned == 0 ||
              (stats.plan.textureCount == planned && stats.plan.useCount == planUses));
    }

    // 지금까지의 상주 mip 수를 하나의 값으로 섞는다. 두 실행이 같은지 Tick마다 견준다.
    uint64 Digest() const noexcept {
        uint64 digest = 1469598103934665603ull;
        for (const StreamedTextureId texture : textures_) {
            digest = (digest ^ rig_.streamer.ResidentMips(texture)) * 1099511628211ull;
        }

        return digest;
    }

private:
    // 정해진 크기로 한 번 그려 둔 그림이다. mip 수는 자기 크기로 자르지 않은 값이다.
    struct Picture {
        // 전체를 마지막으로 그린 때와, 그 뒤로 일부를 그렸을 수 있는 가장 흐린 때의 mip 수다.
        uint32 drawnMips = 0;
        uint32 worstMips = 0;
    };

    uint32 TextureOf(uint32 user, uint32 use) const noexcept {
        for (uint32 index = 0; index < TextureCount; ++index) {
            if (descs_[index].asset == uses_[user][use].texture) {
                return index;
            }
        }

        return 0;
    }

    // 등록이 없으면 0이다.
    uint32 ResidentOf(uint32 user, uint32 use) const noexcept {
        return rig_.streamer.ResidentMips(textures_[TextureOf(user, use)]);
    }

    uint32 UsefulMips(uint32 user, uint32 use, uint32 mips) const noexcept {
        const float size = uses_[user][use].texelFactor;
        return math::Min(mips, descs_[TextureOf(user, use)].plan.MipsForSize(size));
    }

    // 지금 mip으로 일부를 그렸을 수 있다. 다시 그리라고 하면 전체를 그린다.
    void DrawPictures() noexcept {
        for (uint32 user = 0; user < UserCount; ++user) {
            const bool redraws = rig_.streamer.TakeSharperTextures(users_[user]);
            for (uint32 use = 0; use < useCounts_[user]; ++use) {
                Picture& picture = pictures_[user][use];
                if (const uint32 resident = ResidentOf(user, use); resident != 0) {
                    picture.worstMips = redraws ? resident : math::Min(picture.worstMips, resident);
                    picture.drawnMips = redraws ? resident : picture.drawnMips;
                }
            }
        }
    }

    void ForgetPictures(uint32 texture) noexcept {
        for (uint32 user = 0; user < UserCount; ++user) {
            for (uint32 use = 0; use < useCounts_[user]; ++use) {
                if (TextureOf(user, use) == texture) {
                    pictures_[user][use] = {};
                }
            }
        }
    }

    streaming::TextureUseDesc PlanUseOf(uint32 user, const TextureUse& use) const noexcept {
        streaming::TextureUseDesc desc;
        desc.kind = use.kind == TextureUseKind::FullMips    ? streaming::StreamingUseKind::FullMips
                    : use.kind == TextureUseKind::Ignored   ? streaming::StreamingUseKind::Unsized
                    : use.kind == TextureUseKind::FixedSize ? streaming::StreamingUseKind::FixedSize
                                                            : streaming::StreamingUseKind::Distance;
        desc.texelFactor = use.texelFactor;
        desc.bounds = places_[user].bounds;
        desc.boundsMargin = places_[user].margin;
        desc.world = worlds_[user];
        return desc;
    }

    // 관찰 지점의 앞이나 뒤에 있고, 가끔 bounds 밖으로도 그려지는 자리다.
    TextureUserPlace RandomPlace() noexcept {
        TextureUserPlace place = StreamerRig::At(1.0 + random_.NextDouble01() * 299.0);
        place.margin = random_.NextUInt32Below(3) == 0 ? random_.NextFloatInRange(0.0f, 80.0f) : 0;
        return place;
    }

    // 관찰 지점을 옮기고, 앞이나 뒤만 보거나 모두 보게 한다.
    void MoveView(uint32 world) noexcept {
        streaming::StreamingViewpoint& view = views_[world];
        view = streaming::residency_test::ViewAt(world * 200.0 + random_.NextDouble01() * 60.0);
        view.world = world;
        view.boost = random_.NextBool() ? 1.0f : random_.NextFloatInRange(0.5f, 3.0f);
        const uint32 look = random_.NextUInt32Below(3);
        if (look != 0) {
            view.frustum = streaming::residency_test::LooksToward(
                look == 1 ? streaming::residency_test::Front : streaming::residency_test::Back);
        }
    }

    void Remove(uint32 texture) noexcept {
        rig_.streamer.Remove(textures_[texture]);
        textures_[texture] = {};
        // 취소가 늦어 전송이 끝까지 가면 장치 텍스처가 바뀐다. 다시 등록할 때는 장치의 값을 쓴다.
        Tick(2);
        resident_[texture] = rig_.DeviceMips(descs_[texture].handle);
    }

    void SetUses(uint32 user) noexcept {
        TextureUse next[4];
        const uint32 count = random_.NextUInt32Below(5);
        for (uint32 index = 0; index < count; ++index) {
            next[index].texture = AssetOf(random_.NextUInt32Below(TextureCount) + 1);
            next[index].texelFactor = random_.NextFloatInRange(1.0f, 2000.0f);
            const uint32 kind = random_.NextUInt32Below(12);
            next[index].kind = kind == 0   ? TextureUseKind::FullMips
                               : kind == 1 ? TextureUseKind::Ignored
                               : kind <= 3 ? TextureUseKind::FixedSize
                                           : TextureUseKind::Measured;
        }

        // 같은 텍스처를 계속 쓰면 그려 둔 것이 남는다.
        Picture pictures[4];
        for (uint32 index = 0; index < count; ++index) {
            uint32 resident = 0;
            for (uint32 texture = 0; texture < TextureCount; ++texture) {
                resident = descs_[texture].asset == next[index].texture
                               ? rig_.streamer.ResidentMips(textures_[texture])
                               : resident;
            }

            pictures[index] = {.drawnMips = resident, .worstMips = resident};
            for (uint32 old = 0; old < useCounts_[user]; ++old) {
                const Picture& known = pictures_[user][old];
                if (uses_[user][old].texture == next[index].texture &&
                    uses_[user][old].kind == next[index].kind) {
                    pictures[index].drawnMips =
                        math::Min(pictures[index].drawnMips, known.drawnMips);
                    pictures[index].worstMips =
                        math::Min(pictures[index].worstMips, known.worstMips);
                }
            }
        }

        const Span<const TextureUse> uses(next, count);
        if (users_[user].IsNull()) {
            places_[user] = RandomPlace();
            worlds_[user] = random_.NextUInt32Below(WorldCount);
            auto added = rig_.streamer.AddUser(worlds_[user], places_[user], uses);
            REQUIRE(added);
            users_[user] = added.Value();
        } else {
            CHECK(rig_.streamer.SetUses(users_[user], uses));
        }

        useCounts_[user] = count;
        for (uint32 index = 0; index < count; ++index) {
            uses_[user][index] = next[index];
            pictures_[user][index] = pictures[index];
        }
    }

    StreamerRig& rig_;
    RandomStream random_;
    StreamedTextureDesc descs_[TextureCount];
    StreamedTextureId textures_[TextureCount];
    uint32 resident_[TextureCount] = {};
    TextureUserId users_[UserCount];
    TextureUserPlace places_[UserCount];
    uint32 worlds_[UserCount] = {};
    streaming::StreamingViewpoint views_[ViewedWorlds];
    bool isUsedAnywhere_[TextureCount] = {};
    uint32 mipBias_ = 0;
    streaming::TextureGroupLevels levels_;
    float boost_ = 1.0f;
    TextureUse uses_[UserCount][4];
    Picture pictures_[UserCount][4];
    uint32 useCounts_[UserCount] = {};
};

void ConfigureScene(StreamerRig& rig) noexcept {
    rig.settings.framesPerUpdate = 3;
    rig.settings.poolBytes = 4 * Mebibyte;
    rig.settings.marginBytes = 0;
    rig.settings.temporaryBytes = 2 * Mebibyte;
    rig.Configure();
}

} // namespace

TEST(TextureStreamer_RandomChangesReachTheSamePlan) {
    for (uint64 seed = 1; seed <= 12; ++seed) {
        StreamerRig rig;
        ConfigureScene(rig);
        RandomScene scene(rig, seed);
        for (uint32 round = 0; round < 6; ++round) {
            for (uint32 step = 0; step < 60; ++step) {
                scene.Step();
                if (step % 4 == 0) {
                    scene.Tick();
                }
            }

            scene.Recover();
            scene.Settle();
            scene.CheckAgainstFreshPlan();
            scene.CheckPictures();
        }
    }
}

// 계산을 worker가 하든 게임 lane이 하든, worker가 몇이든 Tick마다의 상주가 같다.
TEST(TextureStreamer_WorkersDoNotChangeTheResult) {
    constexpr uint32 Steps = 240;
    for (uint64 seed = 21; seed <= 23; ++seed) {
        uint64 expected[Steps] = {};
        for (const uint32 workers : {0u, 1u, 6u}) {
            SystemAllocator allocator;
            WorkerScheduler scheduler(allocator);
            WorkerSchedulerConfig config;
            config.workerCount = workers == 0 ? 1 : workers;
            REQUIRE(scheduler.Start(config));
            {
                StreamerRig rig(workers == 0 ? nullptr : &scheduler);
                ConfigureScene(rig);
                RandomScene scene(rig, seed);
                for (uint32 step = 0; step < Steps; ++step) {
                    scene.Step();
                    scene.Tick();
                    const uint64 digest = scene.Digest();
                    CHECK(workers == 0 || digest == expected[step]);
                    expected[step] = workers == 0 ? digest : expected[step];
                }
            }

            CHECK(scheduler.Shutdown());
        }
    }
}

// scheduler가 작업을 받지 않거나 취소해도 거두는 Tick이 계산한다.
TEST(TextureStreamer_StoppedSchedulerStillPlans) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    REQUIRE(scheduler.Start());
    StreamerRig rig(&scheduler);
    const StreamedTextureId texture = rig.Add(AssetOf(1));
    const TextureUserId user = rig.Use(AssetOf(1), 4.0, 128.0f);
    rig.Tick();
    REQUIRE(scheduler.Shutdown(WorkerShutdownMode::Cancel));
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == 6);
    REQUIRE(rig.streamer.MoveUser(user, StreamerRig::At(1.0)));
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == 8);
}

// worker가 다른 일로 바빠 계산을 꺼내지 못하면 거두는 Tick이 도로 가져와 한다. 끝내기도 worker를
// 기다리지 않는다.
TEST(TextureStreamer_BusyWorkerDoesNotDelayThePlan) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    WorkerSchedulerConfig config;
    config.workerCount = 1;
    REQUIRE(scheduler.Start(config));
    platform::ManualResetEvent entered;
    platform::ManualResetEvent open;
    auto body =
        Function<void(WorkerTaskContext&)>::TryCreate(allocator, [&](WorkerTaskContext&) noexcept {
            entered.Signal();
            CHECK(open.Wait() == platform::WaitResult::Signaled);
        });
    REQUIRE(body);
    auto busy = scheduler.Submit(Move(body.Value()));
    REQUIRE(busy);
    REQUIRE(entered.Wait() == platform::WaitResult::Signaled);
    {
        StreamerRig rig(&scheduler);
        const StreamedTextureId texture = rig.Add(AssetOf(1));
        const TextureUserId user = rig.Use(AssetOf(1), 4.0, 128.0f);
        rig.Settle();
        CHECK(rig.streamer.ResidentMips(texture) == 6);

        // 도는 계산을 기다리는 함수들도 같다.
        REQUIRE(rig.streamer.MoveUser(user, StreamerRig::At(1.0)));
        rig.Tick();
        REQUIRE(rig.streamer.FindResidency(texture));
        rig.streamer.ClearFailures();
        rig.settings.framesPerUpdate = 4;
        rig.Configure();
        rig.Settle();
        CHECK(rig.streamer.ResidentMips(texture) == 8);

        REQUIRE(rig.streamer.MoveUser(user, StreamerRig::At(2.0)));
        rig.Tick();
        rig.streamer.Shutdown();
    }

    open.Signal();
    (void)busy.Value().Wait();
    CHECK(scheduler.Shutdown());
}

// 예산이 모자라 깎이는 텍스처는 등록한 순서와 상관이 없다.
TEST(TextureStreamer_RegistrationOrderDoesNotMatter) {
    uint32 expected[6] = {};
    for (const bool reversed : {false, true}) {
        StreamerRig rig;
        rig.settings.poolBytes = 13 * Mebibyte;
        rig.settings.marginBytes = 0;
        rig.Configure();
        StreamedTextureId textures[6];
        for (uint32 index = 0; index < 6; ++index) {
            const uint32 which = reversed ? 5 - index : index;
            textures[which] = rig.Add(AssetOf(which + 1));
            rig.Use(AssetOf(which + 1), 1.0, 1024.0f);
        }

        rig.Settle();
        uint32 full = 0;
        for (uint32 index = 0; index < 6; ++index) {
            const uint32 resident = rig.streamer.ResidentMips(textures[index]);
            full += resident == 11 ? 1u : 0u;
            CHECK(!reversed || resident == expected[index]);
            expected[index] = resident;
        }

        CHECK(full != 0 && full != 6);
    }
}

// 할당이 하나씩 실패해도 상태가 앞뒤가 맞고, 메모리가 돌아오면 같은 곳에 닿는다.
TEST(TextureStreamer_RecoversFromEveryFailedAllocation) {
    bool finished = false;
    for (uint64 attempt = 1; !finished && attempt < 400; ++attempt) {
        SystemAllocator system;
        test::NFailAllocator allocator(system);
        StreamerRig rig(nullptr, allocator);
        const StreamedTextureDesc descs[2] = {rig.Describe(AssetOf(1), 9, 3),
                                              rig.Describe(AssetOf(2), 9, 3)};
        const TextureUse uses[] = {{.texture = AssetOf(1), .texelFactor = 128.0f},
                                   {.texture = AssetOf(2), .texelFactor = 64.0f},
                                   {.texture = AssetOf(3), .kind = TextureUseKind::FullMips}};
        const TextureUse fewer[] = {{.texture = AssetOf(2), .texelFactor = 256.0f}};
        allocator.FailOnAttempt(attempt);

        StreamedTextureId textures[2];
        for (uint32 index = 0; index < 2; ++index) {
            auto added = rig.streamer.Add(descs[index]);
            if (!added) {
                CHECK(added.Error() == ErrorCode::OutOfMemory);
                CHECK(rig.streamer.Stats().textures == index);
                added = rig.streamer.Add(descs[index]);
            }

            REQUIRE(added);
            textures[index] = added.Value();
        }

        auto user = rig.streamer.AddUser(MainWorld, StreamerRig::At(1.0), uses);
        if (!user) {
            CHECK(user.Error() == ErrorCode::OutOfMemory);
            CHECK(rig.streamer.Stats().users == 0 && rig.streamer.Stats().uses == 0);
            user = rig.streamer.AddUser(MainWorld, StreamerRig::At(1.0), uses);
        }

        REQUIRE(user);
        rig.Settle();
        CHECK(rig.streamer.ResidentMips(textures[0]) == 8);
        CHECK(rig.streamer.ResidentMips(textures[1]) == 7);

        rig.streamer.SetFixedMips(textures[0], 9);
        if (auto changed = rig.streamer.SetUses(user.Value(), fewer); !changed) {
            CHECK(changed.Error() == ErrorCode::OutOfMemory);
            CHECK(rig.streamer.Stats().uses == 3);
            REQUIRE(rig.streamer.SetUses(user.Value(), fewer));
        }

        rig.Settle();
        CHECK(rig.streamer.ResidentMips(textures[0]) == 9);
        CHECK(rig.streamer.ResidentMips(textures[1]) == 9);
        finished = allocator.Attempts() < attempt;
        allocator.DisableFailure();
    }

    CHECK(finished);
}
