#include "../Private/CompositeFontEdits.h"
#include "../Private/TypefaceEntryNames.h"
#include "FontTestBench.h"

#include <Base/Compiler.h>
#include <TestSupport/Test.h>

// 조합 글꼴의 편집이다(Docs/Design/Font 17.5절): 편집 하나가 실행 취소 하나이고 제목이 있다. 같은
// 값은 기록을 남기지 않는다. 그사이 바뀐 칸은 고치지 않는다.
#if ROCKS_WITH_EDITOR_DATA

namespace composite_font_edits_tests_file {

using namespace rocks;
using asset_test::AssetEnv;
using editor::CompositeFontEdits;
using editor::FontFamilyKind;
using editor::FontFamilyRef;
using editor::FontFamilyView;
using editor::TypefaceEntryRef;
using editor::TypefaceNameProblem;
using font_test::FontBench;

namespace {

struct EditBench {
    EditBench(AssetEnv& env, const char* projectTag, const char* engineTag) noexcept
        : font(env, projectTag, engineTag), edits(env.allocator, {.document = font.document,
                                                                  .commands = &font.faces.commands,
                                                                  .packages = &font.Packages(),
                                                                  .font = font.font}),
          ready(font.ready) {
    }

    // family의 entry 번째를 지금 읽은 것이다.
    TypefaceEntryRef Entry(usize family, uint32 entry) noexcept {
        const FontFamilyView& shown = font.View().families[family];
        return {.family = shown.ref, .index = entry, .seen = shown.entries[entry]};
    }

    // 마지막 편집의 제목이 title이고, 되돌리고 다시 하면 기록이 그대로인지다.
    bool UndoesAs(StringView title, bool (*changed)(FontBench&) noexcept) noexcept {
        return font.UndoTitle() == title && changed(font) && font.Undo() && !changed(font) &&
               font.Redo() && changed(font);
    }

