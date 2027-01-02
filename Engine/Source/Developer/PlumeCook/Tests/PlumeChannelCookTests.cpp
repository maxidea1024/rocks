#include <Base/Compiler.h>

#include "PlumeSystemCookTestScene.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Core/Diagnostics/Log.h>
#include <Object/FieldCodecHooks.h>
#include <Object/ObjectRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <ObjectSerialization/Tests/GraphTestSupport.h>
#include <Plume/PlumeChannel.generated.h>
#include <Plume/PlumeChannel.h>
#include <PlumeCook/PlumeChannelCook.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <Serialization/Archive.h>
#include <Serialization/Record.h>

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

namespace {

// PUD522로 뺀 필드의 stable id다(Plume.rocksids.json — retired, 번호는 다시 쓰이지 않는다).
constexpr Guid RetiredVisibility{0xa2a3703d061c403bull, 0x9c09feeca109f48eull};
constexpr Guid RetiredMaxElementsPerFrame{0xaae3a02208424cb4ull, 0xbf786cdf96fb33bcull};

// 복원 진단에서 모르는 필드 id를 모은다.
class UnknownFields final : public FieldCodecHooks {
public:
    Result<void> Report(const FieldDiagnostic& diagnostic) noexcept override {
        if (diagnostic.kind == FieldDiagnosticKind::UnknownField && count < 4) {
            ids[count++] = diagnostic.field;
        }

        return Result<void>::Success();
    }

    bool Has(Guid id) const noexcept {
        for (usize index = 0; index < count; ++index) {
            if (ids[index] == id) {
                return true;
            }
        }

        return false;
    }

    Guid ids[4] = {};
    usize count = 0;
};

Result<void> AddField(Allocator& allocator, RecordBuilder& record, Guid id, WireType wire,
                      int64 value) noexcept {
    ArchiveWriter payload(allocator);
    Result<void> written = wire == WireType::Bool  ? payload.WriteBool(value != 0)
                           : wire == WireType::U32 ? payload.WriteU32(static_cast<uint32>(value))
                                                   : payload.WriteI64(value);
    if (!written) {
        return written;
    }

    return record.AddField(id, wire, payload.View());
}

} // namespace

// 옛 자산 판: PUD522 전의 채널 기록(visibility·maxElementsPerFrame이 있다)을 읽으면 뺀 두 필드는
// 모르는 필드 진단 뒤 건너뛰고, 남은 필드는 그대로 복원한다(12.14.4·12.14.12절 — UE도 지운
// UPROPERTY는 읽을 때 버린다).
TEST(PlumeChannelCook_OldAssetDropsRemovedFields) {
    ChannelCook cook;
    Allocator& allocator = cook.scene.env.allocator;
    const TypeSchema& schema = TypeOf<PlumeChannel>();
    RecordBuilder record(allocator, TypeIdOf<PlumeChannel>(), schema.version);
    Guid enforce{};
    Guid finalPhase{};
    for (const FieldSchema& field : schema.fields) {
        const StringView name(field.name.Data(), field.name.Size());
        if (name == "enforceTickGroupReadWriteOrder") {
            enforce = field.id;
        } else if (name == "finalWritePhase") {
            finalPhase = field.id;
        }
    }

    REQUIRE(enforce != Guid{});
    REQUIRE(finalPhase != Guid{});
    REQUIRE(AddField(allocator, record, enforce, WireType::Bool, 1));
    REQUIRE(AddField(allocator, record, RetiredVisibility, WireType::U32, 3));
    REQUIRE(AddField(allocator, record, RetiredMaxElementsPerFrame, WireType::I64, 64));
    REQUIRE(AddField(allocator, record, finalPhase, WireType::I64,
                     static_cast<int64>(PlumeChannelWritePhase::LateUpdate)));
    auto built = record.Build();
    REQUIRE(built);
    auto graph = test::graph::Single(allocator, TypeIdOf<PlumeChannel>(), built.Value().View());
    REQUIRE(graph);

    ObjectRegistry target(allocator, cook.scene.env.types, {0x7d02, 1});
    UnknownFields hooks;
    ObjectGraphLoadOptions options;
    options.hooks = &hooks;
    auto loaded = LoadObjectGraph(allocator, target, cook.scene.env.types, target.OwnerAccess(),
                                  graph.Value().View(), options);
    REQUIRE(loaded);
    CHECK(hooks.count == 2);
    CHECK(hooks.Has(RetiredVisibility));
    CHECK(hooks.Has(RetiredMaxElementsPerFrame));
    auto borrowed = target.Resolve<PlumeChannel>(target.OwnerAccess(), loaded.Value().Handle());
    REQUIRE(borrowed);
    auto channel = borrowed.Value().Get();
    REQUIRE(channel);
    CHECK(channel.Value()->enforceTickGroupReadWriteOrder);
    CHECK(channel.Value()->finalWritePhase == PlumeChannelWritePhase::LateUpdate);
    CHECK(channel.Value()->keepPreviousFrameData);
    CHECK(channel.Value()->variables.IsEmpty());

    // 같은 값의 채널은 쿠킹도 통과한다.
    cook.Channel().enforceTickGroupReadWriteOrder = true;
    cook.Channel().finalWritePhase = PlumeChannelWritePhase::LateUpdate;
    cook.Add("Value", "float");
    REQUIRE(cook.Cook());
    CHECK(cook.out.warnings.IsEmpty());
}

} // namespace rocks::plume_channel_cook_test
