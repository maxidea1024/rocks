#include <Base/Compiler.h>

#include "PlumeSystemCookTestScene.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Core/Diagnostics/Log.h>
#include <Plume/PlumeChannel.generated.h>
#include <Plume/PlumeChannel.h>
#include <PlumeCook/PlumeChannelCook.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>

// PU11b1 채널 쿠킹 검사 시험이다(Docs/Design/Plume/12-GameplayIntegration/
// 12.14-Pu11b1ChannelCore.ko.md 12.14.10·12.14.12절 PlumeCook): 좋은 채널은 쿠킹 패키지를 쓰고,
// 잘못된 변수는 InvalidSetting(CorruptData), 아직 없는 처리기 종류는 경고, 범위 밖 enum은 Error다.
namespace rocks::plume_channel_cook_test {

using namespace rocks::plume_system_cook_test;

namespace {

constexpr uint64 ChannelLow = 0x7d01;

struct ChannelVar {
    StringView name;
    StringView type;
};

// 채널 하나를 만들어 쿠킹한다.
struct ChannelCook {
    ChannelCook() noexcept : out(scene.env.allocator) {
        Need(scene.ready, "cook scene did not start");
        channel = scene.NewRepresentative(SystemCookId(ChannelLow), TypeIdOf<PlumeChannel>(), root);
        const PackageWriteOptions cooked = asset_test::CookedOptions();
        scene.profileSettings = cooked.profileSettings;
        scene.cookerVersion = cooked.cookerVersion;
    }

    PlumeChannel& Channel() noexcept {
        return scene.At<PlumeChannel>(channel);
    }

    void Add(StringView name, StringView type) noexcept {
        auto added = Channel().variables.TryEmplaceBack();
        Need(static_cast<bool>(added), "channel variable was not added");
        added.Value()->name = name.IsEmpty() ? Name{} : scene.env.Intern(name);
        added.Value()->type = type.IsEmpty() ? Name{} : scene.env.Intern(type);
    }

    Result<void> Cook() noexcept {
        CookContext context = scene.Context(out, nullptr, root.Handle(), SystemCookId(ChannelLow));
        return processor.Cook(context);
    }