    FontBench font;
    CompositeFontEdits edits;
    bool ready;
};

} // namespace

TEST(CompositeFontEdits_Entries) {
    AssetEnv env;
    EditBench at(env, "font-edit-entries", "font-edit-entries-engine");
    REQUIRE(at.ready);
    CHECK(at.edits.CanEdit() && at.font.EntryIsNamed(0, 0, "Default"));
    const ObjectHandle face = at.font.View().families[0].entries[0].face;
    REQUIRE(face == at.font.faces.face);

    const auto added = at.edits.AddEntry({});
    REQUIRE(added && added.Value() == 1);
    CHECK(at.UndoesAs("Add Font",
                      [](FontBench& font) noexcept { return font.EntryIsNamed(0, 1, "Font"); }));
    const auto second = at.edits.AddEntry({});
    REQUIRE(second && second.Value() == 2);
    CHECK(at.font.EntryIsNamed(0, 2, "Font_2"));
    CHECK(at.font.View().families[0].entries[2].face.IsNull());

    // face를 바꾸면 하위 face는 처음 것이다.
    REQUIRE(at.edits.SetEntrySubFace(at.Entry(0, 2), 3));
    CHECK(at.font.UndoTitle() == "Change Sub-Face" &&
          at.font.View().families[0].entries[2].subFaceIndex == 3);
    REQUIRE(at.edits.SetEntryFace(at.Entry(0, 2), face));
    CHECK(at.font.UndoTitle() == "Set Font Face Asset" &&
          at.font.View().families[0].entries[2].face == face &&
          at.font.View().families[0].entries[2].subFaceIndex == 0);
    REQUIRE(at.edits.SetEntryFace(at.Entry(0, 2), {}));
    CHECK(at.font.View().families[0].entries[2].face.IsNull());

    REQUIRE(at.edits.RenameEntry(at.Entry(0, 1), "Bold"));
    CHECK(at.UndoesAs("Rename Font",
                      [](FontBench& font) noexcept { return font.EntryIsNamed(0, 1, "Bold"); }));

    // 같은 값은 기록을 남기지 않는다.
    const uint64 revision = at.font.document->Revision();
    REQUIRE(at.edits.RenameEntry(at.Entry(0, 1), "Bold"));
    REQUIRE(at.edits.SetEntrySubFace(at.Entry(0, 1), 0));
    REQUIRE(at.edits.SetEntryFace(at.Entry(0, 0), face));
    CHECK(at.font.document->Revision() == revision && at.font.UndoTitle() == "Rename Font");

    REQUIRE(at.edits.RemoveEntry(at.Entry(0, 0)));
    CHECK(at.UndoesAs("Delete Font",
                      [](FontBench& font) noexcept { return font.EntryIsNamed(0, 0, "Bold"); }));
}

// 고치기 시작한 뒤에 바뀐 칸은 고치지 않는다.
TEST(CompositeFontEdits_RejectsChangedEntries) {
    AssetEnv env;
    EditBench at(env, "font-edit-stale", "font-edit-stale-engine");
    REQUIRE(at.ready && at.edits.AddEntry({}));
    const TypefaceEntryRef seen = at.Entry(0, 1);
    REQUIRE(at.edits.RenameEntry(seen, "Bold"));
    const uint64 revision = at.font.document->Revision();
    CHECK(at.edits.RenameEntry(seen, "Late").Error() == ErrorCode::NotFound);
    CHECK(at.edits.SetEntryFace(seen, at.font.faces.face).Error() == ErrorCode::NotFound);
    CHECK(at.edits.RemoveEntry(seen).Error() == ErrorCode::NotFound);
    TypefaceEntryRef outside = at.Entry(0, 1);
    outside.index = 9;
    CHECK(at.edits.RemoveEntry(outside).Error() == ErrorCode::NotFound);
    CHECK(at.font.document->Revision() == revision && at.font.EntryIsNamed(0, 1, "Bold"));

    // 지운 보조 typeface를 가리키던 것도 같다.
    const auto sub = at.edits.AddSubFamily();
    REQUIRE(sub);
    const FontFamilyRef family = at.font.View().families[2].ref;
    REQUIRE(at.edits.RemoveSubFamily(family));
    CHECK(at.edits.AddEntry(family).Error() == ErrorCode::NotFound);
    CHECK(at.edits.RemoveSubFamily(family).Error() == ErrorCode::NotFound);
    const uint64 removed = at.font.document->Revision();
    const StringView title = at.font.UndoTitle();
    CHECK(at.edits.SetDisplayName(family, "Late").Error() == ErrorCode::NotFound);
    CHECK(at.edits.SetCultures(family, "ko").Error() == ErrorCode::NotFound);
    CHECK(at.edits.AddRange(family).Error() == ErrorCode::NotFound);
    CHECK(at.edits.SetScaling(family, 2.0f).Error() == ErrorCode::NotFound);
    CHECK(at.edits.BeginScaling(family).Error() == ErrorCode::NotFound && !at.edits.IsScaling());
    CHECK(at.font.document->Revision() == removed && at.font.UndoTitle() == title);
}

TEST(CompositeFontEdits_SubFamilies) {
    AssetEnv env;
    EditBench at(env, "font-edit-subs", "font-edit-subs-engine");
    REQUIRE(at.ready);
    REQUIRE(at.edits.AddSubFamily());
    CHECK(at.UndoesAs("Add Sub-Font Family",
                      [](FontBench& font) noexcept { return font.View().families.Size() == 3; }));
    REQUIRE(at.edits.AddSubFamily());
    REQUIRE(at.font.View().families.Size() == 4);
    const FontFamilyRef first = at.font.View().families[2].ref;
    const FontFamilyRef second = at.font.View().families[3].ref;
    CHECK(!first.IsSame(second) && first.kind == FontFamilyKind::Sub);

    REQUIRE(at.edits.SetDisplayName(first, "Korean"));
    CHECK(at.UndoesAs("Set Font Family Display Name", [](FontBench& font) noexcept {
        return font.View().families[2].displayName.View() == "Korean";
    }));

    // 빈 항목과 겹친 언어는 버린다.
    REQUIRE(at.edits.SetCultures(first, " ko ; ja;;ko;"));
    CHECK(at.UndoesAs("Set Cultures", [](FontBench& font) noexcept {
        const Array<Name>& cultures = font.View().families[2].cultures;
        NamePool& names = *font.faces.Registry().Names();
        return cultures.Size() == 2 && cultures[0] == names.TryIntern("ko").Value() &&
               cultures[1] == names.TryIntern("ja").Value();
    }));

    const auto entry = at.edits.AddOverride(first, at.font.View().families[0].entries[0].name);
    REQUIRE(entry && entry.Value() == 0);
    CHECK(at.UndoesAs("Add Font Override",
                      [](FontBench& font) noexcept { return font.EntryIsNamed(2, 0, "Default"); }));
    CHECK(at.edits.AddOverride(first, at.font.View().families[0].entries[0].name).Error() ==
          ErrorCode::AlreadyExists);

    // 앞의 것을 지워도 뒤의 것은 같은 typeface다.
    REQUIRE(at.edits.RemoveSubFamily(first));
    CHECK(at.UndoesAs("Delete Sub-Font Family",
                      [](FontBench& font) noexcept { return font.View().families.Size() == 3; }));
    CHECK(at.font.View().families[2].ref.IsSame(second));
    REQUIRE(at.font.Undo());
    CHECK(at.font.View().families[2].ref.IsSame(first) && at.font.EntryIsNamed(2, 0, "Default"));

    // 지우면 객체도 사라진다(파일에 남지 않는 것은 AssetSubobjectEdit 시험이 본다).
    REQUIRE(at.font.Redo());
    CHECK(!at.font.faces.Registry().FindChild(at.font.Packages().Access(), at.font.font,
                                              "SubTypeface"));
}

TEST(CompositeFontEdits_Ranges) {
    AssetEnv env;
    EditBench at(env, "font-edit-ranges", "font-edit-ranges-engine");
    REQUIRE(at.ready && at.edits.AddSubFamily());
    const FontFamilyRef sub = at.font.View().families[2].ref;
    REQUIRE(at.edits.AddRange(sub));
    CHECK(at.UndoesAs("Add Character Range", [](FontBench& font) noexcept {
        const auto& ranges = font.View().families[2].ranges;
        return ranges.Size() == 1 && ranges[0] == FontCodePointRange{0, 0};
    }));
    REQUIRE(at.edits.SetRange(sub, 0, {0, 0}, {0xAC00, 0xD7A3}));
    CHECK(at.UndoesAs("Update Character Range", [](FontBench& font) noexcept {
        return font.View().families[2].ranges[0] == FontCodePointRange{0xAC00, 0xD7A3};
    }));
    // 고치기 시작한 때의 값이 아니면 버린다.
    CHECK(at.edits.SetRange(sub, 0, {0, 0}, {1, 2}).Error() == ErrorCode::NotFound);
    CHECK(at.edits.RemoveRange(sub, 0, {0, 0}).Error() == ErrorCode::NotFound);
    CHECK(at.edits.RemoveRange(sub, 1, {0xAC00, 0xD7A3}).Error() == ErrorCode::NotFound);
    REQUIRE(at.edits.RemoveRange(sub, 0, {0xAC00, 0xD7A3}));
    CHECK(at.UndoesAs("Delete Character Range", [](FontBench& font) noexcept {
        return font.View().families[2].ranges.IsEmpty();
    }));
    // 구간은 보조 typeface에만 있다.
    CHECK(!at.edits.AddRange({}) && !at.edits.SetCultures({}, "ko"));
}

// 끄는 동안의 배율은 실행 취소 하나다. 취소하면 앞 값이고 기록이 없다.
TEST(CompositeFontEdits_ScalingDrag) {
    AssetEnv env;
    EditBench at(env, "font-edit-scaling", "font-edit-scaling-engine");
    REQUIRE(at.ready && at.edits.AddSubFamily());
    const FontFamilyRef fallback = at.font.View().families[1].ref;
    const FontFamilyRef sub = at.font.View().families[2].ref;
    REQUIRE(at.edits.SetScaling(fallback, 1.5f));
    CHECK(at.UndoesAs("Set Scaling Factor", [](FontBench& font) noexcept {
        return font.View().families[1].scalingFactor == 1.5f;
    }));

    REQUIRE(at.edits.BeginScaling(sub));
    CHECK(at.edits.IsScaling() && at.edits.BeginScaling(fallback).Error() == ErrorCode::Busy);
    at.edits.UpdateScaling(1.25f);
    CHECK(at.font.View().families[2].scalingFactor == 1.25f);
    // 0 이하는 받지 않는다.
    at.edits.UpdateScaling(-1.0f);
    CHECK(at.font.View().families[2].scalingFactor == 1.25f);
    REQUIRE(at.edits.EndScaling(2.0f));
    CHECK(!at.edits.IsScaling() && at.font.View().families[2].scalingFactor == 2.0f);
    REQUIRE(at.font.Undo());
    CHECK(at.font.View().families[2].scalingFactor == 1.0f);

    REQUIRE(at.edits.BeginScaling(fallback));
    at.edits.UpdateScaling(3.0f);
    at.edits.CancelScaling();
    CHECK(!at.edits.IsScaling() && at.font.View().families[1].scalingFactor == 1.5f);
    CHECK(at.edits.SetScaling(fallback, 0.0f).Error() == ErrorCode::InvalidArgument);
    CHECK(at.edits.SetScaling({}, 2.0f).Error() == ErrorCode::InvalidArgument);
}

TEST(CompositeFontEdits_EntryNames) {
    AssetEnv env;
    EditBench at(env, "font-edit-names", "font-edit-names-engine");
    REQUIRE(at.ready && at.edits.AddEntry({}));
    NamePool& names = *at.font.faces.Registry().Names();
    const FontFamilyView& family = at.font.View().families[0];
    const auto problem = [&](usize entry, StringView text) noexcept {
        const auto checked = editor::CheckTypefaceEntryName(names, family, entry, text);
        return checked ? checked.Value() : TypefaceNameProblem::Empty;
    };
    CHECK(problem(1, "Bold") == TypefaceNameProblem::None);
    CHECK(problem(1, "") == TypefaceNameProblem::Empty &&
          problem(1, "None") == TypefaceNameProblem::Empty);
    // 대소문자를 가리지 않는다. 자기 이름은 쓸 수 있다.
    CHECK(problem(1, "DEFAULT") == TypefaceNameProblem::Repeated &&
          problem(0, "default") == TypefaceNameProblem::None);
}

} // namespace composite_font_edits_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
