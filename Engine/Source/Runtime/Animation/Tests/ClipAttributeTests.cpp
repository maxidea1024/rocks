#include "ClipTestSupport.h"

#include <Animation/ClipAttributes.h>
#include <Animation/ClipPlaybackAttribute.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <TestSupport/NFailAllocator.h>

#include <Base/InitializerList.h>

// AR7b 시험이다(Docs/Design/AnimationRuntime 10.10절): 클립에 든 속성의 검증, 복사, 키 줄이기,
// 쿠킹, 저장과 읽기.
using namespace rocks;
namespace clip_attribute_tests_file {

using namespace rocks::clip_test;

struct AttributeFixture {
    AttributeFixture() noexcept : names(allocator) {
        ready = names.Initialize().IsOk();
    }

    SystemAllocator allocator;
    NamePool names;
    bool ready = false;
};

bool Append(Array<float>& out, std::initializer_list<float> values) noexcept {
    for (const float value : values) {
        if (!out.TryPushBack(value)) {
            return false;
        }
    }

    return true;
}

bool AppendText(Array<String>& out, StringView text) noexcept {
    String copied(out.GetAllocator());
    return copied.TryAssign(text).IsOk() && out.TryPushBack(Move(copied)).IsOk();
}

ClipAttributeTrack MakeTrack(NamePool& names, Allocator& allocator, StringView bone,
                             StringView name, AnimationAttributeType type,
                             std::initializer_list<float> times,
                             std::initializer_list<float> numbers = {}) noexcept {
    ClipAttributeTrack track(allocator);
    track.bone = Intern(names, bone);
    track.name = Intern(names, name);
    track.type = type;
    (void)Append(track.times, times);
    (void)Append(track.numbers, numbers);
    return track;
}

// 타입마다 하나씩, 규칙을 지키는 속성 여섯이다(길이 1초 이상).
bool FillAttributes(NamePool& names, Array<ClipAttributeTrack>& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    ClipAttributeTrack step =
        MakeTrack(names, allocator, "hand_l", "Step", AnimationAttributeType::Int, {0.0f, 0.5f});
    ClipAttributeTrack note =
        MakeTrack(names, allocator, "root", "Note", AnimationAttributeType::Text, {0.0f, 1.0f});
    return step.integers.TryPushBack(3).IsOk() && step.integers.TryPushBack(-4).IsOk() &&
           AppendText(note.texts, "hello") && AppendText(note.texts, "") &&
           out.TryPushBack(MakeTrack(names, allocator, "root", "Glow",
                                     AnimationAttributeType::Float, {0.25f}, {2.0f}))
               .IsOk() &&
           out.TryPushBack(Move(step)).IsOk() &&
           out.TryPushBack(MakeTrack(names, allocator, "spine", "Aim",
                                     AnimationAttributeType::Vector, {0.0f, 1.0f},
                                     {1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f}))
               .IsOk() &&
           out.TryPushBack(MakeTrack(names, allocator, "spine", "Aim",
                                     AnimationAttributeType::Quaternion, {0.0f},
                                     {0.0f, 0.0f, 0.0f, 1.0f}))
               .IsOk() &&
           out.TryPushBack(MakeTrack(names, allocator, "hand_l", "Grip",
                                     AnimationAttributeType::Transform, {0.0f},
                                     {1.0f, 2.0f, 3.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 2.0f}))
               .IsOk() &&
           out.TryPushBack(Move(note)).IsOk();
}

bool SameAttributeTrack(const ClipAttributeTrack& a, const ClipAttributeTrack& b) noexcept {
    if (!(a.bone == b.bone) || !(a.name == b.name) || a.type != b.type ||
        !SameKeys(a.times, b.times) || !SameKeys(a.numbers, b.numbers) ||
        !SameKeys(a.integers, b.integers) || a.texts.Size() != b.texts.Size()) {
        return false;
    }

    for (usize at = 0; at < a.texts.Size(); ++at) {
        if (!(a.texts[at].View() == b.texts[at].View())) {
            return false;
        }
    }

    return true;
}

bool SameAttributeTracks(const Array<ClipAttributeTrack>& a,
                         const Array<ClipAttributeTrack>& b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize at = 0; at < a.Size(); ++at) {
        if (!SameAttributeTrack(a[at], b[at])) {
            return false;
        }
    }

