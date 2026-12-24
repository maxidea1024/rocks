#include "CookTestSupport.h"

#include <AssetCooker/CookProcessor.h>
#include <TestSupport/NFailAllocator.h>

// 처리기가 늘 PrimaryAsset이라고 답한 타입의 시험이다(Docs/Design/AssetSystem 10.2절 "AB6a 개정").
using namespace rocks;

namespace cook_targets_always_primary_tests_file {

using namespace rocks::cook_test;

namespace {

constexpr uint64 CueId = 900;
constexpr uint64 HeavyCueId = 901;
constexpr uint64 SoundId = 902;
constexpr uint64 LooseId = 903;
constexpr uint64 HiddenCueId = 904;

// HQ 라이트맵을 쓰는 프로파일에서만 늘 PrimaryAsset이라고 답한다.
class CueProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return NuggetProcessorId{Guid{0x435545ull, 1}, Guid{0x435545ull, 2}};
    }

    bool AlwaysPrimary(const TargetProfile& profile) const noexcept override {
        return profile.highQualityLightmaps;
    }
};

class SilentProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return NuggetProcessorId{Guid{0x53494Cull, 1}, Guid{0x53494Cull, 2}};
    }
};

// 연출 에셋 둘(바탕과 파생)과 그 bundle 구성원, 아무도 참조하지 않는 에셋, neverCook 아래의 연출
// 에셋이다.
bool BuildCues(CookScene& scene, const IdTexts& ids) noexcept {
    const PackageTagInput cueTags[] = {{"Bundle.Cue", ids(SoundId)}};
    const Node nodes[] = {
        {"Cues/Burn.rasset", CueId, NodeType::Base, {}, cueTags},
        {"Cues/Heavy.rasset", HeavyCueId, NodeType::Derived},
        {"Sounds/Fire.rasset", SoundId},
        {"Props/Loose.rasset", LooseId},
        {"Never/Hidden.rasset", HiddenCueId, NodeType::Base},
    };
    return scene.Build(nodes) && Push(scene.settings.neverCook, "/Game/Never/");
}

} // namespace

// 규칙이 없어도 뿌리가 되고, 파생도 들고, bundle 구성원까지 쿠킹한다. 제외 폴더의 것은 빠진다.
// 프로파일이 거짓이면 아무것도 쿠킹하지 않는다.
TEST(CookTargets_AlwaysPrimaryTypes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookScene scene(env);
    const uint64 textIds[] = {SoundId};
    IdTexts ids(env.allocator, textIds);
    REQUIRE(ids.ready && BuildCues(scene, ids));

    CueProcessor cues;
    SilentProcessor fallback;
    CookProcessorTable table(env.allocator, env.types, fallback);
    REQUIRE(table.Register(IdOf<BaseGameAsset>(), cues));
    TargetProfile profile(env.allocator);
    profile.highQualityLightmaps = true;

    CookTargetRequest request = scene.Request();
    request.processors = &table;
    request.profile = &profile;
    CookTargetSet out(env.allocator);
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    const uint64 all[] = {CueId, HeavyCueId, SoundId};
    CHECK(SameTargets(out, all) && !out.HasErrors());
    CHECK(TargetOf(out, CueId)->primary && TargetOf(out, HeavyCueId)->primary &&
          !TargetOf(out, SoundId)->primary);

    // 규칙으로도 고른 에셋은 한 번만 든다.
    PrimaryAssetRule rule(env.allocator);
    REQUIRE(rule.type.TryAssign("BaseGameAsset") && Push(rule.directories, "/Game/Cues/"));
    REQUIRE(scene.settings.primaryAssets.TryPushBack(Move(rule)));
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    CHECK(SameTargets(out, all));
    scene.settings.primaryAssets.Clear();

    profile.highQualityLightmaps = false;
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    CHECK(out.targets.IsEmpty());

    // 처리기를 주지 않은 요청은 모른다.
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    CHECK(out.targets.IsEmpty());
}

// 판정기는 대상 계산과 같이 답하고, 처리기와 프로파일은 함께만 받는다.
TEST(CookPrimaryAssetJudge_AlwaysPrimaryTypes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookScene scene(env);
    const uint64 textIds[] = {SoundId};
    IdTexts ids(env.allocator, textIds);
    REQUIRE(ids.ready && BuildCues(scene, ids));

    CueProcessor cues;
    SilentProcessor fallback;
    CookProcessorTable table(env.allocator, env.types, fallback);
    REQUIRE(table.Register(IdOf<BaseGameAsset>(), cues));
    TargetProfile profile(env.allocator);
    profile.highQualityLightmaps = true;

    CookPrimaryAssetJudge judge(env.allocator);
    CHECK(judge.Initialize(scene.layout, env.types, scene.settings, &table).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(judge.Initialize(scene.layout, env.types, scene.settings, nullptr, &profile).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(judge.Initialize(scene.layout, env.types, scene.settings, &table, &profile));
    // 판정기는 neverCook을 보지 않는다. 쿠킹하지 않는 연출도 에디터에서는 보인다.
    const uint64 all[] = {CueId, HeavyCueId, SoundId, LooseId, HiddenCueId};
    for (const uint64 id : all) {
        auto entry = scene.index.FindById(FixedId(id));
        REQUIRE(entry);
        const bool isCue = id != SoundId && id != LooseId;
        auto judged = judge.Judge(*entry.Value());
        CHECK(judged && judged.Value() == isCue);
        auto once = IsCookPrimaryAsset(env.allocator, scene.layout, env.types, scene.settings,
                                       *entry.Value(), &table, &profile);
        CHECK(once && once.Value() == isCue);
        auto plain = IsCookPrimaryAsset(env.allocator, scene.layout, env.types, scene.settings,
                                        *entry.Value());
        CHECK(plain && !plain.Value());
    }
}

// 할당에 실패하면 목록과 판정기가 만들어지지 않고 다시 할 수 있다.
TEST(CookPrimaryAssetJudge_AlwaysPrimaryAllocationFailure) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookScene scene(env);
    CueProcessor cues;
    SilentProcessor fallback;
    CookProcessorTable table(env.allocator, env.types, fallback);
    REQUIRE(table.Register(IdOf<BaseGameAsset>(), cues));
    TargetProfile profile(env.allocator);
    profile.highQualityLightmaps = true;

    test::NFailAllocator failing(env.allocator);
    CookPrimaryAssetJudge judge(failing);
    failing.FailOnAttempt(1);
    CHECK(judge.Initialize(scene.layout, env.types, scene.settings, &table, &profile).Error() ==
          ErrorCode::OutOfMemory);
    failing.DisableFailure();
    CHECK(judge.Initialize(scene.layout, env.types, scene.settings, &table, &profile));
}

} // namespace cook_targets_always_primary_tests_file
