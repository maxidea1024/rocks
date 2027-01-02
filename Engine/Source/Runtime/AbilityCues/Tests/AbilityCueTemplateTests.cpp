#include "AbilityCueTestSupport.h"

#include <AbilitiesTestFixtures/TestCueActor.generated.h>
#include <AbilitiesTestFixtures/TestCueActor.h>
#include <AbilityCues/AbilityCueActor.generated.h>
#include <AbilityCues/AbilityCueActor.h>
#include <AbilityCues/AbilityCueIssue.h>
#include <AbilityCues/AbilityCueTemplate.h>
#include <AbilityCues/CameraShakeCueElement.generated.h>
#include <AbilityCues/CameraShakeCueElement.h>
#include <AbilityCues/CueActorSettings.h>
#include <AbilityCues/EffectCueElement.generated.h>
#include <AbilityCues/EffectCueElement.h>
#include <AbilityCues/HapticCueElement.generated.h>
#include <AbilityCues/HapticCueElement.h>
#include <AbilityCues/SoundCueElement.generated.h>
#include <AbilityCues/SoundCueElement.h>
#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>

// 연출 에셋의 실행 사본과 검사의 시험이다(Docs/Design/Abilities 8.4–8.5절).
namespace rocks::test {
namespace {
namespace ability_cue_template_tests_file {

using ability_test::CueScene;
using Kind = AbilityCueIssue::Kind;
using platform::PlatformMath;

struct Made {
    explicit Made(Allocator& allocator) noexcept : issues(allocator) {
    }

    // 잘못이 kind 하나뿐이고 그 자리가 (list, element)인지다.
    bool Only(Kind kind, Optional<AbilityCueList> list = {}, uint32 element = 0) const noexcept {
        return error == ErrorCode::None && !cue && issues.Size() == 1 && issues[0].kind == kind &&
               issues[0].list == list && issues[0].element == element;
    }

    // 첫 항목이 problem 하나로 스스로 거절했는지다.
    bool Rejected(AbilityCueList list, StringView problem) const noexcept {
        return Only(Kind::ElementRejected, list) && StringView(issues[0].problem) == problem;
    }

