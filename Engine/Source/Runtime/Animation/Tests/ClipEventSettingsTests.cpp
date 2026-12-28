#include "CompositionTestSupport.h"
#include "EventSettingsTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/NFailAllocator.h>

// 이벤트의 설정 시험이다(Docs/Design/AnimationComposition 8.8절, ACM12c): 깊은 복사, 할당 실패,
// 타입 등록을 붙잡는 것, 저장과 로드, 모르는 타입의 로드 실패.
using namespace rocks;
namespace clip_event_settings_tests_file {

using namespace rocks::composition_test;
using namespace rocks::event_settings_test;

namespace {

// 설정의 타입까지 등록한 에셋 환경이다.
struct SettingsEnv {
    SettingsEnv() noexcept {
        ready = env.Ready() && RegisterAnimationTypes(env.modules).IsOk() &&
                RegisterSettings(env.modules);
    }

    Name N(StringView text) noexcept {
        return Intern(env.names, text);
    }

    asset_test::AssetEnv env;
    bool ready = false;
};

} // namespace

// 사본은 원본과 떨어져 있다. 설정이 없는 이벤트는 사본도 비어 있다.
TEST(ClipEventSettings_CopyIsDeep) {
    SettingsEnv scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    const Name target = scene.N("Door");
    ClipEvent event;
    event.name = scene.N("Reach");
    event.time = 0.25f;
    event.duration = 0.5f;
    event.track = 2;
    REQUIRE(AddAim(scene.env.types, allocator, event, target));
    auto copy = CloneClipEvent(event, allocator);
    REQUIRE(copy);
    const ClipEvent& copied = copy.Value();
    CHECK(copied.name == event.name && copied.time == 0.25f && copied.duration == 0.5f &&
          copied.track == 2 && HasAim(copied.settings, target));
    CHECK(copied.settings.Data() != event.settings.Data());

    AimEventSettings& aim = *event.settings.Get<AimEventSettings>();
    aim.strength = 0.0f;
    REQUIRE(aim.note.TryAssign("changed"));
    CHECK(HasAim(copied.settings, target));
    event.settings.Reset();
    CHECK(HasAim(copied.settings, target));

    auto plain = CloneClipEvent(event, allocator);
    REQUIRE(plain);
    CHECK(plain.Value().settings.IsEmpty() && plain.Value().name == event.name);
}

// 여러 이벤트의 복사는 뒤에 덧붙인다.
TEST(ClipEventSettings_CopyEvents) {
    SettingsEnv scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    Array<ClipEvent> events(allocator);
    CHECK(!HasClipEventSettings(events.View()));
    for (const char* name : {"A", "B", "C"}) {
        ClipEvent event;
        event.name = scene.N(name);
        REQUIRE(events.TryPushBack(Move(event)));
    }

    CHECK(!HasClipEventSettings(events.View()));
    REQUIRE(AddAim(scene.env.types, allocator, events[1], scene.N("Door")));
    CHECK(HasClipEventSettings(events.View()));

    Array<ClipEvent> out(allocator);
    ClipEvent first;
    first.name = scene.N("First");
    REQUIRE(out.TryPushBack(Move(first)));
    REQUIRE(CopyClipEvents(events.View(), out));
    REQUIRE(out.Size() == 4);
    CHECK(out[0].name == scene.N("First") && out[1].name == scene.N("A") &&
          out[2].name == scene.N("B") && out[3].name == scene.N("C"));
    CHECK(out[1].settings.IsEmpty() && HasAim(out[2].settings, scene.N("Door")) &&
          out[3].settings.IsEmpty());
    REQUIRE(CopyClipEvents({}, out));
    CHECK(out.Size() == 4);
}

// 할당이 실패하면 오류를 돌려주고 원본은 그대로다.
TEST(ClipEventSettings_AllocationFailures) {
    constexpr uint32 MaxAttempts = 100;
    SettingsEnv scene;
    REQUIRE(scene.ready);
    const Name target = scene.N("Door");
    Array<ClipEvent> events(scene.env.allocator);
    ClipEvent event;
    REQUIRE(AddAim(scene.env.types, scene.env.allocator, event, target) &&
            events.TryPushBack(Move(event)));
    test::NFailAllocator failing(scene.env.allocator);
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= MaxAttempts; ++attempt) {
        failing.FailOnAttempt(attempt);
        const auto copy = CloneClipEvent(events[0], failing);
        failing.DisableFailure();
        CHECK(HasAim(events[0].settings, target));
        if (copy) {
            CHECK(HasAim(copy.Value().settings, target));
            break;
        }

        CHECK(copy.Error() == ErrorCode::OutOfMemory);
        ++failures;
    }

    // 값 블록과 문자열이다.
    CHECK(failures >= 2 && failures < MaxAttempts);

    failures = 0;
    for (uint32 attempt = 1; attempt <= MaxAttempts; ++attempt) {
        Array<ClipEvent> out(failing);
        failing.FailOnAttempt(attempt);
        const auto copied = CopyClipEvents(events.View(), out);
        failing.DisableFailure();
        if (copied) {
            CHECK(out.Size() == 1 && HasAim(out[0].settings, target));
            break;
        }

        CHECK(copied.Error() == ErrorCode::OutOfMemory && out.IsEmpty());
        ++failures;
    }