    return true;
}

TEST(ClipAttributes_AcceptEveryType) {
    AttributeFixture fixture;
    REQUIRE(fixture.ready);
    Array<ClipAttributeTrack> attributes(fixture.allocator);
    CHECK(ValidateClipAttributes(attributes.View(), 0.0));
    REQUIRE(FillAttributes(fixture.names, attributes));
    CHECK(ValidateClipAttributes(attributes.View(), 1.0));
}

TEST(ClipAttributes_RefuseBrokenTracks) {
    AttributeFixture fixture;
    REQUIRE(fixture.ready);
    const auto expect = [&](uint32 index, auto&& breakTrack, ClipIssue issue,
                            uint32 related = ClipNoIndex,
                            ErrorCode error = ErrorCode::InvalidArgument) noexcept {
        Array<ClipAttributeTrack> attributes(fixture.allocator);
        REQUIRE(FillAttributes(fixture.names, attributes));
        breakTrack(attributes[index]);
        ClipDiagnostic failure;
        CHECK(ValidateClipAttributes(attributes.View(), 1.0, &failure).Error() == error);
        CHECK(failure.code == AssetDiagnosticCode::InvalidClipData);
        CHECK(failure.issue == issue);
        CHECK(failure.index == index);
        CHECK(failure.related == related);
    };
    using Track = ClipAttributeTrack;
    expect(0, [](Track& track) noexcept { track.bone = Name{}; }, ClipIssue::InvalidAttributeName);
    expect(1, [](Track& track) noexcept { track.name = Name{}; }, ClipIssue::InvalidAttributeName);
    expect(
        2, [](Track& track) noexcept { track.type = static_cast<AnimationAttributeType>(6); },
        ClipIssue::InvalidAttributeType);
    expect(
        0,
        [](Track& track) noexcept {
            track.times.Clear();
            track.numbers.Clear();
        },
        ClipIssue::AttributeKeyCount);
    expect(
        2, [](Track& track) noexcept { (void)track.numbers.TryPushBack(1.0f); },
        ClipIssue::AttributeKeyCount);
    expect(
        1, [](Track& track) noexcept { (void)track.integers.TryResize(1); },
        ClipIssue::AttributeKeyCount);
    // 다른 타입의 배열은 비어 있어야 한다.
    expect(
        0, [](Track& track) noexcept { (void)track.integers.TryPushBack(1); },
        ClipIssue::AttributeKeyCount);
    expect(
        1, [](Track& track) noexcept { (void)AppendText(track.texts, "x"); },
        ClipIssue::AttributeKeyCount);
    expect(
        5, [](Track& track) noexcept { (void)track.numbers.TryPushBack(1.0f); },
        ClipIssue::AttributeKeyCount);
    expect(
        1,
        [](Track& track) noexcept {
            (void)track.times.TryResize(ClipMaxFrames + 2);
            (void)track.integers.TryResize(ClipMaxFrames + 2);
        },
        ClipIssue::AttributeKeyCount, ClipNoIndex, ErrorCode::CapacityExceeded);
    expect(
        0, [](Track& track) noexcept { track.times[0] = -0.001f; }, ClipIssue::AttributeKeyTime, 0);
    expect(
        2, [](Track& track) noexcept { track.times[1] = 1.001f; }, ClipIssue::AttributeKeyTime, 1);
    expect(2, [](Track& track) noexcept { track.times[1] = 0.0f; }, ClipIssue::AttributeKeyTime, 1);
    expect(
        2, [](Track& track) noexcept { track.times[0] = ClipNaN(); }, ClipIssue::AttributeKeyTime,
        0);
    expect(
        2, [](Track& track) noexcept { track.numbers[4] = ClipInfinity(); },
        ClipIssue::NonFiniteAttributeKey, 1);
    expect(
        3, [](Track& track) noexcept { track.numbers[3] = 1.1f; },
        ClipIssue::AttributeRotationNotNormalized, 0);
    // 회전은 키마다 본다.
    expect(
        3,
        [](Track& track) noexcept {
            (void)track.times.TryPushBack(0.5f);
            (void)Append(track.numbers, {0.0f, 0.0f, 0.0f, 1.1f});
        },
        ClipIssue::AttributeRotationNotNormalized, 1);
    // 변환에서는 회전의 자리만 본다. 이동과 크기는 무엇이든 된다.
    expect(
        4, [](Track& track) noexcept { track.numbers[6] = 0.5f; },
        ClipIssue::AttributeRotationNotNormalized, 0);
    expect(
        5,
        [](Track& track) noexcept {
            String text(track.texts.GetAllocator());
            for (uint32 at = 0; at <= ClipMaxAttributeTextBytes; ++at) {
                (void)text.TryAppend("a");
            }

            track.texts[1] = Move(text);
        },
        ClipIssue::AttributeTextTooLong, 1);
    // 앞의 속성과 본, 이름, 타입이 모두 같다.
    expect(
        3,
        [](Track& track) noexcept {
            track.type = AnimationAttributeType::Vector;
            track.numbers.Clear();
            (void)Append(track.numbers, {0.0f, 0.0f, 0.0f});
        },
        ClipIssue::DuplicateAttribute, 2);
}

