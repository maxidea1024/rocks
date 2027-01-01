#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <LevelAssets/LevelBody.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <ReflectionTestFixtures/ClassWithoutSubobject.h>
#include <ReflectionTestFixtures/SubobjectFixture.generated.h>
#include <TestSupport/Test.h>
#include <string.h>

// 저장한 뒤 클래스에서 선언을 지운 선언 subobject의 본문 해석 시험이다(Docs/Design/Prefab/
// 39-VanishedSubobjects.ko.md 16.46.4절). 원래 클래스를 등록한 registry에서 저장하고, 선언을 뺀
// 클래스를 등록한 다른 registry에서 읽는다.
using namespace rocks;
using reflection_fixture::ClassWithoutSubobject;
using reflection_fixture::SubobjectOwner;
using reflection_fixture::SubobjectPart;
using reflection_fixture::SubobjectScenePart;
namespace world_body_vanished_subobject_tests_file {

namespace {

// 사라진 부분의 알림(Warning)을 센다.
class VanishedLogCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        notices += event.level == LogLevel::Warning && Contains(event.message, "no longer declares")
                       ? 1
                       : 0;
        emptied += event.level == LogLevel::Warning &&
                           Contains(event.message, "leaves required field root")
                       ? 1
                       : 0;
        unregistered += Contains(event.message, "is not registered") ? 1 : 0;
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

