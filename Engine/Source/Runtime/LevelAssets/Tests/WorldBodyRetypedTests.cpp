#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssets/LevelBody.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Platform/Fatal.h>
#include <Serialization/Archive.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>
#include <string.h>

// 형이 바뀐 저장 필드의 본문 해석 원인 로그 시험이다(Docs/Design/ScriptRuntime/39-EI6f3c.ko.md
// 32.131절 c2-D9): Reject 본문 해석(쿠킹·LP7 사본·게임)이 형이 바뀐 필드로 실패하면 TypeMismatch와
// 함께 어느 형의 어느 필드인지 Error 한 줄을 남긴다. 형 바꿈은 저장 본문의 int 필드 wire tag를 같은
// 폭의 F64로 바꿔 만든다(스키마는 그대로 int — 지금 형과 저장 wire가 다르다).
using namespace rocks;
using world_fixture::SaveActor;
namespace world_body_retyped_tests_file {

namespace {

// 형이 바뀐 필드 원인 Error를 센다(Manual 모드 LogSystem에 붙여 Pump로 받는다). 안내는 할 수
// 있는 동작(옛 형으로 되돌림)이다(c2-D11 b).
class RetypedLogCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Error &&
            Contains(event.message, "changed type (stored wire") &&
            Contains(event.message, "; restore the old field type to load it")) {
            ++causes;
        }

        return Result<void>::Success();
    }

    static bool Contains(StringView text, const char* needle) noexcept {
        const usize length = strlen(needle);
        for (usize start = 0; start + length <= text.ByteCount(); ++start) {
            if (memcmp(text.Data() + start, needle, length) == 0) {
                return true;
            }
        }

        return false;
    }

    uint32 causes = 0;
};

// 진단을 받는 LogSystem이다(World보다 먼저 만들고 나중에 지운다).
struct RetypedLogCapture {
    RetypedLogCapture() noexcept : logs(allocator, Config()) {
        started = logs.Start().IsOk() && logs.AddSink(counter).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    RetypedLogCounter counter;
    SystemAllocator allocator;
    LogSystem logs;
    bool started = false;
};

// 시험 타입을 등록한 World 하나다.
struct RetypedWorld {
    explicit RetypedWorld(uint64 context) noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     RegisterLevelAssetsTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "WorldBodyRetyped";
        desc.context = {0x575254ull, context};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }

        ready = registered && world.Get() != nullptr && world->Initialize().IsOk();
    }

    ~RetypedWorld() {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    bool ready = false;
    UniquePtr<World> world;
};

// 저장 Record 필드 머리(FieldId 16 byte 뒤 u32 wire tag)에서 wire tag가 있는 위치다.
constexpr usize RetypedFieldIdBytes = 16;
// SaveActor::score의 저장 값이다(기본값 0과 달라 본문에 남는다).
constexpr int32 StoredScore = 7;

// SaveActor 필드 이름의 FieldId다(없으면 Fatal — 고정 fixture).
Guid SaveActorField(StringView name) noexcept {
    for (const FieldSchema& field : TypeOf<SaveActor>().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    platform::Fatal("fixture field missing");
}

// bytes에서 pattern이 놓인 유일한 위치다(없거나 여럿이면 bytes.Size()).
usize FindOnce(Span<const uint8> bytes, Span<const uint8> pattern) noexcept {
    usize found = bytes.Size();
    for (usize start = 0; start + pattern.Size() <= bytes.Size(); ++start) {
        if (memcmp(bytes.Data() + start, pattern.Data(), pattern.Size()) == 0) {
            if (found != bytes.Size()) {
                return bytes.Size();
            }

            found = start;
        }
    }

    return found;
}

} // namespace

// 저장 int 필드(I64)를 F64로 바꾼 본문의 Reject 해석은 TypeMismatch이고 원인 Error 한 줄을 남긴다.
TEST(WorldBody_RetypedFieldLogsCause) {
    RetypedLogCapture capture;
    REQUIRE(capture.started);
    LogInstallScope installed(capture.logs);
    RetypedWorld source(1);
    REQUIRE(source.ready);
    auto level = source.world->CreateLevel("Retyped");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    auto actor = source.world->SpawnActor<SaveActor>(params);
    REQUIRE(actor);
    {
        ObjectRegistry& registry = source.world->Objects();
        auto borrowed = registry.ResolveForWrite<SaveActor>(source.world->Access(), actor.Value());
        REQUIRE(borrowed);
        auto pointer = borrowed.Value().Get();
        REQUIRE(pointer);
        pointer.Value()->score = StoredScore;
    }

    LevelBodyEncodeResult body(source.allocator);
    REQUIRE(EncodeLevelBody(source.allocator, source.world->Objects(), source.types,
                            source.world->Access(), level.Value(), LevelSaveConfig::Editor, body));

    ArchiveWriter id(source.allocator);
    REQUIRE(id.WriteGuid(SaveActorField("score")));
    const usize at = FindOnce(body.bytes.View(), id.View());
    REQUIRE(at + RetypedFieldIdBytes + sizeof(uint32) <= body.bytes.Size());
    uint8* const wire = body.bytes.Data() + at + RetypedFieldIdBytes;
    REQUIRE(wire[0] == static_cast<uint8>(WireType::I64));
    REQUIRE(wire[1] == 0 && wire[2] == 0 && wire[3] == 0);
    wire[0] = static_cast<uint8>(WireType::F64);

    RetypedWorld target(2);
    REQUIRE(target.ready);
    WorldBodyLoadOptions options;
    options.configuration = ClassDefaultsConfiguration::Editor;
    auto stage = BeginLevelBody(
        target.allocator, target.world->Objects(), target.types, target.world->Access(),
        body.bytes.View(),
        WorldBodyTables{body.description.types.View(), body.description.subobjects.View()},
        options);
    REQUIRE(stage);
    CHECK(ValidateWorldBody(*stage.Value()).Error() == ErrorCode::TypeMismatch);
    capture.logs.Pump();
    CHECK(capture.counter.causes == 1);
}

} // namespace world_body_retyped_tests_file