TEST(ClipAttributes_RefuseTooMany) {
    AttributeFixture fixture;
    REQUIRE(fixture.ready);
    Array<ClipAttributeTrack> attributes(fixture.allocator);
    for (uint32 index = 0; index <= ClipMaxAttributes; ++index) {
        Name name = Intern(fixture.names, "Glow");
        name.number = index + 1;
        ClipAttributeTrack track = MakeTrack(fixture.names, fixture.allocator, "root", "Glow",
                                             AnimationAttributeType::Float, {0.0f}, {1.0f});
        track.name = name;
        REQUIRE(attributes.TryPushBack(Move(track)));
    }

    ClipDiagnostic failure;
    CHECK(ValidateClipAttributes(attributes.View(), 1.0, &failure).Error() ==
          ErrorCode::CapacityExceeded);
    CHECK(failure.issue == ClipIssue::TooManyAttributes);
    CHECK(ValidateClipAttributes(attributes.View().Left(ClipMaxAttributes), 1.0));
}

// 끝 키의 시각은 길이를 float으로 바꾼 것이다. double 길이보다 조금 클 수 있다.
TEST(ClipAttributes_AcceptTheLastKeyOfEveryLength) {
    AttributeFixture fixture;
    REQUIRE(fixture.ready);
    bool hasLonger = false;
    for (int32 frame = 1; frame <= 300; ++frame) {
        const double length = Rate(30).AsSeconds(FrameTime(FrameNumber(frame)));
        const float end = static_cast<float>(length);
        hasLonger = hasLonger || static_cast<double>(end) > length;
        Array<ClipAttributeTrack> attributes(fixture.allocator);
        REQUIRE(attributes.TryPushBack(MakeTrack(fixture.names, fixture.allocator, "root", "Glow",
                                                 AnimationAttributeType::Float, {0.0f, end},
                                                 {1.0f, 2.0f})));
        CHECK(ValidateClipAttributes(attributes.View(), length));
    }

    CHECK(hasLonger);
}

