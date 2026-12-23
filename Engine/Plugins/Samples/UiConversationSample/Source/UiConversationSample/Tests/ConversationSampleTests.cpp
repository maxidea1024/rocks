#include "../../../../../../../Core/Source/Runtime/Config/Tests/ConfigTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Engine/Engine.h>
#include <EngineAudio/AudioEngineSettings.h>
#include <EngineAudio/SubtitleWorldSubsystem.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <UiConversationSample/ConversationScript.generated.h>
#include <UiConversationSample/SubtitleReel.h>
#include <UiConversationSample/UiConversationSample.module.generated.h>
#include <World/World.h>

// 대화 견본 플러그인 시험이다(Docs/Design/UiToolkit/53-Ut6Completion/53.09-Uh4Design.ko.md 53.9.6절
// UH4d): 대본 검사와 자막 목록의 순서·우선순위·종류. 화면 동작(드러내기·선택지·보내기)은 견본
// 에셋을 쓰는 UiConversationSampleTools 시험이 본다.
using namespace rocks;
namespace conversation_sample_tests_file {

using namespace rocks::conversation_sample;

namespace {

constexpr ContextId ConversationTestContext{0x434f4e5654455354ull, 1};
constexpr double ReelFrameSeconds = 1.0 / 60.0;
// 자막 목록(6초)이 다 지나고도 남는 프레임 수다.
constexpr uint32 ReelFrameLimit = 420;

// 자막 목록만 가진 World다.
struct ReelWorld {
    explicit ReelWorld(config::ConfigContext* settings = nullptr) noexcept : engine(allocator) {
        EngineConfig config;
        config.modules = &test::ProcessModules();
        config.fixedFrameDeltaSeconds = ReelFrameSeconds;
        config.settings = settings;
        if (!engine.Initialize(config)) {
            return;
        }

        initialized = true;
        types[0] = SubtitleWorldSubsystem::Type();
        WorldCreateDesc desc;
        desc.name = "SubtitleReelTest";
        desc.subsystems = Span<const WorldSubsystemType>(types, 1);
        desc.kind = WorldKind::Game;
        desc.beginPlay = true;
        auto world = engine.CreateWorld(desc);
        subtitles = world ? world.Value()->GetSubsystem<SubtitleWorldSubsystem>() : nullptr;
    }

    ~ReelWorld() {
        if (initialized) {
            (void)engine.Shutdown();
        }
    }

    SystemAllocator allocator;
    Engine engine;
    WorldSubsystemType types[1];
    bool initialized = false;
    SubtitleWorldSubsystem* subtitles = nullptr;
};

} // namespace

TEST(UiConversationSample_ScriptValidation) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(generated::UiConversationSample::RegisterModuleTypes(modules));
    ObjectRegistry objects(allocator, types, ConversationTestContext);
    const ObjectAccessContext access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto made =
        objects.NewObject<ConversationScript>(access, GeneratedType<ConversationScript>::Id());
    REQUIRE(made);
    auto borrow = objects.ResolveForWrite<ConversationScript>(access, made.Value().Handle());
    REQUIRE(borrow);
    ConversationScript& script = *borrow.Value().Get().Value();
    CHECK(script.Validate().Error() == ErrorCode::InvalidArgument);

    // 자기 자신으로 돌아가는 대사도 된다(반복 대화).
    REQUIRE(script.lines.TryPushBack(ConversationLine(allocator)));
    CHECK(script.Validate());
    script.lines[0].next = 0;
    CHECK(script.Validate());
    script.lines[0].next = 1;
    CHECK(script.Validate().Error() == ErrorCode::InvalidArgument);
    script.lines[0].next = -2;
    CHECK(script.Validate().Error() == ErrorCode::InvalidArgument);

    script.lines[0].next = ConversationScriptEnd;
    ConversationChoice choice;
    choice.next = 5;
    REQUIRE(script.lines[0].choices.TryPushBack(Move(choice)));
    CHECK(script.Validate().Error() == ErrorCode::InvalidArgument);
    script.lines[0].choices[0].next = 0;
    CHECK(script.Validate());
}