    // 목록의 자리가 하나 더 있다.
    CHECK(failures >= 3 && failures < MaxAttempts);
}

// 설정이 남아 있으면 그 타입을 등록 해제할 수 없다. 사본도 붙잡는다.
TEST(ClipEventSettings_HoldsTypeRegistration) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules).IsOk());
    ModuleRegistration plugin(env.types, env.allocator);
    REQUIRE(RegisterSettings(plugin));
    {
        Array<ClipEvent> copies(env.allocator);
        {
            Array<ClipEvent> events(env.allocator);
            ClipEvent event;
            REQUIRE(AddAim(env.types, env.allocator, event, Intern(env.names, "Door")) &&
                    events.TryPushBack(Move(event)) && CopyClipEvents(events.View(), copies));
            CHECK(plugin.Unregister().Error() == ErrorCode::Busy);
        }

        CHECK(plugin.Unregister().Error() == ErrorCode::Busy);
        CHECK(HasAim(copies[0].settings, Intern(env.names, "Door")));
    }

    CHECK(plugin.Unregister());
}

// 클립의 저장과 로드, 정렬이 설정을 이벤트와 함께 지킨다. 쿠킹 패키지에도 남는다.
TEST(ClipEventSettings_ClipRoundTrip) {
    for (const PackageKind kind : {PackageKind::Editor, PackageKind::Cooked}) {
        SettingsEnv scene;
        REQUIRE(scene.ready);
        asset_test::AssetEnv& env = scene.env;
        ObjectHandle package;
        const ObjectHandle handle = MakeClip(env, 0x620, kind, package);
        AnimationClip* clip = asset_test::Pointer<AnimationClip>(*env.source, handle);
        REQUIRE(clip != nullptr);
        ClipEvent late;
        late.name = scene.N("Late");
        late.time = 0.75f;
        ClipEvent early;
        early.name = scene.N("Early");
        early.time = 0.25f;
        REQUIRE(AddAim(env.types, env.source->ObjectAllocator(), late, scene.N("Door")) &&
                clip->events.TryPushBack(Move(late)) && clip->events.TryPushBack(Move(early)));
        SortClipEvents(*clip);
        REQUIRE(clip->events[0].name == scene.N("Early"));
        CHECK(clip->events[0].settings.IsEmpty() &&
              HasAim(clip->events[1].settings, scene.N("Door")));

        MemoryBulkSource bulk(env.allocator);
        LoadedClip loaded(env.allocator);
        REQUIRE(WriteAndLoad(env, package, kind, bulk, loaded));
        const AnimationClip* read = asset_test::Pointer<AnimationClip>(*env.target, loaded.clip);
        REQUIRE(read != nullptr && read->events.Size() == 2);
        CHECK(read->events[0].settings.IsEmpty() &&
              HasAim(read->events[1].settings, scene.N("Door")));
    }
}

// 설정의 타입이 등록되어 있지 않으면 컴포지션의 로드가 실패한다. 등록하면 같은 byte가 로드된다.
TEST(ClipEventSettings_UnknownTypeFailsLoad) {
    SettingsEnv writer;
    REQUIRE(writer.ready);
    CompositionScene scene(writer.env, *writer.env.source);
    REQUIRE(scene.ready && AddAim(writer.env.types, writer.env.source->ObjectAllocator(),
                                  scene.Value()->events[1], scene.N("Door")));
    const SceneAsset assets[] = {scene.skeleton, scene.swing, scene.recover, scene.curve,
                                 scene.composition};
    constexpr usize Count = 5;
    for (const bool registers : {false, true}) {
        asset_test::AssetEnv reader;
        REQUIRE(reader.Ready() && RegisterAnimationTypes(reader.modules).IsOk());
        REQUIRE(!registers || RegisterSettings(reader.modules));
        Allocator& allocator = reader.allocator;
        Array<uint8> files[Count] = {Array<uint8>(allocator), Array<uint8>(allocator),
                                     Array<uint8>(allocator), Array<uint8>(allocator),
                                     Array<uint8>(allocator)};
        for (usize at = 0; at < Count; ++at) {
            files[at] = asset_test::Write(allocator, *writer.env.source, assets[at].package,
                                          asset_test::EditorOptions());
            REQUIRE(!files[at].IsEmpty());
        }

        RootRef<Object> roots[Count];
        ObjectHandle handles[Count];
        const auto loaded = asset_test::LoadAll(reader, *reader.target, files, PackageKind::Editor,
                                                nullptr, roots, handles);
        CHECK(loaded.IsOk() == registers);
        if (!registers) {
            CHECK(loaded.Error() == ErrorCode::NotFound);
            continue;
        }

        REQUIRE(loaded);
        auto found =
            reader.target->FindObject(reader.target->OwnerAccess(), handles[Count - 1], {});
        REQUIRE(found);
        const AnimationComposition* composition =
            asset_test::Pointer<AnimationComposition>(*reader.target, found.Value());
        REQUIRE(composition != nullptr && composition->events.Size() == 2);
        CHECK(composition->events[0].settings.IsEmpty() &&
              HasAim(composition->events[1].settings, Intern(reader.names, "Door")));
    }
}

} // namespace clip_event_settings_tests_file