TEST(ClipAttributes_AcceptTheLimits) {
    AttributeFixture fixture;
    REQUIRE(fixture.ready);
    Array<ClipAttributeTrack> attributes(fixture.allocator);
    REQUIRE(FillAttributes(fixture.names, attributes));
    String text(fixture.allocator);
    for (uint32 at = 0; at < ClipMaxAttributeTextBytes; ++at) {
        REQUIRE(text.TryAppend("a"));
    }

    attributes[5].texts[1] = Move(text);
    ClipAttributeTrack& step = attributes[1];
    step.times.Clear();
    for (uint32 key = 0; key <= ClipMaxFrames; ++key) {
        REQUIRE(step.times.TryPushBack(static_cast<float>(key)));
    }

    REQUIRE(step.integers.TryResize(ClipMaxFrames + 1));
    CHECK(ValidateClipAttributes(attributes.View(), static_cast<double>(ClipMaxFrames)));
}

TEST(ClipAttributes_ComeBackFromPlayback) {
    AttributeFixture fixture;
    REQUIRE(fixture.ready);
    Array<ClipAttributeTrack> attributes(fixture.allocator);
    REQUIRE(FillAttributes(fixture.names, attributes));
    Array<ClipAttributeTrack> copied(fixture.allocator);
    REQUIRE(CopyClipAttributes(attributes.View(), copied));
    CHECK(SameAttributeTracks(attributes, copied));
    Array<ClipPlaybackAttribute> playback(fixture.allocator);
    REQUIRE(ReadClipPlaybackAttributes(attributes.View(), playback));
    REQUIRE(playback.Size() == 6);
    REQUIRE(playback[5].texts.Size() == 2);
    CHECK(playback[5].texts[0]->View() == "hello");
    CHECK(!playback[5].texts[1]);
    copied.Clear();
    REQUIRE(WriteClipPlaybackAttributes(playback.View(), copied));
    CHECK(SameAttributeTracks(attributes, copied));
}

TEST(ClipAttributes_FoldRepeatedKeys) {
    AttributeFixture fixture;
    REQUIRE(fixture.ready);
    Array<ClipAttributeTrack> attributes(fixture.allocator);
    REQUIRE(attributes.TryPushBack(MakeTrack(
        fixture.names, fixture.allocator, "root", "Glow", AnimationAttributeType::Float,
        {0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f}, {1.0f, 1.0f, 1.0f, 2.0f, 3.0f, 3.0f, 3.0f})));
    REQUIRE(attributes.TryPushBack(
        MakeTrack(fixture.names, fixture.allocator, "root", "Aim", AnimationAttributeType::Vector,
                  {0.0f, 1.0f, 2.0f}, {1.0f, 2.0f, 3.0f, 1.0f, 2.0f, 3.0f, 1.0f, 2.0f, 3.0f})));
    ClipAttributeTrack note = MakeTrack(fixture.names, fixture.allocator, "root", "Note",
                                        AnimationAttributeType::Text, {0.0f, 1.0f, 2.0f, 3.0f});
    REQUIRE(AppendText(note.texts, "a") && AppendText(note.texts, "b") &&
            AppendText(note.texts, "b") && AppendText(note.texts, "b"));
    REQUIRE(attributes.TryPushBack(Move(note)));
    ClipAttributeTrack step = MakeTrack(fixture.names, fixture.allocator, "root", "Step",
                                        AnimationAttributeType::Int, {0.0f, 1.0f});
    REQUIRE(step.integers.TryPushBack(1) && step.integers.TryPushBack(2));
    REQUIRE(attributes.TryPushBack(Move(step)));

    Array<ClipPlaybackAttribute> playback(fixture.allocator);
    REQUIRE(ReadClipPlaybackAttributes(attributes.View(), playback));
    for (ClipPlaybackAttribute& attribute : playback) {
        FoldClipAttributeKeys(attribute);
    }

    // 1초와 5초의 키만 빠진다.
    Array<float> times(fixture.allocator);
    Array<float> numbers(fixture.allocator);
    REQUIRE(Append(times, {0.0f, 2.0f, 3.0f, 4.0f, 6.0f}));
    REQUIRE(Append(numbers, {1.0f, 1.0f, 2.0f, 3.0f, 3.0f}));
    CHECK(SameKeys(playback[0].times, times));
    CHECK(SameKeys(playback[0].numbers, numbers));
    // 모두 같으면 하나다.
    CHECK(playback[1].times.Size() == 1 && playback[1].numbers.Size() == 3);
    REQUIRE(playback[2].times.Size() == 3 && playback[2].texts.Size() == 3);
    CHECK(playback[2].times[1] == 1.0f && playback[2].times[2] == 3.0f);
    CHECK(playback[2].texts[0]->View() == "a" && playback[2].texts[2]->View() == "b");
    CHECK(playback[3].times.Size() == 2 && playback[3].integers.Size() == 2);
}