    SystemCookScene scene;
    RootRef<Package> root;
    ObjectHandle channel;
    SystemCookOut out;
    PlumeChannelCookProcessor processor;
};

} // namespace

// 좋은 채널: 쿠킹 패키지를 쓰고 경고가 없다. 등록은 null state를 받지 않는다.
TEST(PlumeChannelCook_GoodChannel) {
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    ChannelCook cook;
    cook.Add("Position", "position");
    cook.Add("Color", "LinearColor");
    cook.Add("Count", "int");
    REQUIRE(cook.Cook());
    CHECK(!cook.out.sink.Bytes().IsEmpty());
    CHECK(cook.out.warnings.IsEmpty());
    CHECK(logs.CountContaining(LogLevel::Error, "") == 0);

    DefaultCookProcessor fallback;
    CookProcessorTable table(cook.scene.env.allocator, cook.scene.env.types, fallback);
    CHECK(RegisterPlumeChannelCookProcessor(nullptr, table).Error() == ErrorCode::InvalidArgument);
    REQUIRE(RegisterPlumeChannelCookProcessor(&cook.processor, table));
    auto found = table.Find(TypeIdOf<PlumeChannel>());
    REQUIRE(found);
    CHECK(found.Value() == &cook.processor);
}

// 잘못된 변수마다 InvalidSetting·CorruptData이고 Error 로그를 남긴다(reported).
TEST(PlumeChannelCook_BadVariables) {
    const ChannelVar cases[][2] = {
        {{"Value", "float"}, {"", "float"}},          {{"Value", "float"}, {"value", "int"}},
        {{"Value", "float"}, {"Broken", "NotAType"}}, {{"Value", "float"}, {"Half", "halfVec3"}},
        {{"Value", "float"}, {"Empty", ""}},
    };
    for (const auto& pair : cases) {
        plume_compiler_test::PlumeCompilerTestLogs logs;
        LogInstallScope installed(logs.logs);
        ChannelCook cook;
        cook.Add(pair[0].name, pair[0].type);
        cook.Add(pair[1].name, pair[1].type);
        auto cooked = cook.Cook();
        REQUIRE(!cooked);
        CHECK(cooked.Error() == ErrorCode::CorruptData);
        CHECK(cook.out.failure.code == AssetDiagnosticCode::InvalidSetting);
        CHECK(cook.out.failure.asset == SystemCookId(ChannelLow));
        CHECK(cook.out.failure.reported);
        CHECK(logs.CountContaining(LogLevel::Error, "") >= 1);
        CHECK(cook.out.sink.Bytes().IsEmpty());
    }
}

// 아직 없는 처리기 종류는 경고(UnsupportedSetting)와 함께 쓴다.
TEST(PlumeChannelCook_UnavailableHandler) {
    const PlumeChannelHandlerKind kinds[] = {PlumeChannelHandlerKind::Islands,
                                             PlumeChannelHandlerKind::GameplayBurst};
    for (PlumeChannelHandlerKind kind : kinds) {
        plume_compiler_test::PlumeCompilerTestLogs logs;
        LogInstallScope installed(logs.logs);
        ChannelCook cook;
        cook.Add("Value", "float");
        cook.Channel().handler = kind;
        REQUIRE(cook.Cook());
        REQUIRE(cook.out.warnings.Size() == 1);
        CHECK(cook.out.warnings[0].warning);
        CHECK(cook.out.warnings[0].code == AssetDiagnosticCode::UnsupportedSetting);
        CHECK(cook.out.warnings[0].asset == SystemCookId(ChannelLow));
        CHECK(logs.CountContaining(LogLevel::Warning, "not available yet") == 1);
        CHECK(!cook.out.sink.Bytes().IsEmpty());
    }
}

// handler·finalWritePhase가 enum 범위 밖이면 Error다.
TEST(PlumeChannelCook_OutOfRangeEnums) {
    {
        plume_compiler_test::PlumeCompilerTestLogs logs;
        LogInstallScope installed(logs.logs);
        ChannelCook cook;
        cook.Add("Value", "float");
        cook.Channel().handler = static_cast<PlumeChannelHandlerKind>(9);
        auto cooked = cook.Cook();
        REQUIRE(!cooked);
        CHECK(cooked.Error() == ErrorCode::CorruptData);
        CHECK(cook.out.failure.code == AssetDiagnosticCode::InvalidSetting);
        CHECK(logs.CountContaining(LogLevel::Error, "unknown handler kind") == 1);
    }

    {
        plume_compiler_test::PlumeCompilerTestLogs logs;
        LogInstallScope installed(logs.logs);
        ChannelCook cook;
        cook.Add("Value", "float");
        cook.Channel().finalWritePhase = static_cast<PlumeChannelWritePhase>(5);
        auto cooked = cook.Cook();
        REQUIRE(!cooked);
        CHECK(cooked.Error() == ErrorCode::CorruptData);
        CHECK(logs.CountContaining(LogLevel::Error, "unknown final write phase") == 1);
    }
}

// 대표 에셋이 채널이 아니면 TypeMismatch다.
TEST(PlumeChannelCook_NotAChannel) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    SystemCookShape shape;
    scene.Build(shape);
    SystemCookOut out(scene.env.allocator);
    CookContext context = scene.Context(out, nullptr, ObjectHandle{}, AssetId{});
    PlumeChannelCookProcessor processor;
    auto cooked = processor.Cook(context);
    REQUIRE(!cooked);
    CHECK(cooked.Error() == ErrorCode::TypeMismatch);
    CHECK(out.failure.code == AssetDiagnosticCode::TypeMismatch);
}

} // namespace rocks::plume_channel_cook_test
