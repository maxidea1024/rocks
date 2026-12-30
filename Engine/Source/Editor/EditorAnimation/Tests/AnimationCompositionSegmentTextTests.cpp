#include "../Private/Composition/AnimationCompositionSegmentText.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// 세그먼트의 클립보드 글의 시험이다(Docs/Design/AnimationComposition 13.14.6절).
namespace rocks::editor::animation_composition_segment_text_tests {

using Copied = AnimationCompositionCopiedSegment;

Copied MakeCopied(uint64 id, float start, float end, float rate, uint32 loops) noexcept {
    Copied segment;
    segment.clip.value = Guid{0x1234, id};
    segment.value.clipStartTime = start;
    segment.value.clipEndTime = end;
    segment.value.playRate = rate;
    segment.value.loopCount = loops;
    return segment;
}

TEST(EditorAnimation_CompositionSegmentTextRoundTrip) {
    SystemAllocator allocator;
    // 0.1f와 1/3은 소수로 떨어지지 않는다. 비트까지 돌아와야 한다.
    const Copied segments[] = {MakeCopied(1, 0.1f, 1.0f / 3.0f, -1.5f, 3),
                               MakeCopied(2, 0.0f, 2.0f, 1.0f, 1)};
    StringBuilder<> text(allocator);
    REQUIRE(WriteAnimationCompositionSegmentText(Span<const Copied>(segments, 2), text));
    CHECK(IsAnimationCompositionSegmentText(text.View()));
    Array<Copied> read(allocator);
    // 앞의 내용은 버린다.
    REQUIRE(read.TryPushBack(segments[1]));
    REQUIRE(ReadAnimationCompositionSegmentText(text.View(), read) && read.Size() == 2);
    for (usize index = 0; index < 2; ++index) {
        CHECK(read[index].clip == segments[index].clip);
        CHECK(read[index].value.clipStartTime == segments[index].value.clipStartTime);
        CHECK(read[index].value.clipEndTime == segments[index].value.clipEndTime);
        CHECK(read[index].value.playRate == segments[index].value.playRate);
        CHECK(read[index].value.loopCount == segments[index].value.loopCount);
    }
}

TEST(EditorAnimation_CompositionSegmentTextRefusesBadValues) {
    SystemAllocator allocator;
    StringBuilder<> text(allocator);
    const auto write = [&](const Copied& segment) noexcept {
        return WriteAnimationCompositionSegmentText(Span<const Copied>(&segment, 1), text);
    };
    CHECK(WriteAnimationCompositionSegmentText({}, text).Error() == ErrorCode::InvalidArgument);
    CHECK(write(Copied{}).Error() == ErrorCode::InvalidArgument);
    CHECK(write(MakeCopied(1, 0.0f, platform::PlatformMath::QuietNaN<float>(), 1.0f, 1)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(text.View().IsEmpty());
}

TEST(EditorAnimation_CompositionSegmentTextRefusesOtherText) {
    SystemAllocator allocator;
    Array<Copied> read(allocator);
    const auto error = [&](StringView text) noexcept {
        CHECK(read.TryPushBack(Copied{}));
        const auto done = ReadAnimationCompositionSegmentText(text, read);
        // 실패하면 비어 있다.
        CHECK(done || read.IsEmpty());
        return done ? ErrorCode::None : done.Error();
    };
    CHECK(!IsAnimationCompositionSegmentText("") && !IsAnimationCompositionSegmentText("{}"));
    CHECK(error("") == ErrorCode::CorruptData);
    CHECK(error("[]") == ErrorCode::CorruptData);
    CHECK(error("{\"rocksAnimationCompositionSegments\":1}") == ErrorCode::CorruptData);
    CHECK(error("{\"rocksAnimationCompositionSegments\":1,\"segments\":[]}") ==
          ErrorCode::CorruptData);
    CHECK(error("{\"rocksAnimationCompositionSegments\":1,\"segments\":[7]}") ==
          ErrorCode::CorruptData);
    // 다른 판이면 글로는 보이지만 읽지 않는다.
    constexpr StringView Newer = "{\"rocksAnimationCompositionSegments\":2,\"segments\":[]}";
    CHECK(IsAnimationCompositionSegmentText(Newer) && error(Newer) == ErrorCode::Unsupported);

    // 칸이 하나라도 빠지거나 틀리면 하나도 읽지 않는다.
    const Copied segments[] = {MakeCopied(1, 0.0f, 1.0f, 1.0f, 1),
                               MakeCopied(2, 0.0f, 1.0f, 1.0f, 1)};
    StringBuilder<> good(allocator);
    REQUIRE(WriteAnimationCompositionSegmentText(Span<const Copied>(segments, 2), good));
    const usize last = good.View().Find("\"loopCount\"", StringComparison::CaseSensitive,
                                        StringSearchDirection::FromEnd);
    REQUIRE(last != StringView::NotFound);
    for (const StringView tail :
         {StringView("\"other\":1}]}"), StringView("\"loopCount\":-1}]}"),
          StringView("\"loopCount\":4294967296}]}"), StringView("\"loopCount\":\"1\"}]}")}) {
        StringBuilder<> bad(allocator);
        bad.Append(good.View().SliceBytes(0, last));
        bad.Append(tail);
        CHECK(error(bad.View()) == ErrorCode::CorruptData);
    }
}

} // namespace rocks::editor::animation_composition_segment_text_tests
