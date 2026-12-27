#include "ExchangeCookedAssetsTestSupport.h"

#include <Animation/Blend/AnimationBlend.generated.h>
#include <Animation/Blend/AnimationBlend.h>
#include <Animation/Blend/AnimationBlendValidation.h>
#include <AnimationRuntime/Blend/AnimationBlendData.h>
#include <AnimationRuntime/Blend/AnimationBlendPlayer.h>
#include <AnimationTools/AnimationBlendCook.h>
#include <AnimationTools/AnimationClipCook.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <stdio.h>

// golden 묶음 GoldenBlend.rxbundle의 Blend Space 시험이다(Docs/Design/UnrealExchange 23.7절 AB7d):
// UE에서 만든 1차원·2차원·격자 블렌드를 스켈레톤과 길이가 다른 클립 셋과 함께 임포트 → 재임포트 →
// 쿠킹 → 로드한 뒤, UE와 같은 입력으로 60 Hz로 진행해 재생 위치와 표본 가중을 비교한다.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_animation_blend_golden_tests_file {

namespace {

constexpr StringView Bundle = "GoldenBlend.rxbundle";
constexpr StringView CookProfile = "AnimationBlendGolden";
constexpr const char* LoadSite = "animation-blend-golden-test";
constexpr usize MaxSamples = 7;
constexpr double FrameSeconds = 1.0 / 60.0;
// UE는 시간과 가중을 float으로 쌓고 Rocks는 double로 쌓는다. 그 차이가 두 초 동안 커져도 들어가는
// 폭이다.
constexpr double PositionTolerance = 1.0e-3;
constexpr double WeightTolerance = 1.0e-3;

// UE가 남긴 한 프레임이다(make_golden_content.py blend의 로그 "RXGOLDEN blend <이름> <프레임>
// <재생 위치> <표본마다의 가중>").
struct UnrealFrame {
    uint32 frame;
    double position;
    float weights[MaxSamples];
};

// firstFrame부터 이 입력을 넣는다(URocksExportGoldenLibrary::CreateBlendAssets의 값).
struct InputStep {
    uint32 firstFrame;
    Vec2d input;
};

constexpr InputStep LineSteps[] = {
    {0, Vec2d(150.0, 0.0)}, {20, Vec2d(600.0, 0.0)}, {75, Vec2d(250.0, 0.0)}};
constexpr InputStep PlaneSteps[] = {
    {0, Vec2d(90.0, 150.0)}, {25, Vec2d(-135.0, 280.0)}, {75, Vec2d(10.0, 80.0)}};

constexpr UnrealFrame LineFrames[] = {
    {5, 0.100000001, {1.0f, 0.0f, 0.0f}},
    {11, 0.200000003, {1.0f, 0.0f, 0.0f}},
    {17, 0.300000042, {1.0f, 0.0f, 0.0f}},
    {23, 0.489608824, {0.6875f, 0.25f, 0.0625f}},
    {29, 0.631339312, {0.3871671f, 0.03818149f, 0.5746514f}},
    {35, 0.786901057, {0.0f, 0.0f, 1.0f}},
    {41, 0.953567564, {0.0f, 0.0f, 1.0f}},
    {47, 0.120234199, {0.0f, 0.0f, 1.0f}},
    {53, 0.286900848, {0.0f, 0.0f, 1.0f}},
    {59, 0.453567535, {0.0f, 0.0f, 1.0f}},
    {65, 0.620234311, {0.0f, 0.0f, 1.0f}},
    {71, 0.786901057, {0.0f, 0.0f, 1.0f}},
    {77, 0.911165774, {0.0f, 0.2f, 0.8f}},
    {83, 0.0401743054, {0.2758036f, 0.4689226f, 0.2552739f}},
    {89, 0.173257932, {0.5127338f, 0.4872662f, 0.0f}},
    {95, 0.301525295, {0.4999005f, 0.5000995f, 0.0f}},
    {101, 0.42963621, {0.4998366f, 0.5001634f, 0.0f}},
    {107, 0.557759583, {0.5000036f, 0.4999964f, 0.0f}},
    {113, 0.685884893, {0.500002f, 0.4999979f, 0.0f}},
    {119, 0.814009905, {0.4999999f, 0.5000001f, 0.0f}},
};

constexpr UnrealFrame PlaneFrames[] = {
    {5, 0.101666667, {0.0f, 0.0f, 0.1f, 0.0f, 0.0f, 0.2333333f, 0.6666667f}},
    {11, 0.203333333, {0.0f, 0.0f, 0.1f, 0.0f, 0.0f, 0.2333333f, 0.6666667f}},
    {17, 0.305000037, {0.0f, 0.0f, 0.1f, 0.0f, 0.0f, 0.2333333f, 0.6666667f}},
    {23, 0.406666785, {0.0f, 0.0f, 0.1f, 0.0f, 0.0f, 0.2333333f, 0.6666667f}},
    {29, 0.573869407, {0.3241372f, 0.0f, 0.0f, 0.6084526f, 0.0f, 0.0f, 0.06741014f}},
    {35, 0.722493827, {0.09508178f, 0.0f, 0.0f, 0.7265823f, 0.0f, 0.0f, 0.1783359f}},
    {41, 0.850224495, {0.0f, 0.0f, 0.0f, 0.7822025f, 0.1066864f, 0.0f, 0.1111111f}},
    {47, 0.976308882, {0.0f, 0.0f, 0.0f, 0.7785007f, 0.1103882f, 0.0f, 0.1111111f}},
    {53, 0.102454297, {0.0f, 0.0f, 0.0f, 0.7778959f, 0.1109929f, 0.0f, 0.1111111f}},
    {59, 0.228609756, {0.0f, 0.0f, 0.0f, 0.7777971f, 0.1110918f, 0.0f, 0.1111111f}},
    {65, 0.354766846, {0.0f, 0.0f, 0.0f, 0.7777809f, 0.111108f, 0.0f, 0.1111111f}},
    {71, 0.480924278, {0.0f, 0.0f, 0.0f, 0.7777783f, 0.1111106f, 0.0f, 0.1111111f}},
    {77, 0.564307153, {0.0f, 0.0f, 0.0f, 0.3499255f, 0.3306301f, 0.0f, 0.3194444f}},
    {83, 0.611527145, {0.0f, 0.0f, 0.0f, 0.1816759f, 0.08221298f, 0.0f, 0.7361111f}},
    {89, 0.676087022, {0.1458458f, 0.08332083f, 0.0f, 0.0f, 0.0f, 0.0f, 0.7708333f}},
    {95, 0.771920264, {0.1125315f, 0.2208018f, 0.0f, 0.0f, 0.0f, 0.0f, 0.6666667f}},
    {101, 0.867753506, {0.1113432f, 0.2219901f, 0.0f, 0.0f, 0.0f, 0.0f, 0.6666667f}},
    {107, 0.963586748, {0.111149f, 0.2221843f, 0.0f, 0.0f, 0.0f, 0.0f, 0.6666667f}},
    {113, 0.0594200641, {0.1111173f, 0.222216f, 0.0f, 0.0f, 0.0f, 0.0f, 0.6666667f}},
    {119, 0.155253395, {0.1111121f, 0.2222212f, 0.0f, 0.0f, 0.0f, 0.0f, 0.6666667f}},
};

constexpr UnrealFrame GridFrames[] = {
    {5, 0.101666667, {0.0f, 0.0f, 0.1f, 0.0f, 0.0f, 0.2333333f, 0.6666667f}},
    {11, 0.203333333, {0.0f, 0.0f, 0.1f, 0.0f, 0.0f, 0.2333333f, 0.6666667f}},
    {17, 0.305000037, {0.0f, 0.0f, 0.1f, 0.0f, 0.0f, 0.2333333f, 0.6666667f}},
    {23, 0.406666785, {0.0f, 0.0f, 0.1f, 0.0f, 0.0f, 0.2333333f, 0.6666667f}},
    {29, 0.573952258, {0.3241372f, 0.0f, 0.0f, 0.6084526f, 0.0f, 0.0f, 0.06741014f}},
    {35, 0.723228335, {0.1155904f, 0.0f, 0.0f, 0.6975284f, 0.04272631f, 0.0f, 0.1441549f}},
    {41, 0.856146157, {0.03523303f, 0.0f, 0.0f, 0.7322891f, 0.1800885f, 0.0f, 0.05238939f}},
    {47, 0.986204267, {0.0347592f, 0.0f, 0.0f, 0.7292585f, 0.1828032f, 0.0f, 0.05317911f}},
    {53, 0.116302051, {0.03468179f, 0.0f, 0.0f, 0.7287634f, 0.1832467f, 0.0f, 0.05330813f}},
    {59, 0.246406332, {0.03466914f, 0.0f, 0.0f, 0.7286825f, 0.1833192f, 0.0f, 0.05332921f}},
    {65, 0.376511753, {0.03466707f, 0.0f, 0.0f, 0.7286692f, 0.183331f, 0.0f, 0.05333266f}},
    {71, 0.506617367, {0.03466673f, 0.0f, 0.0f, 0.7286671f, 0.183333f, 0.0f, 0.05333322f}},
    {77, 0.592069268, {0.0006153074f, 0.0f, 0.0f, 0.3490538f, 0.331912f, 0.0f, 0.3184189f}},
    {83, 0.639867485, {0.01518908f, 0.0f, 0.0f, 0.1607787f, 0.1126156f, 0.0006206314f, 0.710796f}},
    {89,
     0.705699027,
     {0.1011286f, 0.1766903f, 0.01347297f, 0.0341271f, 0.005467291f, 0.00182243f, 0.6672912f}},
    {95,
     0.802084625,
     {0.1152991f, 0.2167982f, 0.01894731f, 0.009401511f, 0.001804506f, 0.000601502f, 0.6371478f}},
    {101,
     0.898473799,
     {0.1145996f, 0.2170755f, 0.01936322f, 0.009344474f, 0.001844116f, 0.0006147053f, 0.6371585f}},
    {107,
     0.99486357,
     {0.1144853f, 0.2171208f, 0.01943117f, 0.009335155f, 0.001850588f, 0.0006168627f, 0.6371602f}},
    {113,
     0.091253534,
     {0.1144666f, 0.2171282f, 0.01944228f, 0.009333632f, 0.001851645f, 0.0006172151f, 0.6371605f}},
    {119,
     0.187643513,
     {0.1144636f, 0.2171294f, 0.01944409f, 0.009333382f, 0.001851818f, 0.0006172727f, 0.6371605f}},
};

struct BlendCase {
    StringView asset;
    uint32 axisCount;
    uint32 sampleCount;
    Span<const InputStep> steps;
    Span<const UnrealFrame> frames;
};

struct BlendCook {
    static Result<void> Register(void* state, CookProcessorTable& table) noexcept {
        BlendCook& cook = *static_cast<BlendCook*>(state);
        if (auto clip = RegisterAnimationClipCookProcessors(&cook.clip, table); !clip) {
            return clip;
        }

        return RegisterAnimationBlendCookProcessor(&cook.blend, table);
    }

