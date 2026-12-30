#include "TextLibrariesTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Thread.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <TextLayout/FontFileInfo.h>
#include <TextLayoutBackend/InspectFontFile.h>

using namespace rocks;
namespace inspect_font_file_tests_file {

// 글꼴 파일의 검사 시험이다(Docs/Design/Font 14.4절). 실제 글꼴 파일을 쓴다. 테이블의 자리는
// fontTools로 읽었다.

namespace {

#define ROCKS_GENERATED_FONTS "Engine/Source/ThirdParty/TestFontGenerated/generated-2026-11-24/"

constexpr const char* RobotoPath = "Engine/Source/ThirdParty/TestFontRoboto/"
                                   "roboto-3-classic-v3.016/hinted/static/Roboto-Regular.ttf";
constexpr const char* OpenTypePath = ROCKS_GENERATED_FONTS "Roboto-Ascii.otf";
constexpr const char* CollectionPath = ROCKS_GENERATED_FONTS "Roboto-NotoNaskhArabic.ttc";
constexpr const char* EmojiPath = ROCKS_GENERATED_FONTS "NotoColorEmoji-U1F600.ttf";
constexpr const char* WoffPath = ROCKS_GENERATED_FONTS "Roboto-Regular.woff";
constexpr const char* Woff2Path = ROCKS_GENERATED_FONTS "Roboto-Regular.woff2";

#undef ROCKS_GENERATED_FONTS

struct FontFile {
    explicit FontFile(const char* path) noexcept : bytes(allocator) {
        ready = textlayouttest::ReadTestFile(path, bytes);
    }

    // 첫 테이블 목록에서 tag의 줄이 있는 자리다. 없으면 0이다.
    usize FindRecord(StringView tag) const noexcept {
        constexpr usize HeaderBytes = 12;
        constexpr usize RecordBytes = 16;
        for (usize at = HeaderBytes; at + RecordBytes <= bytes.Size(); at += RecordBytes) {
            bool same = true;
            for (usize index = 0; index < 4; ++index) {
                same = same && bytes[at + index] == static_cast<uint8>(tag.Data()[index]);
            }

            if (same) {
                return at;
            }
        }

        return 0;
    }

    // tag를 다른 이름으로 바꾼다. 그 테이블이 없는 글꼴이 된다.
    bool HideTable(StringView tag) noexcept {
        const usize record = FindRecord(tag);
        if (record != 0) {
            bytes[record] = 'x';
        }

        return record != 0;
    }

    // maxp의 글리프 수를 0으로 바꾼다.
    bool ClearGlyphCount() noexcept {
        constexpr usize OffsetInRecord = 8;
        constexpr usize CountInTable = 4;
        const usize record = FindRecord("maxp");
        if (record == 0) {
            return false;
        }

        usize count = 0;
        for (usize index = 0; index < 4; ++index) {
            count = count << 8 | bytes[record + OffsetInRecord + index];
        }

        count += CountInTable;
        if (count + 2 > bytes.Size()) {
            return false;
        }

        bytes[count] = 0;
        bytes[count + 1] = 0;
        return true;
    }

