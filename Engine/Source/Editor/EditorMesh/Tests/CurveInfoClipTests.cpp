#include "../Private/Curves/CurveInfoClip.h"

#include <Animation/Skeleton.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <TestSupport/Test.h>

// 커브 정보 클립보드 글의 시험이다(Docs/Design/MeshEditor 17.11절 MX9g2 6).
namespace curve_info_clip_tests_file {

using namespace rocks;

namespace {

struct ClipBench {
    ClipBench() noexcept : names(allocator), curves(allocator) {
        ready = names.Initialize().IsOk();
    }

    Name Of(StringView text) noexcept {
        const auto name = names.TryIntern(text);
        CHECK(name);
        return name ? name.Value() : Name();
    }

    // 읽지 못하면 앞의 것도 남기지 않는다.
    ErrorCode Fail(StringView text) noexcept {
        const auto read = editor::ReadCurveInfoText(text, names, curves);
        CHECK(!read && curves.IsEmpty());
        return read ? ErrorCode::None : read.Error();
    }

    SystemAllocator allocator;
    NamePool names;
    Array<SkeletonCurveInfo> curves;
    bool ready = false;
};

} // namespace

// 모든 값이 되돌아온다. 이름 없는 연결 본도 자리를 지킨다.
TEST(CurveInfoClip_RoundTrip) {
    ClipBench bench;
    REQUIRE(bench.ready);
    Array<SkeletonCurveInfo> written(bench.allocator);
    SkeletonCurveInfo smile(bench.allocator);
    smile.name = bench.Of("Smile \"wide\"");
    smile.isMorphTarget = true;
    smile.maxLod = 2;
    REQUIRE(smile.linkedBones.TryPushBack(bench.Of("jaw")) &&
            smile.linkedBones.TryPushBack(Name()) &&
            smile.linkedBones.TryPushBack(bench.Of("head")));
    SkeletonCurveInfo glow(bench.allocator);
    glow.name = bench.Of("Glow");
    glow.isMaterial = true;
    REQUIRE(written.TryPushBack(Move(smile)) && written.TryPushBack(Move(glow)));
    const Array<SkeletonCurveInfo>& source = written;
    StringBuilder<256> text(bench.allocator);
    REQUIRE(editor::WriteCurveInfoText(source.View(), bench.names, text));
    CHECK(editor::IsCurveInfoText(text.View()));

    REQUIRE(editor::ReadCurveInfoText(text.View(), bench.names, bench.curves) &&
            bench.curves.Size() == 2u);
    const SkeletonCurveInfo& first = bench.curves[0];
    CHECK(first.name == source[0].name && first.isMorphTarget && !first.isMaterial &&
          first.maxLod == 2u && first.linkedBones.Size() == 3u);
    CHECK(first.linkedBones[0] == bench.Of("jaw") && first.linkedBones[1].IsNone() &&
          first.linkedBones[2] == bench.Of("head"));
    const SkeletonCurveInfo& second = bench.curves[1];
    CHECK(second.name == bench.Of("Glow") && !second.isMorphTarget && second.isMaterial &&
          second.maxLod == 255u && second.linkedBones.IsEmpty());
}

// 다른 글은 커브의 글이 아니다. 앞의 빈칸은 괜찮다.
TEST(CurveInfoClip_Recognizes) {
    CHECK(editor::IsCurveInfoText("{\"rocksCurves\":1,\"curves\":[]}"));
    CHECK(editor::IsCurveInfoText(" {\n \"rocksCurves\" : 1 }"));
    for (const StringView text :
         {StringView(""), StringView("{"), StringView("rocksCurves"),
          StringView("{\"rocksSockets\":1}"), StringView("{\"rocksCurvesNext\":1}"),
          StringView("[\"rocksCurves\"]")}) {
        CHECK(!editor::IsCurveInfoText(text));
    }
}

// 틀린 글은 CorruptData, 다른 판은 Unsupported다.
TEST(CurveInfoClip_Rejects) {
    ClipBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.Fail("{\"rocksCurves\":2,\"curves\":[]}") == ErrorCode::Unsupported);
    for (const StringView text : {
             StringView("{\"rocksCurves\":1"),
             StringView("{\"rocksCurves\":1}"),
             StringView("{\"rocksCurves\":1,\"curves\":[1]}"),
             StringView("{\"rocksCurves\":1,\"curves\":[{\"name\":\"A\"}]}"),
             // 이름 없는 커브, 앞에 빈칸이 있는 이름, 범위를 넘는 LOD, 수가 아닌 본이다.
             StringView("{\"rocksCurves\":1,\"curves\":[{\"name\":\"\",\"morph\":true,"
                        "\"material\":false,\"maxLod\":1,\"bones\":[]}]}"),
             StringView("{\"rocksCurves\":1,\"curves\":[{\"name\":\" A\",\"morph\":true,"
                        "\"material\":false,\"maxLod\":1,\"bones\":[]}]}"),
             StringView("{\"rocksCurves\":1,\"curves\":[{\"name\":\"A\",\"morph\":true,"
                        "\"material\":false,\"maxLod\":256,\"bones\":[]}]}"),
             StringView("{\"rocksCurves\":1,\"curves\":[{\"name\":\"A\",\"morph\":true,"
                        "\"material\":false,\"maxLod\":-1,\"bones\":[]}]}"),
             StringView("{\"rocksCurves\":1,\"curves\":[{\"name\":\"A\",\"morph\":true,"
                        "\"material\":false,\"maxLod\":1,\"bones\":[3]}]}"),
         }) {
        CHECK(bench.Fail(text) == ErrorCode::CorruptData);
    }
}

} // namespace curve_info_clip_tests_file