    uint32 notices = 0;
    uint32 emptied = 0;
    uint32 unregistered = 0;
};

struct VanishedLogCapture {
    VanishedLogCapture() noexcept : logs(allocator, Config()), installed(logs) {
        started = logs.Start().IsOk() && logs.AddSink(counter).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    VanishedLogCounter counter;
    SystemAllocator allocator;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

// 타입 registry와 객체 registry 한 벌이다.
struct Side {
    Side(Allocator& allocator, uint64 context) noexcept
        : types(allocator), objects(allocator, types, {0x5642, context}) {
    }

    ~Side() noexcept {
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(types.Shutdown());
    }

    TypeRegistry types;
    ObjectRegistry objects;
};

struct Scene {
    explicit Scene(Allocator& allocator) noexcept
        : allocator(allocator), source(allocator, 1), target(allocator, 2), body(allocator),
          description(allocator) {
    }

    // 원본 쪽에 모든 타입을 등록하고, 소유 객체 owners개를 baseline 기준으로 저장한다.
    // extraScene이면 첫 소유 객체에 선언되지 않은 SubobjectScenePart 하나를 더한다.
    bool Save(GraphBaseline baseline, usize owners, bool extraScene = false) noexcept {
        if (!GeneratedType<SubobjectPart>::Register(source.types) ||
            !GeneratedType<SubobjectScenePart>::Register(source.types) ||
            !GeneratedType<SubobjectOwner>::Register(source.types)) {
            return false;
        }

        const auto access = source.objects.OwnerAccess();
        Array<RootRef<Object>> held(allocator);
        Array<ObjectHandle> roots(allocator);
        for (usize index = 0; index < owners; ++index) {
            ConstructionContext transaction(source.objects, access);
            auto owner = transaction.Create<SubobjectOwner>(TypeIdOf<SubobjectOwner>());
            ObjectHandle parts[MaxClassSubobjects];
            if (!owner || !transaction.CreateDeclaredSubobjects(owner.Value(), parts)) {
                return false;
            }

            auto committed = transaction.Commit();
            if (!committed || !roots.TryPushBack(committed.Value().Handle()) ||
                !held.TryPushBack(Move(committed.Value()))) {
                return false;
            }
        }

        if (extraScene) {
            auto extra = source.objects.NewObject<SubobjectScenePart>(
                access, TypeIdOf<SubobjectScenePart>(), roots[0], "extra");
            auto owner = source.objects.ResolveForWrite<SubobjectOwner>(access, roots[0]);
            if (!extra || !owner ||
                !source.objects.AddReference(access, roots[0], owner.Value().Get().Value()->parts,
                                             extra.Value().Handle())) {
                return false;
            }
        }

        ObjectGraphSaveOptions options;
        options.baseline = baseline;
        options.writeNodeTable = true;
        options.externals = GraphExternalPolicy::Include;
        if (baseline == GraphBaseline::Cooked) {
            options.policy.excludedFlags = static_cast<uint32>(FieldFlags::EditorOnly);
        }

        options.limits = MakeLevelGraphLimits();
        auto saved = SaveObjectGraphSet(allocator, source.objects, access, roots.View(), options);
        if (!saved || !body.TryAppend(saved.Value().Bytes())) {
            return false;
        }

        return DescribeLevelBody(allocator, source.objects, source.types, access, body.View(),
                                 baseline == GraphBaseline::Editor
                                     ? ClassDefaultsConfiguration::Editor
                                     : ClassDefaultsConfiguration::Cooked,
                                 description)
            .IsOk();
    }

    WorldBodyTables Tables() const noexcept {
        return WorldBodyTables{description.types.View(), description.subobjects.View()};
    }

    Result<UniquePtr<WorldBodyStage>> Begin(const WorldBodyLoadOptions& options) noexcept {
        return BeginLevelBody(allocator, target.objects, target.types, target.objects.OwnerAccess(),
                              body.View(), Tables(), options);
    }

    // 검증한 stage의 root를 모두 만들어 첫 소유 객체의 parts 수를 돌려준다(실패면 -1).
    int32 CommitAll(WorldBodyStage& stage) noexcept {
        Array<uint32> roots(allocator);
        for (usize node = 0; node < stage.NodeCount(); ++node) {
            auto summary = stage.NodeSummary(node);
            if (!summary ||
                (summary.Value().outer == 0 && !roots.TryPushBack(static_cast<uint32>(node)))) {
                return -1;
            }
        }

        Array<RootRef<Object>> held(allocator);
        if (!held.TryResize(roots.Size())) {
            return -1;
        }

        ConstructionContext transaction(target.objects, target.objects.OwnerAccess());
        if (!CommitWorldBody(stage, transaction, roots.View(), held.View(), {})) {
            return -1;
        }

        auto owner =
            target.objects.Resolve<SubobjectOwner>(target.objects.OwnerAccess(), held[0].Handle());
        return owner ? static_cast<int32>(owner.Value().Get().Value()->parts.Size()) : -1;
    }

    Allocator& allocator;
    Side source;
    Side target;
    Array<uint8> body;
    WorldBodyDescription description;
};

WorldBodyLoadOptions EditorOptions(AssetDiagnosticCode& code) noexcept {
    WorldBodyLoadOptions options;
    options.configuration = ClassDefaultsConfiguration::Editor;
    options.diagnostic = &code;
    return options;
}

// SubobjectOwner에서 장면 부분 둘(body·arm)을 지워 대상 쪽에 등록한다. withSceneType이 거짓이면 그
// Component 타입도 등록하지 않는다(타입까지 지운 경우).
bool RegisterWithoutSceneParts(Scene& scene, bool withSceneType,
                               bool requireRoot = false) noexcept {
    ClassWithoutSubobject changed(scene.allocator);
    if (!changed.Begin<SubobjectOwner>() || !changed.Remove("arm") || !changed.Remove("body") ||
        (requireRoot && !changed.Require("root"))) {
        return false;
    }

    changed.DropDefaultsHook();
    return GeneratedType<SubobjectPart>::Register(scene.target.types).IsOk() &&
           (!withSceneType ||
            GeneratedType<SubobjectScenePart>::Register(scene.target.types).IsOk()) &&
           scene.target.types.Register(changed.Schema(), changed.Ops()).IsOk();
}

} // namespace

// 편집 읽기는 선언이 사라진 부분 없이 열고, 읽기 전용이 아니며, 소유 클래스마다 한 번 알린다.
TEST(WorldBodyVanished_EditorOpensWithoutThem) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Save(GraphBaseline::Editor, 2));
        REQUIRE(RegisterWithoutSceneParts(scene, true));
        VanishedLogCapture capture;
        REQUIRE(capture.started);
        AssetDiagnosticCode code = AssetDiagnosticCode::None;
        auto stage = scene.Begin(EditorOptions(code));
        REQUIRE(stage);
        REQUIRE(ValidateWorldBody(*stage.Value()));
        CHECK(code == AssetDiagnosticCode::None);
        // 소유 객체 둘에서 둘씩이다.
        const Span<const uint32> vanished = stage.Value()->VanishedNodes();
        REQUIRE(vanished.Size() == 4);
        for (const uint32 node : vanished) {
            auto summary = stage.Value()->NodeSummary(node);
            REQUIRE(summary);
            CHECK(summary.Value().vanished && summary.Value().removed && summary.Value().skipped);
        }