    SharedPtr<const AbilityCueTemplate> cue;
    ErrorCode error = ErrorCode::None;
    Array<AbilityCueIssue> issues;
};

Made Make(CueScene& scene, ObjectHandle cue) noexcept {
    Made out(scene.env.allocator);
    auto made = MakeAbilityCueTemplate(scene.assets, scene.access, cue, scene.dictionary,
                                       scene.memory, out.issues);
    if (made) {
        out.cue = Move(made.Value());
    } else {
        out.error = made.Error();
    }

    return out;
}

TEST(AbilityCueTemplate_ReadsAnEmptyCue) {
    CueScene scene;
    const ObjectHandle cue = scene.Cue("Team");
    const Made made = Make(scene, cue);
    REQUIRE(made.cue && made.issues.IsEmpty());
    const AbilityCueTemplate& read = *made.cue;
    CHECK(read.asset == scene.EditCue(cue).Id() && !read.asset.IsNull());
    CHECK(read.tag == scene.dictionary.Find("Team") && !read.callParent);
    CHECK(read.condition.viewer == CueViewer::Everyone &&
          read.condition.viewerSource == CueViewerSource::Instigator &&
          read.condition.chance == 1.0f);
    CHECK(read.condition.AllowsSurface(0) && read.condition.AllowsSurface(62) &&
          read.condition.targetTags.IsEmpty());
    CHECK(read.placement.socket.IsEmpty() && read.placement.attach == CueAttach::None &&
          !read.placement.rotation);
    // 크기는 대상을 따르지 않는 것이 기본이다.
    REQUIRE(read.placement.scale);
    CHECK((read.placement.scale.Value() - Vec3d::One()).Length() == 0.0);
    for (const Array<CueElementTemplate>& list : read.lists) {
        CHECK(list.IsEmpty());
    }
}

TEST(AbilityCueTemplate_ReadsEveryField) {
    CueScene scene;
    const ObjectHandle cue = scene.Cue("Ability.Dash");
    AbilityCue& data = scene.EditCue(cue);
    data.callParent = true;
    data.condition.viewer = CueViewer::LocallyControlled;
    data.condition.viewerSource = CueViewerSource::Target;
    data.condition.chance = 0.25f;
    REQUIRE(data.condition.allowedSurfaces.TryPushBack(uint8{3}) &&
            data.condition.allowedSurfaces.TryPushBack(uint8{62}) &&
            data.condition.rejectedSurfaces.TryPushBack(uint8{62}));
    scene.AddTag(data.condition.targetTags.required, "Team");
    data.placement.socket = scene.Text("hand_r");
    data.placement.attach = CueAttach::Target;
    data.placement.overrideRotation = true;
    data.placement.rotation = Rotator<double>{0.0, 90.0, 0.0};
    data.placement.scale = Vec3d{2.0, 3.0, 4.0};

    const Made made = Make(scene, cue);
    REQUIRE(made.cue);
    const AbilityCueTemplate& read = *made.cue;
    CHECK(read.tag == scene.dictionary.Find("Ability.Dash") && read.callParent);
    const CueConditionTemplate& condition = read.condition;
    CHECK(condition.viewer == CueViewer::LocallyControlled &&
          condition.viewerSource == CueViewerSource::Target && condition.chance == 0.25f);
    CHECK(condition.AllowsSurface(3));
    // 거절이 허용을 이긴다.
    CHECK(!condition.AllowsSurface(62) && !condition.AllowsSurface(0));
    CHECK(!condition.targetTags.IsEmpty());
    CHECK(read.placement.socket.View() == "hand_r" && read.placement.attach == CueAttach::Target);
    REQUIRE(read.placement.rotation && read.placement.scale);
    const Quatd expected = data.placement.rotation.ToQuaternion();
    const Quatd& turned = read.placement.rotation.Value();
    CHECK(turned.x == expected.x && turned.y == expected.y && turned.z == expected.z &&
          turned.w == expected.w);
    const Vec3d& scale = read.placement.scale.Value();
    CHECK(scale.x == 2.0 && scale.y == 3.0 && scale.z == 4.0);
}

// 끈 회전과 크기는 값이 있어도 읽지 않는다.
TEST(AbilityCueTemplate_IgnoresValuesThatAreOff) {
    CueScene scene;
    const ObjectHandle cue = scene.Cue("Team");
    AbilityCue& data = scene.EditCue(cue);
    data.placement.rotation = Rotator<double>{PlatformMath::QuietNaN<double>(), 0.0, 0.0};
    data.placement.scale = Vec3d{PlatformMath::QuietNaN<double>(), 1.0, 1.0};
    data.placement.overrideScale = false;
    abilities_fixture::TestCueElement& element = scene.AddElement(cue, AbilityCueList::Executed);
    element.condition.chance = 2.0f;
    element.placement.scale = data.placement.scale;

    const Made made = Make(scene, cue);
    REQUIRE(made.cue);
    CHECK(!made.cue->placement.rotation && !made.cue->placement.scale);
    const Array<CueElementTemplate>& read = made.cue->List(AbilityCueList::Executed);
    REQUIRE(read.Size() == 1);
    CHECK(!read[0].condition && !read[0].placement && read[0].runtime);
}

// 목록마다 항목이 순서대로 들고, 항목이 정한 조건과 자리는 그 항목에만 있다.
TEST(AbilityCueTemplate_ReadsTheElements) {
    CueScene scene;
    const ObjectHandle cue = scene.Cue("Team");
    (void)scene.AddElement(cue, AbilityCueList::Started);
    scene.AddElement(cue, AbilityCueList::Loop).endless = true;
    abilities_fixture::TestCueElement& second = scene.AddElement(cue, AbilityCueList::Loop);
    second.overrideCondition = true;
    second.condition.chance = 0.5f;
    abilities_fixture::TestCueElement& third = scene.AddElement(cue, AbilityCueList::Loop);
    third.overridePlacement = true;
    third.placement.socket = scene.Text("head");
    (void)scene.AddElement(cue, AbilityCueList::Removed);

    const Made made = Make(scene, cue);
    REQUIRE(made.cue);
    const AbilityCueTemplate& read = *made.cue;
    CHECK(read.List(AbilityCueList::Started).Size() == 1 &&
          read.List(AbilityCueList::Executed).IsEmpty() &&
          read.List(AbilityCueList::Removed).Size() == 1);
    const Array<CueElementTemplate>& loop = read.List(AbilityCueList::Loop);
    REQUIRE(loop.Size() == 3);
    CHECK(!loop[0].condition && !loop[0].placement);
    REQUIRE(loop[1].condition && !loop[1].placement);
    CHECK(loop[1].condition.Value().chance == 0.5f);
    REQUIRE(!loop[2].condition && loop[2].placement);
    CHECK(loop[2].placement.Value().socket.View() == "head");
    for (const CueElementTemplate& element : loop) {
        CHECK(element.runtime);
    }
}

TEST(AbilityCueTemplate_TagMustBeKnown) {
    CueScene scene;
    const ObjectHandle cue = scene.Cue({});
    CHECK(Make(scene, cue).Only(Kind::MissingTag));
    scene.EditCue(cue).tag = tags::Tag{Guid{1, 2}};
    CHECK(Make(scene, cue).Only(Kind::UnknownTag));
    scene.EditCue(cue).tag = scene.Tag("Team");
    CHECK(Make(scene, cue).cue);
}

TEST(AbilityCueTemplate_ChecksTheCondition) {
    CueScene scene;
    const ObjectHandle cue = scene.Cue("Team");
    CueCondition& condition = scene.EditCue(cue).condition;
    for (const float chance : {-0.01f, 1.01f, PlatformMath::QuietNaN<float>()}) {
        condition.chance = chance;
        CHECK(Make(scene, cue).Only(Kind::BadChance));
    }

    condition.chance = 0.0f;
    CHECK(Make(scene, cue).cue);

    REQUIRE(condition.allowedSurfaces.TryPushBack(uint8{63}));
    CHECK(Make(scene, cue).Only(Kind::BadSurface));
    condition.allowedSurfaces.Clear();
    REQUIRE(condition.rejectedSurfaces.TryPushBack(uint8{255}));
    CHECK(Make(scene, cue).Only(Kind::BadSurface));
    condition.rejectedSurfaces.Clear();

    REQUIRE(condition.targetTags.ignored.tags.TryPushBack(tags::Tag{Guid{1, 2}}));
    CHECK(Make(scene, cue).Only(Kind::UnknownConditionTag));
    condition.targetTags.ignored.tags.Clear();
    // 식 없이 태그만 있는 질의다.
    REQUIRE(condition.targetTags.query.tags.TryPushBack(scene.Tag("Team")));
    CHECK(Make(scene, cue).Only(Kind::MalformedTagQuery));
}

TEST(AbilityCueTemplate_ChecksThePlacement) {
    CueScene scene;
    const ObjectHandle cue = scene.Cue("Team");
    CuePlacement& placement = scene.EditCue(cue).placement;
    placement.rotation = Rotator<double>{0.0, PlatformMath::Infinity<double>(), 0.0};
    placement.overrideRotation = true;
    CHECK(Make(scene, cue).Only(Kind::BadPlacement));
    placement.overrideRotation = false;
    placement.scale = Vec3d{1.0, 1.0, PlatformMath::QuietNaN<double>()};
    CHECK(Make(scene, cue).Only(Kind::BadPlacement));
    placement.scale = Vec3d{1.0, 1.0, 1.0};
    CHECK(Make(scene, cue).cue);
}

TEST(AbilityCueTemplate_ChecksTheActor) {
    CueScene scene;
    const ObjectHandle cue = scene.Cue("Team");
    CueActorSettings& actor = scene.EditCue(cue).actor;
    // 클래스가 비면 나머지는 보지 않는다.
    actor.preallocated = CueActorSettings::MaxPreallocated + 1;
    CHECK(Make(scene, cue).cue);

    const auto fixture = ClassRef<AbilityCueActor>::Of<abilities_fixture::TestCueActor>();
    actor.type = fixture;
    CHECK(Make(scene, cue).Only(Kind::TooManyPreallocated));
    actor.preallocated = CueActorSettings::MaxPreallocated;
    CHECK(actor.createsOnExecuted);
    actor.createsOnExecuted = false;
    actor.perInstigator = true;
    actor.repeatsActive = false;
    actor.finishDelayMs = CueActorSettings::MaxTimeMs;
    actor.executedLifeMs = 0.0f;
    const Made made = Make(scene, cue);
    REQUIRE(made.cue);
    const CueActorSettings& read = made.cue->actor;
    CHECK(read.type == fixture && read.perInstigator && !read.perSourceObject &&
          read.repeatsStarted && !read.repeatsActive && !read.finishesItself &&
          !read.createsOnExecuted);
    CHECK(read.finishDelayMs == CueActorSettings::MaxTimeMs && read.executedLifeMs == 0.0f &&
          read.preallocated == CueActorSettings::MaxPreallocated);

    for (const float bad :
         {-1.0f, CueActorSettings::MaxTimeMs + 1.0f, PlatformMath::QuietNaN<float>()}) {
        actor.finishDelayMs = bad;
        CHECK(Make(scene, cue).Only(Kind::BadActorTime));
        actor.finishDelayMs = 0.0f;
        actor.executedLifeMs = bad;
        CHECK(Make(scene, cue).Only(Kind::BadActorTime));
        actor.executedLifeMs = 0.0f;
    }

    actor.type = ClassRef<AbilityCueActor>(TypeIdOf<AbilityCueActor>());
    CHECK(Make(scene, cue).Only(Kind::AbstractActorClass));
    actor.type = ClassRef<AbilityCueActor>(TypeIdOf<AbilityCue>());
    CHECK(Make(scene, cue).Only(Kind::NotACueActor));
    actor.type = ClassRef<AbilityCueActor>(TypeId{Guid{1, 2}});
    CHECK(Make(scene, cue).Only(Kind::UnknownActorClass));
}

TEST(AbilityCueTemplate_ChecksTheElements) {
    CueScene scene;
    const ObjectHandle cue = scene.Cue("Team");
    (void)scene.AddElement(cue, AbilityCueList::Removed);
    abilities_fixture::TestCueElement& element = scene.AddElement(cue, AbilityCueList::Removed);
    element.strength = -1.0f;
    Made made = Make(scene, cue);
    CHECK(made.Only(Kind::ElementRejected, AbilityCueList::Removed, 1));
    CHECK(StringView(made.issues[0].problem) == "the strength must not be negative");
    element.strength = 1.0f;

    element.endless = true;
    made = Make(scene, cue);
    CHECK(made.Only(Kind::ElementRejected, AbilityCueList::Removed, 1));
    CHECK(StringView(made.issues[0].problem) == "an endless cue must be in the loop list");
    element.endless = false;

    element.makesNothing = true;
    made = Make(scene, cue);
    CHECK(made.Only(Kind::ElementRejected, AbilityCueList::Removed, 1));
    CHECK(StringView(made.issues[0].problem) == "the element made nothing to play");
    // 스스로 알린 잘못이 있으면 빈 포인터는 또 알리지 않는다.
    element.strength = -1.0f;
    made = Make(scene, cue);
    CHECK(made.Only(Kind::ElementRejected, AbilityCueList::Removed, 1));
    element.strength = 1.0f;
    element.makesNothing = false;

    element.overrideCondition = true;
    element.condition.chance = 2.0f;
    CHECK(Make(scene, cue).Only(Kind::BadChance, AbilityCueList::Removed, 1));
    element.overrideCondition = false;
    CHECK(Make(scene, cue).cue);
}

TEST(AbilityCueTemplate_ChecksTheEffectElement) {
    CueScene scene;
    const ObjectHandle cue = scene.Cue("Team");
    EffectCueElement& element = scene.AddElementOf<EffectCueElement>(cue, AbilityCueList::Loop);
    CHECK(Make(scene, cue).Rejected(AbilityCueList::Loop, "the effect is not set"));
    REQUIRE(element.system.TryAssign(asset_test::FixedId(1), "Part"));
    CHECK(Make(scene, cue)
              .Rejected(AbilityCueList::Loop, "the effect must be an asset, not an object in it"));
    REQUIRE(element.system.TryAssign(asset_test::FixedId(1), {}));
    CHECK(Make(scene, cue).cue);
}

TEST(AbilityCueTemplate_ChecksTheCameraShakeElement) {
    CueScene scene;
    const ObjectHandle cue = scene.Cue("Team");
    CameraShakeCueElement& element =
        scene.AddElementOf<CameraShakeCueElement>(cue, AbilityCueList::Executed);
    const auto isRejected = [&](StringView problem) noexcept {
        return Make(scene, cue).Rejected(AbilityCueList::Executed, problem);
    };
    CHECK(isRejected("the camera shake has no pattern"));
    REQUIRE(element.shake.patterns.TryPushBack(CameraShakePatternSettings{}));
    CHECK(Make(scene, cue).cue);

    double& duration = element.shake.patterns[0].duration;
    duration = 0.0;
    CHECK(isRejected("an endless camera shake must be in the loop list"));
    duration = PlatformMath::Infinity<double>();
    CHECK(isRejected("the camera shake has a value that is not finite"));
    duration = 1.0;
    element.shake.patterns[0].pitch.amplitude =
        PlatformMath::QuietNaN<decltype(element.shake.patterns[0].pitch.amplitude)>();
    CHECK(isRejected("the camera shake has a value that is not finite"));
    element.shake.patterns[0].pitch.amplitude = 0;
    // 하나라도 끝나지 않으면 끝나지 않는 흔들림이다.
    CameraShakePatternSettings lasting;
    lasting.duration = -1.0;
    REQUIRE(element.shake.patterns.TryPushBack(lasting));
    CHECK(isRejected("an endless camera shake must be in the loop list"));
    REQUIRE(element.shake.patterns.TryPopBack());

    for (float* const strength : {&element.strength.minimum, &element.strength.maximum}) {
        for (const float bad : {-0.01f, PlatformMath::QuietNaN<float>()}) {
            *strength = bad;
            CHECK(isRejected("the shake strength must not be negative"));
        }

        *strength = 0.0f;
        CHECK(Make(scene, cue).cue);
    }

    element.playSpace = CameraShakePlaySpace::UserDefined;
    CHECK(isRejected("the play space must be the camera or the world"));
    element.playSpace = CameraShakePlaySpace::World;
    // 쓰지 않는 반경은 보지 않는다.
    element.innerRadius = -1.0;
    CHECK(Make(scene, cue).cue);
    element.everyPlayer = true;
    CHECK(isRejected("the shake radii must not be negative"));
    element.innerRadius = 0.0;
    element.outerRadius = PlatformMath::QuietNaN<double>();
    CHECK(isRejected("the shake radii must not be negative"));
    element.outerRadius = 100.0;
    for (const double bad : {0.0, -1.0, PlatformMath::Infinity<double>()}) {
        element.falloff = bad;
        CHECK(isRejected("the shake falloff must be positive"));
    }

    element.falloff = 0.5;
    CHECK(Make(scene, cue).cue);
    // 켜 두는 목록에는 끝나지 않는 것도 둔다.
    CameraShakeCueElement& endless =
        scene.AddElementOf<CameraShakeCueElement>(cue, AbilityCueList::Loop);
    CameraShakePatternSettings forever;
    forever.duration = 0.0;
    REQUIRE(endless.shake.patterns.TryPushBack(forever));
    CHECK(Make(scene, cue).cue);
}

TEST(AbilityCueTemplate_ChecksTheHapticElement) {
    CueScene scene;
    const ObjectHandle cue = scene.Cue("Team");
    HapticCueElement& element = scene.AddElementOf<HapticCueElement>(cue, AbilityCueList::Executed);
    const auto isRejected = [&](StringView problem) noexcept {
        return Make(scene, cue).Rejected(AbilityCueList::Executed, problem);
    };
    CHECK(isRejected("the haptic effect is not set"));
    REQUIRE(element.effect.TryAssign(asset_test::FixedId(1), "Part"));
    CHECK(isRejected("the haptic effect must be an asset, not an object in it"));
    REQUIRE(element.effect.TryAssign(asset_test::FixedId(1), {}));
    CHECK(Make(scene, cue).cue);
    element.looping = true;
    CHECK(isRejected("a looping haptic effect must be in the loop list"));
    element.looping = false;
    element.worldIntensity = -1.0f;
    CHECK(Make(scene, cue).cue);
    element.playInWorld = true;
    CHECK(isRejected("the haptic intensity must be 0 or greater"));
    element.worldIntensity = 1.0f;
    REQUIRE(element.attenuation.TryAssign(asset_test::FixedId(9), "Inner"));
    CHECK(isRejected("the haptic attenuation must be an asset, not an object in it"));
}

TEST(AbilityCueTemplate_ChecksTheSoundElement) {
    CueScene scene;
    const ObjectHandle cue = scene.Cue("Team");
    SoundCueElement& element = scene.AddElementOf<SoundCueElement>(cue, AbilityCueList::Executed);
    const auto isRejected = [&](StringView problem) noexcept {
        return Make(scene, cue).Rejected(AbilityCueList::Executed, problem);
    };
    CHECK(isRejected("the sound is not set"));
    REQUIRE(element.sound.TryAssign(asset_test::FixedId(1), "Part"));
    CHECK(isRejected("the sound must be an asset, not an object in it"));
    REQUIRE(element.sound.TryAssign(asset_test::FixedId(1), {}));
    CHECK(Make(scene, cue).cue);

    struct Case {
        float* value;
        float low;
        float high;
        StringView problem;
    };

    const Case cases[] = {
        {&element.volume.minimum, 0.0f, 4.0f, "the volume must be between 0 and 4"},
        {&element.volume.maximum, 0.0f, 4.0f, "the volume must be between 0 and 4"},
        {&element.pitch.minimum, 0.4f, 2.0f, "the pitch must be between 0.4 and 2"},
        {&element.pitch.maximum, 0.4f, 2.0f, "the pitch must be between 0.4 and 2"},
        {&element.fadeOutMs, 0.0f, 60000.0f, "the fade-out time must be between 0 and 60000 ms"}};
    for (const Case& each : cases) {
        const float before = *each.value;
        for (const float good : {each.low, each.high}) {
            *each.value = good;
            CHECK(Make(scene, cue).cue);
        }

        for (const float bad : {each.low - 0.01f, each.high * 1.01f,
                                PlatformMath::QuietNaN<float>(), PlatformMath::Infinity<float>()}) {
            *each.value = bad;
            CHECK(isRejected(each.problem));
        }

        *each.value = before;
    }
}

TEST(CueStrength_GoesFromMinimumToMaximum) {
    CueStrength strength;
    CHECK(strength.At(0.0f) == 1.0f && strength.At(1.0f) == 1.0f);
    strength.minimum = 2.0f;
    strength.maximum = 0.0f;
    CHECK(strength.At(0.0f) == 2.0f && strength.At(0.25f) == 1.5f && strength.At(1.0f) == 0.0f);
    // 반올림해도 끝 값을 넘지 않는다.
    strength.minimum = 1.0f;
    strength.maximum = 0.4f;
    CHECK(strength.At(1.0f) == 0.4f);
}

TEST(AbilityCueTemplate_ElementsMustBeReadable) {
    CueScene scene;
    const ObjectHandle cue = scene.Cue("Team");
    scene.Append<AbilityCue>(cue, scene.ListOf(cue, AbilityCueList::Started), {});
    CHECK(Make(scene, cue).Only(Kind::UnreadableElement, AbilityCueList::Started, 0));

    const ObjectHandle other = scene.Cue("Team");
    (void)scene.AddElement(other, AbilityCueList::Loop);
    scene.Discard(scene.ListOf(other, AbilityCueList::Loop).View()[0]);
    CHECK(Make(scene, other).Only(Kind::UnreadableElement, AbilityCueList::Loop, 0));
}

// 잘못이 있어도 끝까지 읽어 모두 알린다.
TEST(AbilityCueTemplate_TellsEveryProblemAtOnce) {
    CueScene scene;
    const ObjectHandle cue = scene.Cue({});
    AbilityCue& data = scene.EditCue(cue);
    data.condition.chance = 2.0f;
    REQUIRE(data.condition.allowedSurfaces.TryPushBack(uint8{70}));
    data.placement.scale = Vec3d{PlatformMath::Infinity<double>(), 1.0, 1.0};
    abilities_fixture::TestCueElement& element = scene.AddElement(cue, AbilityCueList::Started);
    element.strength = -1.0f;
    element.endless = true;
    scene.AddElement(cue, AbilityCueList::Executed).strength = -1.0f;

    const Made made = Make(scene, cue);
    CHECK(made.error == ErrorCode::None && !made.cue);
    const Kind kinds[] = {Kind::MissingTag,     Kind::BadChance,       Kind::BadSurface,
                          Kind::BadPlacement,   Kind::ElementRejected, Kind::ElementRejected,
                          Kind::ElementRejected};
    REQUIRE(made.issues.Size() == 7);
    for (usize index = 0; index < made.issues.Size(); ++index) {
        CHECK(made.issues[index].kind == kinds[index]);
    }

    CHECK(made.issues[6].list == Optional<AbilityCueList>(AbilityCueList::Executed));
}

// 앞에서 모은 잘못은 새 에셋의 잘못이 아니다.
TEST(AbilityCueTemplate_KeepsEarlierIssues) {
    CueScene scene;
    const ObjectHandle bad = scene.Cue({});
    const ObjectHandle good = scene.Cue("Team");
    Array<AbilityCueIssue> issues(scene.env.allocator);
    auto first = MakeAbilityCueTemplate(scene.assets, scene.access, bad, scene.dictionary,
                                        scene.memory, issues);
    CHECK(first && !first.Value() && issues.Size() == 1);
    auto second = MakeAbilityCueTemplate(scene.assets, scene.access, good, scene.dictionary,
                                         scene.memory, issues);
    CHECK(second && second.Value() && issues.Size() == 1);
}

TEST(AbilityCueTemplate_RefusesOtherAssets) {
    CueScene scene;
    CHECK(Make(scene, scene.Effect()).error == ErrorCode::TypeMismatch);
    CHECK(Make(scene, {}).error != ErrorCode::None);
}

// 어느 할당이 실패해도 새지 않고 OutOfMemory다.
TEST(AbilityCueTemplate_SurvivesFailedAllocations) {
    CueScene scene;
    const ObjectHandle cue = scene.Cue("Team");
    AbilityCue& data = scene.EditCue(cue);
    scene.AddTag(data.condition.targetTags.required, "Ability.Dash");
    data.placement.socket = scene.Text("a_socket_name_that_does_not_fit_inline_in_a_string");
    abilities_fixture::TestCueElement& element = scene.AddElement(cue, AbilityCueList::Loop);
    element.overrideCondition = true;
    scene.AddTag(element.condition.targetTags.ignored, "Team");
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        scene.memory.FailOnAttempt(attempt);
        const Made made = Make(scene, cue);
        const bool finished = scene.memory.Attempts() < attempt;
        scene.memory.DisableFailure();
        if (finished) {
            CHECK(made.cue);
            break;
        }

        ++failures;
        CHECK(made.error == ErrorCode::OutOfMemory && !made.cue && made.issues.IsEmpty());
    }

    CHECK(failures > 4);
}

TEST(AbilityCueIssue_HasAText) {
    for (const Kind kind : {Kind::MissingTag, Kind::UnknownTag, Kind::BadChance, Kind::BadSurface,
                            Kind::UnknownConditionTag, Kind::MalformedTagQuery, Kind::BadPlacement,
                            Kind::UnreadableElement, Kind::ElementRejected, Kind::UnknownActorClass,
                            Kind::NotACueActor, Kind::AbstractActorClass, Kind::BadActorTime,
                            Kind::TooManyPreallocated}) {
        CHECK(StringView(DescribeAbilityCueIssue(kind)) != "unknown issue");
    }

    CHECK(StringView(DescribeAbilityCueList({})) == "asset");
    const StringView names[AbilityCueListCount] = {"started", "loop", "executed", "removed"};
    for (usize index = 0; index < AbilityCueListCount; ++index) {
        CHECK(StringView(DescribeAbilityCueList(static_cast<AbilityCueList>(index))) ==
              names[index]);
    }
}

} // namespace ability_cue_template_tests_file
} // namespace
} // namespace rocks::test