    AnimationClipCookProcessor clip;
    AnimationBlendCookProcessor blend;
};

bool Close(double left, double right, double tolerance) noexcept {
    return math::Abs(left - right) <= tolerance;
}

// 도는 재생의 위치(0–1)를 비교한다. 이음매 양쪽의 값은 가깝다.
bool ClosePosition(double left, double right) noexcept {
    const double distance = math::Abs(left - right);
    return distance <= PositionTolerance || 1.0 - distance <= PositionTolerance;
}

float WeightOf(const AnimationBlendPlayer& player, uint32 sample) noexcept {
    for (const AnimationBlendSamplePlayback& playback : player.Samples()) {
        if (playback.sample == sample) {
            return playback.weight;
        }
    }

    return 0.0f;
}

bool SameFrame(const BlendCase& expected, const UnrealFrame& frame,
               const AnimationBlendPlayer& player) noexcept {
    bool same = ClosePosition(player.Position(), frame.position);
    for (uint32 sample = 0; sample < expected.sampleCount; ++sample) {
        same = same && Close(WeightOf(player, sample), frame.weights[sample], WeightTolerance);
    }

    if (!same) {
        printf("  %.*s frame %u: position %.6f, expected %.6f\n",
               static_cast<int>(expected.asset.ByteCount()), expected.asset.Data(), frame.frame,
               player.Position(), frame.position);
        for (uint32 sample = 0; sample < expected.sampleCount; ++sample) {
            printf("    sample %u: weight %.6f, expected %.6f\n", sample,
                   static_cast<double>(WeightOf(player, sample)),
                   static_cast<double>(frame.weights[sample]));
        }
    }

    return same;
}

void CheckPlayback(Allocator& allocator, const BlendCase& expected,
                   const AnimationBlendData& data) {
    AnimationBlendPlayer player(allocator);
    REQUIRE(player.Initialize(data));
    AnimationBlendStep step;
    step.deltaSeconds = FrameSeconds;
    usize nextStep = 0;
    uint32 frame = 0;
    for (const UnrealFrame& golden : expected.frames) {
        for (; frame <= golden.frame; ++frame) {
            if (nextStep < expected.steps.Size() && expected.steps[nextStep].firstFrame == frame) {
                step.input = expected.steps[nextStep].input;
                ++nextStep;
            }

            player.Advance(data, step);
        }

        CHECK(SameFrame(expected, golden, player));
    }

    // 표를 다 봤고 입력도 모두 바뀌었다.
    CHECK(nextStep == expected.steps.Size());
}

void CheckBlend(Allocator& allocator, CookedAssets& assets, const BlendCase& expected) {
    AssetManager& manager = *assets.manager;
    const auto id = manager.FindByPath(expected.asset);
    REQUIRE(id);
    AssetRequest request;
    request.id = id.Value();
    auto lease = manager.LoadBlocking(request, LoadSite);
    REQUIRE(lease);

    AnimationBlendData data(allocator);
    bool read = false;
    const Result<void> opened = manager.With(lease.Value(), [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = manager.Registry();
        auto borrow = registry.Resolve<AnimationBlend>(registry.OwnerAccess(), object);
        if (!borrow) {
            return;
        }

        auto blend = borrow.Value().Get();
        AnimationBlendDiagnostic failure;
        read = blend && ReadAnimationBlendData(registry, registry.OwnerAccess(), *blend.Value(),
                                               data, &failure);
        if (!read) {
            printf("  %.*s: issue %u at %u\n", static_cast<int>(expected.asset.ByteCount()),
                   expected.asset.Data(), static_cast<uint32>(failure.issue), failure.index);
        }
    });
    REQUIRE(opened && read);
    CHECK(data.axes.Size() == expected.axisCount);
    REQUIRE(data.samples.Size() == expected.sampleCount);
    CheckPlayback(allocator, expected, data);
}

} // namespace