TEST(ClipAttributes_AreCookedAndStored) {
    AttributeFixture fixture;
    REQUIRE(fixture.ready);
    ClipSource source(fixture.allocator);
    REQUIRE(BuildHumanSource(fixture.names, source, 30));
    Skeleton skeleton(fixture.allocator);
    REQUIRE(FillHumanSkeleton(fixture.names, skeleton));
    Array<ClipAttributeTrack> attributes(fixture.allocator);
    // 스켈레톤에 없는 본은 빠지고 경고가 남는다. 가상 본은 남는다.
    REQUIRE(attributes.TryPushBack(MakeTrack(fixture.names, fixture.allocator, "Tail", "Glow",
                                             AnimationAttributeType::Float, {0.0f}, {1.0f})));
    REQUIRE(attributes.TryPushBack(MakeTrack(fixture.names, fixture.allocator, "VB spine_head",
                                             "Glow", AnimationAttributeType::Float,
                                             {0.0f, 0.5f, 1.0f}, {1.0f, 1.0f, 1.0f})));
    REQUIRE(FillAttributes(fixture.names, attributes));
    ClipBuildInput input;
    input.source = &source;
    input.attributes = attributes.View();
    input.skeleton = &skeleton;
    // 표본 비율을 바꿔도 키의 시각은 그대로다.
    input.targetRate = Rate(60);
    ClipPlayback cooked(fixture.allocator);
    ClipBuildReport report(fixture.allocator);
    REQUIRE(BuildClipPlayback(input, cooked, report));
    REQUIRE(cooked.attributes.Size() == 7);
    CHECK(cooked.attributes[0].bone == Intern(fixture.names, "VB spine_head"));
    CHECK(cooked.attributes[0].times.Size() == 1);
    CHECK(SameKeys(cooked.attributes[2].times, attributes[3].times));
    // 본 트랙 "Tail"의 경고에 이어 속성의 경고다.
    REQUIRE(report.warnings.Size() == 2);
    CHECK(report.warnings[1].code == AssetDiagnosticCode::UnknownBoneTrack);
    CHECK(report.warnings[1].issue == ClipIssue::UnknownAttributeBone);
    CHECK(report.warnings[1].index == 0);

    MemoryBulkSource bulk(fixture.allocator);
    ClipPlaybackData data(fixture.allocator);
    REQUIRE(StoreClipPlayback(cooked, bulk, data));
    REQUIRE(data.attributes.Size() == 7);
    for (usize at = 0; at < 6; ++at) {
        CHECK(SameAttributeTrack(data.attributes[at + 1], attributes[at + 2]));
    }
}

