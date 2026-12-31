#include "PrebakedFontBench.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// 구운 페이지를 파일로 내보내고 읽는다(Docs/Design/Font 17.7·17.14절 9): 내보낸 파일을 그대로
// 읽으면 화소가 같고, 넣을 수 없는 그림은 까닭을 알리며, 바꾸기는 실행 취소 하나다.
#if ROCKS_WITH_EDITOR_DATA

namespace font_pages_tests_file {

using namespace rocks;
using asset_test::AssetEnv;
using editor::FontPageFileProblem;
using editor::FontPageShape;
using editor::FontPageUpdate;
using editor::FontPageView;
using font_test::PrebakedBench;

namespace {

bool SamePixels(Span<const uint8> a, Span<const uint8> b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize index = 0; index < a.Size(); ++index) {
        if (a[index] != b[index]) {
            return false;
        }
    }

    return true;
}

// pixels를 shape의 PNG로 만들어 into로 읽은 결과다.
FontPageFileProblem RoundTrip(Allocator& allocator, const FontPageShape& shape,
                              Span<const uint8> pixels, const FontPageShape& into,
                              Array<uint8>& out) noexcept {
    Array<uint8> file(allocator);
    if (!editor::EncodeFontPage(allocator, shape, pixels, file)) {
        return FontPageFileProblem::Unreadable;
    }

    const auto check = editor::DecodeFontPage(allocator, file.View(), "Page.png", into, out);
    return check ? check.Value().problem : FontPageFileProblem::Unreadable;
}

ErrorCode Update(PrebakedBench& at, uint32 page, const Array<uint8>& pixels) noexcept {
    Allocator& allocator = at.font.faces.allocator;
    Array<FontPageUpdate> updates(allocator);
    FontPageUpdate update(allocator);
    update.page = page;
    if (!update.pixels.TryAppend(pixels.View()) || !updates.TryPushBack(Move(update))) {
        return ErrorCode::OutOfMemory;
    }

    const Array<FontPageView>& pages = at.Pages();
    const auto done = editor::UpdateFontPages(at.font.faces.editing.History(), at.font.Packages(),
                                              pages.View(), Move(updates));
    return done ? ErrorCode::None : done.Error();
}

} // namespace

TEST(FontPageFile_KeepsPixels) {
    SystemAllocator allocator;
    // 알파가 0인 화소의 색도 남는다.
    constexpr uint8 Color[] = {1, 2, 3, 0, 255, 254, 253, 128, 9, 8, 7, 255, 0, 0, 0, 1};
    constexpr FontPageShape ColorShape{TextureSourceFormat::RGBA8, 2, 2};
    Array<uint8> read(allocator);
    CHECK(RoundTrip(allocator, ColorShape, Color, ColorShape, read) == FontPageFileProblem::None &&
          SamePixels(read.View(), Color));

    constexpr uint8 Gray[] = {7, 0, 200, 90};
    constexpr FontPageShape GrayShape{TextureSourceFormat::GA8, 2, 1};
    CHECK(RoundTrip(allocator, GrayShape, Gray, GrayShape, read) == FontPageFileProblem::None &&
          SamePixels(read.View(), Gray));

    // 형식이 다르면 페이지의 형식으로 바꾼다.
    constexpr uint8 Expected[] = {7, 7, 7, 0, 200, 200, 200, 90};
    CHECK(RoundTrip(allocator, GrayShape, Gray, {TextureSourceFormat::RGBA8, 2, 1}, read) ==
              FontPageFileProblem::None &&
          SamePixels(read.View(), Expected));
}

TEST(FontPageFile_RejectsUnusableImages) {
    SystemAllocator allocator;
    constexpr FontPageShape Shape{TextureSourceFormat::RGBA8, 2, 1};
    Array<uint8> read(allocator);
    constexpr uint8 Small[] = {1, 1, 1, 0};
    CHECK(RoundTrip(allocator, {TextureSourceFormat::RGBA8, 1, 1}, Small, Shape, read) ==
              FontPageFileProblem::WrongSize &&
          read.IsEmpty());
    // 모두 불투명하거나 알파가 없는 그림이다.
    constexpr uint8 Opaque[] = {1, 1, 1, 255, 2, 2, 2, 255};
    CHECK(RoundTrip(allocator, Shape, Opaque, Shape, read) == FontPageFileProblem::NoAlpha &&
          read.IsEmpty());
    constexpr uint8 Plain[] = {1, 2};
    CHECK(RoundTrip(allocator, {TextureSourceFormat::G8, 2, 1}, Plain, Shape, read) ==
          FontPageFileProblem::NoAlpha);

    constexpr uint8 Garbage[] = {'n', 'o', 't', ' ', 'p', 'n', 'g'};
    const auto check = editor::DecodeFontPage(allocator, Garbage, "Page.png", Shape, read);
    REQUIRE(check);
    CHECK(check.Value().problem == FontPageFileProblem::Unreadable && check.Value().width == 0);
    // 화소의 수가 모양과 다르면 쓰지 않는다.
    CHECK(!editor::EncodeFontPage(allocator, Shape, Small, read));
}