TEST(UnrealExchange_GoldenAnimationBlend) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "ab7d-golden");
        REQUIRE(scene.ready);
        scene.bundle.Clear();
        REQUIRE(FixtureSourcePath(Bundle, scene.bundle));
        Tool tool(allocator);
        // 스켈레톤, 클립 셋, 블렌드 셋이다.
        const StringView run[] = {scene.bundle.View(), scene.project.View()};
        const int32 imported = tool.Unreal(run);
        if (imported != 0 || !tool.Out("7 created, 0 reimported, 0 failed")) {
            tool.Print("asset-import-unreal");
        }

        CHECK(imported == 0 && tool.Out("7 created, 0 reimported, 0 failed"));
        CHECK(!tool.Error("AnimationBlendNotPlayable"));
        const BlendCase cases[] = {
            {"/Game/Unreal/Game/RxGoldenBlend/BS_GoldenLine", 1, 3, LineSteps, LineFrames},
            {"/Game/Unreal/Game/RxGoldenBlend/BS_GoldenPlane", 2, 7, PlaneSteps, PlaneFrames},
            {"/Game/Unreal/Game/RxGoldenBlend/BS_GoldenGrid", 2, 7, PlaneSteps, GridFrames},
        };
        const StringView info[] = {cases[0].asset, scene.project.View()};
        CHECK(tool.Info(info) == 0);
        String before(allocator);
        REQUIRE(Keep(tool, before));
        CHECK(tool.Unreal(run) == 0 && tool.Out("0 created, 7 reimported, 0 failed"));
        CHECK(tool.Info(info) == 0 && StringView(tool.captured.out.View()) == before.View());

        Scene engine(allocator, "ab7d-engine");
        BlendCook cook;
        REQUIRE(CookScene(tool, scene, engine, CookProfile, {&BlendCook::Register, &cook}));
        CookedAssets assets(allocator, CookProfile);
        REQUIRE(assets.Start(scene));
        for (const BlendCase& expected : cases) {
            CheckBlend(allocator, assets, expected);
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace exchange_animation_blend_golden_tests_file