TEST(ClipAttributes_SurviveThePackage) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterAnimationTypes(env.modules));
    ClipSource source(env.allocator);
    REQUIRE(BuildHumanSource(env.names, source, 30));
    Skeleton skeleton(env.allocator);
    REQUIRE(FillHumanSkeleton(env.names, skeleton));
    Array<ClipAttributeTrack> attributes(env.allocator);
    REQUIRE(FillAttributes(env.names, attributes));
    ClipBuildInput input;
    input.source = &source;
    input.attributes = attributes.View();
    input.skeleton = &skeleton;
    ClipPlayback cooked(env.allocator);
    ClipBuildReport report(env.allocator);
    REQUIRE(BuildClipPlayback(input, cooked, report));

    ObjectHandle package;
    const ObjectHandle handle = MakeClip(env, 0x7a7b, PackageKind::Cooked, package);
    AnimationClip* clip = asset_test::Pointer<AnimationClip>(*env.source, handle);
    REQUIRE(clip != nullptr);
    MemoryBulkSource bulk(env.allocator);
    REQUIRE(StoreClipPlayback(cooked, bulk, clip->playback));
    LoadedClip loaded(env.allocator);
    REQUIRE(WriteAndLoad(env, package, PackageKind::Cooked, bulk, loaded));
    AnimationClip* target = asset_test::Pointer<AnimationClip>(*env.target, loaded.clip);
    const Package* targetPackage = asset_test::Pointer<Package>(*env.target, loaded.package);
    REQUIRE(target != nullptr && targetPackage != nullptr);
    ClipPlayback read(env.allocator);
    REQUIRE(LoadClipPlayback(target->playback, *targetPackage, read));
    Array<ClipAttributeTrack> back(env.allocator);
    REQUIRE(WriteClipPlaybackAttributes(read.attributes.View(), back));
    CHECK(SameAttributeTracks(back, attributes));

    // 어긴 데이터는 손상으로 거절하고 결과를 바꾸지 않는다.
    target->playback.attributes[1].times[1] = 7.0f;
    ClipDiagnostic failure;
    CHECK(LoadClipPlayback(target->playback, *targetPackage, read, &failure).Error() ==
          ErrorCode::CorruptData);
    CHECK(failure.code == AssetDiagnosticCode::CorruptPackage);
    CHECK(failure.issue == ClipIssue::AttributeKeyTime);
    CHECK(failure.index == 1 && failure.related == 1);
    CHECK(read.attributes.Size() == 6);
}

TEST(ClipAttributes_AreCheckedWithTheClip) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterAnimationTypes(env.modules));
    ObjectHandle package;
    const ObjectHandle handle = MakeClip(env, 0x7a7c, PackageKind::Editor, package);
    AnimationClip* clip = asset_test::Pointer<AnimationClip>(*env.source, handle);
    REQUIRE(clip != nullptr);
    clip->source.frameRate = Rate(30);
    clip->source.frameCount = 30;
    REQUIRE(FillAttributes(env.names, clip->source.attributes));
    CHECK(ValidateAnimationClip(*clip, env.allocator));
    clip->source.frameCount = 29;
    ClipDiagnostic failure;
    CHECK(!ValidateAnimationClip(*clip, env.allocator, &failure));
    CHECK(failure.issue == ClipIssue::AttributeKeyTime);
}

TEST(ClipAttributes_ReportAllocationFailures) {
    AttributeFixture fixture;
    REQUIRE(fixture.ready);
    Array<ClipAttributeTrack> attributes(fixture.allocator);
    REQUIRE(FillAttributes(fixture.names, attributes));
    test::NFailAllocator failing(fixture.allocator);
    const auto run = [&]() noexcept -> Result<void> {
        Array<ClipPlaybackAttribute> playback(failing);
        if (auto read = ReadClipPlaybackAttributes(attributes.View(), playback); !read) {
            return read;
        }

        Array<ClipAttributeTrack> written(failing);
        if (auto wrote = WriteClipPlaybackAttributes(playback.View(), written); !wrote) {
            return wrote;
        }

        Array<ClipAttributeTrack> copied(failing);
        return CopyClipAttributes(written.View(), copied);
    };
    uint64 attempt = 1;
    for (; attempt < 1000; ++attempt) {
        failing.FailOnAttempt(attempt);
        const auto result = run();
        if (result) {
            break;
        }

        CHECK(result.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(attempt > 20 && attempt < 1000);
}

} // namespace clip_attribute_tests_file