TEST(FontPages_ExportAndUpdate) {
    AssetEnv env;
    PrebakedBench at(env, "font-pages", "font-pages-engine");
    REQUIRE(at.ready && at.Pages().IsEmpty());
    REQUIRE(at.Switch("Title.ttf") == ErrorCode::None && at.Pages().Size() == 1);
    const FontPageView page = at.Pages()[0];
    const Array<uint8> original = at.Pixels(page);
    REQUIRE(original.Size() == usize{page.shape.width} * page.shape.height * 4);

    const auto name = editor::FontPageFileName(env.allocator, "Title_Font", 0);
    REQUIRE(name && name.Value().View() == "Title_Font_Page_0.png");
    const String path = at.font.faces.scene.SourcePath(name.Value().View());
    REQUIRE(editor::ExportFontPage(env.allocator, at.font.Packages(), page, path.View()));
    Array<uint8> file(env.allocator);
    REQUIRE(font_face_test::ReadBytes(path.View(), file));
    Array<uint8> edited(env.allocator);
    const auto check =
        editor::DecodeFontPage(env.allocator, file.View(), path.View(), page.shape, edited);
    REQUIRE(check && check.Value().problem == FontPageFileProblem::None);
    CHECK(SamePixels(edited.View(), original.View()));

    // 손질한 화소가 페이지에 들어가고 되돌려진다.
    edited[3] = static_cast<uint8>(edited[3] ^ 0x55);
    REQUIRE(Update(at, 0, edited) == ErrorCode::None);
    CHECK(at.font.UndoTitle() == "Update Font Pages" &&
          SamePixels(at.Pixels(at.Pages()[0]).View(), edited.View()));
    CHECK(at.font.Packages().Find(page.asset)->dirty);
    REQUIRE(at.font.Undo());
    CHECK(SamePixels(at.Pixels(at.Pages()[0]).View(), original.View()));
    REQUIRE(at.font.Redo());
    CHECK(SamePixels(at.Pixels(at.Pages()[0]).View(), edited.View()));
}

TEST(FontPages_RejectsBadUpdates) {
    AssetEnv env;
    PrebakedBench at(env, "font-pages-bad", "font-pages-bad-engine");
    REQUIRE(at.ready && at.Switch("Title.ttf") == ErrorCode::None && at.Pages().Size() == 1);
    const FontPageView page = at.Pages()[0];
    const Array<uint8> original = at.Pixels(page);
    const usize undoCount = at.font.History().UndoCount();
    Array<uint8> small(env.allocator);
    REQUIRE(small.TryResize(4));
    CHECK(Update(at, 0, small) == ErrorCode::InvalidArgument);
    CHECK(Update(at, 1, original) == ErrorCode::NotFound);

    // 하나라도 잘못이면 앞의 것도 넣지 않는다.
    Array<FontPageUpdate> updates(env.allocator);
    for (const uint32 index : {0u, 7u}) {
        FontPageUpdate update(env.allocator);
        update.page = index;
        REQUIRE(update.pixels.TryAppend(original.View()) && updates.TryPushBack(Move(update)));
    }

    CHECK(!editor::UpdateFontPages(at.font.faces.editing.History(), at.font.Packages(),
                                   at.Pages().View(), Move(updates)));
    CHECK(at.font.History().UndoCount() == undoCount && at.Pages()[0] == page);

    // 끊긴 페이지는 내보낼 것이 없다.
    const String path = at.font.faces.scene.SourcePath("None.png");
    CHECK(editor::ExportFontPage(env.allocator, at.font.Packages(), {}, path.View()).Error() ==
          ErrorCode::NotFound);
}

} // namespace font_pages_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