// 이어지는 두 줄(0 → 1), 높은 우선순위에 밀리는 줄(2 → 3), 아예 뜨지 않는 5번, 다른 종류로 함께
// 보이는 4번을 프레임 시간으로만 본다.
TEST(UiConversationSample_SubtitleReelOrder) {
    ReelWorld scope;
    REQUIRE(scope.subtitles != nullptr);
    SubtitleReel reel;
    reel.Observe(*scope.subtitles);
    CHECK(!reel.IsFinished());

    REQUIRE(reel.Play(*scope.subtitles));
    CHECK(SubtitleReel::CueCount() == 6);
    uint32 seen[SubtitleReel::MaxCues] = {};
    usize count = 0;
    bool together = false;
    Optional<uint32> last;
    for (uint32 frame = 0; frame < ReelFrameLimit && !reel.IsFinished(); ++frame) {
        reel.Observe(*scope.subtitles);
        const Optional<uint32> line = reel.VisibleCue(SubtitleType::Subtitle);
        if (line && line != last) {
            REQUIRE(count < SubtitleReel::MaxCues);
            seen[count++] = *line;
        }

        last = line;
        together =
            together || (line == Optional<uint32>(3u) &&
                         reel.VisibleCue(SubtitleType::ClosedCaption) == Optional<uint32>(4u));
        REQUIRE(scope.engine.RunFrame());
    }

    CHECK(reel.IsFinished());
    REQUIRE(count == 4);
    for (uint32 index = 0; index < 4; ++index) {
        CHECK(seen[index] == index);
    }

    CHECK(together);
    CHECK(!reel.VisibleCue(SubtitleType::Subtitle));
}

// 다시 틀면 처음부터고, 멈추면 띄운 것과 미뤄 둔 것이 모두 사라진다. 다른 쪽이 띄운 자막은 이
// 목록의 것으로 세지 않고 지우지도 않는다.
TEST(UiConversationSample_SubtitleReelStopAndReplay) {
    ReelWorld scope;
    REQUIRE(scope.subtitles != nullptr);
    SubtitleValue other;
    other.text = Text::FromValue("Other");
    other.type = SubtitleType::AudioDescription;
    REQUIRE(scope.subtitles->Show(Move(other)));

    SubtitleReel reel;
    REQUIRE(reel.Play(*scope.subtitles));
    reel.Observe(*scope.subtitles);
    CHECK(reel.VisibleCue(SubtitleType::Subtitle) == Optional<uint32>(0u));
    CHECK(!reel.VisibleCue(SubtitleType::AudioDescription));
    REQUIRE(reel.Play(*scope.subtitles));
    CHECK(scope.subtitles->ActiveCount(SubtitleType::Subtitle) == 1);

    reel.Stop(*scope.subtitles);
    reel.Stop(*scope.subtitles);
    CHECK(scope.subtitles->ActiveCount(SubtitleType::Subtitle) == 0);
    for (uint32 frame = 0; frame < ReelFrameLimit; ++frame) {
        REQUIRE(scope.engine.RunFrame());
        REQUIRE(scope.subtitles->ActiveCount(SubtitleType::Subtitle) == 0);
        REQUIRE(scope.subtitles->ActiveCount(SubtitleType::ClosedCaption) == 0);
    }

    CHECK(scope.subtitles->ActiveCount(SubtitleType::AudioDescription) == 1);
    CHECK(!reel.IsFinished());
}

// 자막을 끈 설정에서는 틀지 못했다고 알린다.
TEST(UiConversationSample_SubtitleReelNeedsEnabledSubtitles) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    ReelWorld scope(&context);
    REQUIRE(scope.subtitles != nullptr);
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "audio.subtitles.enabled",
                                  "0"));
    REQUIRE(scope.engine.RunFrame());
    REQUIRE(scope.engine.RunFrame());
    SubtitleReel reel;
    CHECK(reel.Play(*scope.subtitles).Error() == ErrorCode::NotReady);
    reel.Observe(*scope.subtitles);
    CHECK(!reel.IsFinished());
}

} // namespace conversation_sample_tests_file