        CHECK(stage.Value()->SkippedNodes() == 0 && stage.Value()->SkippedTypes().IsEmpty());
        CHECK(!stage.Value()->ReadOnly());
        CHECK(scene.CommitAll(*stage.Value()) == 1);
        capture.logs.Pump();
        CHECK(capture.counter.notices == 1);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 사라진 부분을 가리키던 필수 필드는 비지만 본문은 열리고, 객체마다 그 필드를 알린다.
TEST(WorldBodyVanished_EmptiedRequiredFieldIsNoted) {
    SystemAllocator allocator;
    for (const bool required : {false, true}) {
        Scene scene(allocator);
        REQUIRE(scene.Save(GraphBaseline::Editor, 2));
        REQUIRE(RegisterWithoutSceneParts(scene, true, required));
        VanishedLogCapture capture;
        REQUIRE(capture.started);
        AssetDiagnosticCode code = AssetDiagnosticCode::None;
        WorldBodyLoadOptions options = EditorOptions(code);
        // 레벨 편집 열기와 같다(진단을 받을 hook이 있어야 필수 필드를 본다).
        options.skipUnknownTypes = true;
        auto stage = scene.Begin(options);
        REQUIRE(stage);
        REQUIRE(ValidateWorldBody(*stage.Value()));
        CHECK(scene.CommitAll(*stage.Value()) == 1);
        CHECK(!stage.Value()->ReadOnly());
        capture.logs.Pump();
        // 소유 객체마다 한 번이다.
        CHECK(capture.counter.emptied == (required ? 2u : 0u));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 쿠킹 본문은 손상이 아니라 다시 쿠킹할 본문으로 거부한다.
TEST(WorldBodyVanished_CookedNeedsRecook) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Save(GraphBaseline::Cooked, 1));
        REQUIRE(RegisterWithoutSceneParts(scene, true));
        AssetDiagnosticCode code = AssetDiagnosticCode::None;
        WorldBodyLoadOptions options;
        options.configuration = ClassDefaultsConfiguration::Cooked;
        options.diagnostic = &code;
        auto stage = scene.Begin(options);
        CHECK(!stage && stage.Error() == ErrorCode::Unsupported);
        CHECK(code == AssetDiagnosticCode::UnsupportedVersion);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// Component 타입까지 지웠고 그 타입을 사라진 부분만 쓰면, 모르는 타입으로 세지 않고 열린다.
TEST(WorldBodyVanished_UnregisteredTypeOfVanishedParts) {
    SystemAllocator allocator;
    for (usize pass = 0; pass < 2; ++pass) {
        Scene scene(allocator);
        REQUIRE(scene.Save(GraphBaseline::Editor, 1));
        REQUIRE(RegisterWithoutSceneParts(scene, false));
        VanishedLogCapture capture;
        REQUIRE(capture.started);
        AssetDiagnosticCode code = AssetDiagnosticCode::None;
        WorldBodyLoadOptions options = EditorOptions(code);
        options.skipUnknownTypes = pass == 1;
        auto stage = scene.Begin(options);
        REQUIRE(stage);
        REQUIRE(ValidateWorldBody(*stage.Value()));
        CHECK(stage.Value()->VanishedNodes().Size() == 2);
        CHECK(stage.Value()->SkippedNodes() == 0 && stage.Value()->SkippedTypes().IsEmpty());
        CHECK(scene.CommitAll(*stage.Value()) == 1);
        capture.logs.Pump();
        CHECK(capture.counter.notices == 1 && capture.counter.unregistered == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 그 타입을 다른 객체도 쓰면 사라진 부분이 있어도 모르는 타입 규칙 그대로다.
TEST(WorldBodyVanished_UnregisteredTypeStillUsed) {
    SystemAllocator allocator;
    for (usize pass = 0; pass < 2; ++pass) {
        Scene scene(allocator);
        REQUIRE(scene.Save(GraphBaseline::Editor, 1, true));
        REQUIRE(RegisterWithoutSceneParts(scene, false));
        VanishedLogCapture capture;
        REQUIRE(capture.started);
        AssetDiagnosticCode code = AssetDiagnosticCode::None;
        WorldBodyLoadOptions options = EditorOptions(code);
        options.skipUnknownTypes = pass == 1;
        auto stage = scene.Begin(options);
        REQUIRE(stage);
        auto valid = ValidateWorldBody(*stage.Value());
        if (pass == 0) {
            CHECK(!valid && valid.Error() == ErrorCode::NotFound);
        } else {
            REQUIRE(valid);
            CHECK(stage.Value()->VanishedNodes().Size() == 2);
            CHECK(stage.Value()->SkippedNodes() == 1);
            REQUIRE(stage.Value()->SkippedTypes().Size() == 1);
            CHECK(stage.Value()->SkippedTypes()[0] == TypeIdOf<SubobjectScenePart>());
        }

        capture.logs.Pump();
        CHECK(capture.counter.unregistered == 1);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 노드는 있는데 표에 행이 없으면 클래스가 바뀐 것이 아니라 손상이다.
TEST(WorldBodyVanished_MissingRowIsCorrupt) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Save(GraphBaseline::Editor, 1));
        REQUIRE(RegisterWithoutSceneParts(scene, true));
        // plain 행만 남긴다. 사라진 둘의 행은 없다.
        const Guid plain = GeneratedType<SubobjectOwner>::Schema().subobjects[2].id;
        for (usize index = scene.description.subobjects.Size(); index > 0; --index) {
            if (scene.description.subobjects[index - 1].subobject != plain) {
                REQUIRE(scene.description.subobjects.TryRemoveAt(index - 1));
            }
        }

        REQUIRE(scene.description.subobjects.Size() == 1);
        AssetDiagnosticCode code = AssetDiagnosticCode::None;
        auto stage = scene.Begin(EditorOptions(code));
        REQUIRE(stage);
        auto valid = ValidateWorldBody(*stage.Value());
        CHECK(!valid && valid.Error() == ErrorCode::CorruptData);
        CHECK(code == AssetDiagnosticCode::CorruptPackage);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 같은 모양의 선언을 지우고 새로 더하면(SubobjectGuid만 다르다) 클래스 지문이 달라져 다시 쿠킹된다.
TEST(WorldBodyVanished_FingerprintCarriesIdentity) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Save(GraphBaseline::Editor, 1));
        ClassWithoutSubobject changed(allocator);
        REQUIRE(changed.Begin<SubobjectOwner>());
        REQUIRE(changed.ReplaceId("plain", Guid{0x7a1, 0x5eed}));
        REQUIRE(GeneratedType<SubobjectPart>::Register(scene.target.types));
        REQUIRE(GeneratedType<SubobjectScenePart>::Register(scene.target.types));
        REQUIRE(scene.target.types.Register(changed.Schema(), changed.Ops()));
        WorldTypeFingerprint before(allocator);
        WorldTypeFingerprint after(allocator);
        REQUIRE(WorldTypeFingerprints(allocator, scene.source.types, TypeIdOf<SubobjectOwner>(),
                                      ClassDefaultsConfiguration::Cooked, before));
        REQUIRE(WorldTypeFingerprints(allocator, scene.target.types, TypeIdOf<SubobjectOwner>(),
                                      ClassDefaultsConfiguration::Cooked, after));
        REQUIRE(before.subobjects.Size() == 3 && after.subobjects.Size() == 3);
        CHECK(before.subobjects[0] == after.subobjects[0]);
        CHECK(before.subobjects[1] == after.subobjects[1]);
        CHECK(before.subobjects[2] != after.subobjects[2]);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace world_body_vanished_subobject_tests_file