    SystemAllocator allocator;
    Array<uint8> bytes;
    bool ready = false;
};

// 결과의 글자는 out의 allocator에 둔다(out이 file보다 오래 살 수 있다).
ErrorCode Inspect(FontFile& file, Array<text::FontFaceInfo>& out) noexcept {
    auto inspected = text::InspectFontFile(out.GetAllocator(), file.bytes.View(), out);
    return inspected ? ErrorCode::None : inspected.Error();
}

} // namespace

TEST(InspectFontFile_ReadsEveryFace) {
    FontFile roboto(RobotoPath);
    REQUIRE(roboto.ready);
    Array<text::FontFaceInfo> faces(roboto.allocator);
    REQUIRE(Inspect(roboto, faces) == ErrorCode::None);
    REQUIRE(faces.Size() == 1);
    CHECK(faces[0].family.View() == "Roboto" && faces[0].style.View() == "Regular");
    CHECK(faces[0].scalable && faces[0].unitsPerEm == 2048 && faces[0].glyphCount > 0);

    FontFile openType(OpenTypePath);
    REQUIRE(openType.ready && Inspect(openType, faces) == ErrorCode::None);
    CHECK(faces.Size() == 1 && faces[0].scalable && !faces[0].color);

    FontFile collection(CollectionPath);
    REQUIRE(collection.ready && Inspect(collection, faces) == ErrorCode::None);
    REQUIRE(faces.Size() == 2);
    CHECK(faces[0].family.View() == "Roboto" && faces[1].family.View() == "Noto Naskh Arabic");
    CHECK(faces[0].style.View() == "Regular" && faces[1].style.View() == "Regular");

    FontFile emoji(EmojiPath);
    REQUIRE(emoji.ready && Inspect(emoji, faces) == ErrorCode::None);
    CHECK(faces.Size() == 1 && !faces[0].scalable && faces[0].fixedSizeCount > 0);
}

// 머리만 보는 판정이 실제 파일에서도 맞다.
TEST(InspectFontFile_FileInfoMatchesRealFiles) {
    struct Row {
        const char* path;
        text::FontFileKind kind;
        uint32 faceCount;
        // 글자에 쓰는 테이블의 끝이다. 여기서부터는 잘려도 글자가 나온다.
        usize textEnd;
    };
    for (const Row& row : {
             Row{RobotoPath, text::FontFileKind::TrueType, 1, 341456},
             Row{OpenTypePath, text::FontFileKind::OpenType, 1, 14330},
             Row{EmojiPath, text::FontFileKind::TrueType, 1, 5336},
             Row{CollectionPath, text::FontFileKind::TrueTypeCollection, 2, 621120},
         }) {
        FontFile file(row.path);
        REQUIRE(file.ready);
        auto info = text::ReadFontFileInfo(file.bytes.View());
        REQUIRE(info);
        CHECK(info.Value().kind == row.kind && info.Value().faceCount == row.faceCount);
        CHECK(static_cast<bool>(text::ReadFontFileInfo(file.bytes.View().Slice(0, row.textEnd))));
        // 잘린 자리마다 손상이다.
        bool everyCutIsCorrupt = true;
        for (usize size = 0; size < row.textEnd; ++size) {
            auto cut = text::ReadFontFileInfo(file.bytes.View().Slice(0, size));
            everyCutIsCorrupt = everyCutIsCorrupt && !cut && cut.Error() == ErrorCode::CorruptData;
        }

        CHECK(everyCutIsCorrupt);
    }

    for (const char* path : {WoffPath, Woff2Path}) {
        FontFile file(path);
        REQUIRE(file.ready);
        auto info = text::ReadFontFileInfo(file.bytes.View());
        CHECK(!info && info.Error() == ErrorCode::Unsupported);
    }
}

TEST(InspectFontFile_RejectsBrokenFaces) {
    // FreeType은 CFF 글꼴의 head와 TrueType 글꼴의 maxp가 없어도 연다.
    for (const char* path : {RobotoPath, OpenTypePath}) {
        for (const StringView tag : {StringView("head"), StringView("hhea"), StringView("maxp")}) {
            FontFile file(path);
            Array<text::FontFaceInfo> faces(file.allocator);
            REQUIRE(file.ready && file.HideTable(tag));
            CHECK(Inspect(file, faces) == ErrorCode::CorruptData && faces.IsEmpty());
        }
    }
    {
        // CFF 글꼴의 글리프 수는 maxp가 아니라 CFF 테이블에서 오므로 TrueType 글꼴로만 본다.
        FontFile file(RobotoPath);
        Array<text::FontFaceInfo> faces(file.allocator);
        REQUIRE(file.ready && file.ClearGlyphCount());
        CHECK(Inspect(file, faces) == ErrorCode::CorruptData && faces.IsEmpty());
    }
    {
        // 글리프 이름도 없어 FreeType이 유니코드 문자 맵을 만들지 못한다.
        FontFile file(EmojiPath);
        Array<text::FontFaceInfo> faces(file.allocator);
        REQUIRE(file.ready && file.HideTable("cmap"));
        CHECK(Inspect(file, faces) == ErrorCode::CorruptData && faces.IsEmpty());
    }
    {
        // 둘째 face(offset 463732)의 태그를 망가뜨리면 앞의 것까지만 나온다.
        constexpr usize SecondFace = 463732;
        FontFile file(CollectionPath);
        Array<text::FontFaceInfo> faces(file.allocator);
        REQUIRE(file.ready && file.bytes.Size() > SecondFace);
        file.bytes[SecondFace] = 'x';
        CHECK(Inspect(file, faces) == ErrorCode::CorruptData && faces.Size() == 1);
    }
    {
        FontFile file(OpenTypePath);
        Array<text::FontFaceInfo> faces(file.allocator);
        REQUIRE(file.ready);
        CHECK(text::InspectFontFile(file.allocator, {}, faces).Error() == ErrorCode::CorruptData);
        // 잘린 파일을 여는 것은 실패하거나 성공할 뿐이다.
        constexpr usize Step = 97;
        for (usize size = 0; size < file.bytes.Size(); size += Step) {
            auto cut =
                text::InspectFontFile(file.allocator, file.bytes.View().Slice(0, size), faces);
            CHECK((cut ? faces.Size() == 1 : cut.Error() == ErrorCode::CorruptData));
        }
    }
}

// 메모리가 모자란 것을 손상된 글꼴로 알리지 않는다.
TEST(InspectFontFile_AllocationFailures) {
    FontFile file(OpenTypePath);
    REQUIRE(file.ready);
    const uint64 before = file.allocator.Stats().liveAllocations;
    test::NFailAllocator allocator(file.allocator);
    uint64 attempt = 1;
    for (;; ++attempt) {
        Array<text::FontFaceInfo> faces(allocator);
        allocator.FailOnAttempt(attempt);
        auto inspected = text::InspectFontFile(allocator, file.bytes.View(), faces);
        allocator.DisableFailure();
        if (inspected) {
            CHECK(faces.Size() == 1);
            break;
        }

        CHECK(inspected.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(attempt > 1 && file.allocator.Stats().liveAllocations == before);
}

// 임포트 스레드와 준비 스레드가 함께 불러도 된다.
TEST(InspectFontFile_RunsOnSeveralThreads) {
    struct Work {
        ErrorCode error = ErrorCode::NotReady;
        usize faceCount = 0;
        FontFile file{CollectionPath};
    };
    Work works[3];
    platform::Thread threads[3];
    for (usize index = 0; index < 3; ++index) {
        REQUIRE(works[index].file.ready);
        REQUIRE(threads[index].Start(
                    [](void* context) noexcept {
                        auto& work = *static_cast<Work*>(context);
                        Array<text::FontFaceInfo> faces(work.file.allocator);
                        work.error = Inspect(work.file, faces);
                        work.faceCount = faces.Size();
                    },
                    &works[index]) == platform::ThreadStatus::Success);
    }

    for (usize index = 0; index < 3; ++index) {
        CHECK(threads[index].Join() == platform::ThreadStatus::Success);
        CHECK(works[index].error == ErrorCode::None && works[index].faceCount == 2);
    }
}

} // namespace inspect_font_file_tests_file
