#include "../Private/Instances/MaterialInstanceRow.h"
#include "../Private/Instances/MaterialInstanceTextureCheck.h"
#include "MaterialInstanceDetailsTestPanel.h"
#include "MaterialInstanceTestBench.h"

#include <Base/Compiler.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Localization/TextContext.h>
#include <Material/FontParameterOverride.h>

// 인스턴스 창의 글꼴 줄 시험이다(Docs/Design/MaterialSystem 6.15절 6·7항): 글꼴과 페이지를 함께
// 쓰고 되돌리는지, 두 자식 줄, 쓸 수 없는 페이지와 샘플러 종류의 알림을 본다.
#if ROCKS_WITH_EDITOR_DATA

namespace material_instance_test {

namespace {

using editor::MaterialTextureFinding;
using editor::MaterialTextureProblem;

constexpr uint64 CaptionFontId = 4720;
constexpr uint64 LiveFontId = 4721;
constexpr Guid CaptionParameter{0x4d49, 30};
constexpr int32 SecondPage = 1;
constexpr int32 EmptyPage = 2;
constexpr int32 OutsidePage = 3;
constexpr StringView FontGroup = "Font Parameter Values";

// F_Caption의 페이지는 T_Old, T_New, 빈 칸이다. F_Live는 문자를 그때그때 그린다. Caption은
// F_Caption의 페이지 0을 기본값으로 가진 글꼴 파라미터다.
struct FontBench : MaterialInstanceBench {
    FontBench() noexcept {
        ok = ok && MakeAsset<Font>("F_Caption", CaptionFontId) &&
             MakeAsset<Font>("F_Live", LiveFontId) && FillFonts() &&
             WithBorrow<Material>(set->Registry(), RepresentativeOf(*set, BaseMaterialId),
                                  [&](Material& material) noexcept {
                                      return AddParameter(
                                          material, "Material.FontSampleParameter", "Caption",
                                          CaptionParameter, [&](NodePropertyWriter& out) noexcept {
                                              return WriteAsset(out, "font", CaptionFontId);
                                          });
                                  }) &&
             Start();
        row = ok ? RowOf("Caption") : IndexNone;
    }

    bool FillFonts() noexcept {
        ObjectRegistry& registry = set->Registry();
        const ObjectHandle font = RepresentativeOf(*set, CaptionFontId);
        return WithBorrow<Font>(
                   registry, font,
                   [&](Font& value) noexcept {
                       value.cacheType = FontCacheType::Prebaked;
                       const auto add = [&](ObjectHandle page) noexcept {
                           return registry
                               .AddReference(set->Access(), font, value.prebaked.pages, page)
                               .IsOk();
                       };
                       return add(RepresentativeOf(*set, OldTextureId)) &&
                              add(RepresentativeOf(*set, NewTextureId)) && add(ObjectHandle{});
                   }) &&
               WithBorrow<Font>(registry, RepresentativeOf(*set, LiveFontId),
                                [](Font& value) noexcept {
                                    value.cacheType = FontCacheType::OnDemand;
                                    return true;
                                });
    }

    FieldValue Integer(int32 value) noexcept {
        FieldValue field(env.allocator);
        field.kind = ValueKind::Int32;
        field.signedInteger = value;
        return field;
    }

    bool SetPage(int32 page) noexcept {
        const bool written = Set(instances->RowObject(row), "font.page", Integer(page)).IsSuccess();
        instances->Flush();
        return written;
    }

    bool SetFont(uint64 font) noexcept {
        const bool written =
            Set(instances->RowObject(row), "font.font.assetId", Asset(font)).IsSuccess();
        instances->Flush();
        return written;
    }

    // 인스턴스에 저장된 override가 (font, page) 하나뿐인가다.
    bool Stores(uint64 font, int32 page) noexcept {
        return With(ChildInstanceId, [&](MaterialInstance& instance) noexcept {
            return instance.fontOverrides.Size() == 1 &&
                   instance.fontOverrides[0].font.Handle() == RepresentativeOf(*set, font) &&
                   instance.fontOverrides[0].page == page;
        });
    }

    bool StoresNothing() noexcept {
        return With(ChildInstanceId, [](MaterialInstance& instance) noexcept {
            return instance.fontOverrides.IsEmpty();
        });
    }

    MaterialTextureFinding Check() noexcept {
        used.Clear();
        auto found = editor::CheckMaterialInstanceTexture(*set, catalog.Catalog(),
                                                          instances->Rows()[row], used);
        CHECK(found);
        return found ? found.Value() : MaterialTextureFinding{};
    }

    bool ConfigureNew(TextureCompressionSettings compression, bool srgb) noexcept {
        return WithBorrow<Texture2D>(set->Registry(), RepresentativeOf(*set, NewTextureId),
                                     [&](Texture2D& texture) noexcept {
                                         texture.compressionSettings = compression;
                                         texture.srgb = srgb ? 1 : 0;
                                         return true;
                                     });
    }

    usize row = IndexNone;
    Array<AssetId> used{env.allocator};
};

bool DescribesFont(const MaterialTextureFinding& finding, StringView expected) noexcept {
    auto shown =
        ResolveText(editor::DescribeMaterialTextureFinding(finding), TextContextSnapshot::Source());
    return shown && shown.Value().value.View() == expected;
}

} // namespace

// 켜면 물려받은 글꼴과 페이지에서 시작하고, 어느 쪽을 고쳐도 둘이 한 override에 undo 하나로 쓰인다.
TEST(MaterialInstanceFont_WritesFontAndPage) {
    FontBench bench;
    REQUIRE(bench.ok && bench.row != IndexNone);
    const MaterialInstanceRow& row = bench.instances->Rows()[bench.row];
    CHECK(row.cell == MaterialInstanceCell::Font);
    CHECK(row.inherited.asset == FixedId(CaptionFontId).value && row.inherited.fontPage == 0);
    CHECK(!bench.SetPage(SecondPage));

    REQUIRE(bench.Override(bench.row, true));
    CHECK(bench.Stores(CaptionFontId, 0));
    REQUIRE(bench.SetPage(SecondPage));
    CHECK(bench.Stores(CaptionFontId, SecondPage));
    CHECK(editor::DiffersFromParent(bench.instances->Rows()[bench.row]));
    REQUIRE(bench.SetFont(LiveFontId));
    CHECK(bench.Stores(LiveFontId, SecondPage));

    REQUIRE(bench.Undo());
    CHECK(bench.Stores(CaptionFontId, SecondPage));
    REQUIRE(bench.Undo());
    CHECK(bench.Stores(CaptionFontId, 0));
    REQUIRE(bench.Redo());
    CHECK(bench.Stores(CaptionFontId, SecondPage));

    // 껐다 켜면 두 값을 모두 기억한다.
    REQUIRE(bench.Override(bench.row, false));
    CHECK(bench.StoresNothing());
    REQUIRE(bench.Override(bench.row, true));
    CHECK(bench.Stores(CaptionFontId, SecondPage));
}

// 되돌리기는 페이지만 달라도 있고, 글꼴과 페이지를 모두 부모의 것으로 바꾼다.
TEST(MaterialInstanceFont_ResetsBoth) {
    FontBench bench;
    REQUIRE(bench.ok && bench.row != IndexNone);
    REQUIRE(bench.Override(bench.row, true) && bench.SetFont(LiveFontId) &&
            bench.SetPage(SecondPage));
    const ObjectHandle object = bench.instances->RowObject(bench.row);
    PropertyPathBuffer path;
    REQUIRE(bench.PathOf(object, "font", path));
    REQUIRE(bench.instances->Reset(Span<const ObjectHandle>(&object, 1), path.View()));
    CHECK(bench.Stores(CaptionFontId, 0));
    CHECK(!editor::DiffersFromParent(bench.instances->Rows()[bench.row]));
    REQUIRE(bench.SetPage(SecondPage));
    CHECK(editor::DiffersFromParent(bench.instances->Rows()[bench.row]));
}

// 파라미터 한 줄 아래에 글꼴과 페이지의 줄이 있다. 쓸 수 없는 페이지면 줄에 까닭이 보인다.
TEST(MaterialInstanceFont_ShowsTwoRows) {
    FontBench bench;
    REQUIRE(bench.ok && bench.row != IndexNone && bench.Override(bench.row, true));
    DetailsPanel panel(bench);
    REQUIRE(panel.ready);
    panel.details->SetFilter({.showInactive = true});
    const uint64 caption = panel.Find({"Parameter Groups", FontGroup, "Caption"});
    REQUIRE(caption != 0);
    CHECK(panel.Lists(caption, {"Font Value", "Font Page"}));

    REQUIRE(bench.SetPage(OutsidePage));
    panel.details->Update();
    ui::PropertyGridItem item;
    REQUIRE(panel.Source().Describe(panel.Find({"Parameter Groups", FontGroup, "Caption"}), item));
    CHECK(item.nameWarningIsError);
    CHECK(panel.Shows(item.nameWarning, "Font page 3 does not exist. The font has 3 pages."));
}

// 인스턴스가 쓸 수 없는 글꼴과 페이지는 까닭마다 다른 오류다. 다른 페이지로 바꾸지 않는다.
TEST(MaterialInstanceFont_ReportsUnusablePages) {
    FontBench bench;
    REQUIRE(bench.ok && bench.row != IndexNone);
    CHECK(bench.Check() == MaterialTextureFinding{});
    // 글꼴이나 페이지의 텍스처가 바뀌면 다시 본다.
    CHECK(bench.used.Size() == 2 && bench.used.Contains(FixedId(CaptionFontId)) &&
          bench.used.Contains(FixedId(OldTextureId)));

    REQUIRE(bench.Override(bench.row, true) && bench.SetPage(SecondPage));
    CHECK(bench.Check() == MaterialTextureFinding{});
    CHECK(bench.used.Size() == 3 && bench.used.Contains(FixedId(NewTextureId)));

    const struct {
        uint64 font;
        int32 page;
        FontPageIssue issue;
        StringView text;
    } cases[] = {
        {CaptionFontId, OutsidePage, FontPageIssue::PageOutOfRange,
         "Font page 3 does not exist. The font has 3 pages."},
        {CaptionFontId, -1, FontPageIssue::PageOutOfRange,
         "Font page -1 does not exist. The font has 3 pages."},
        {CaptionFontId, EmptyPage, FontPageIssue::MissingPage,
         "Font page 2 has no texture. Reimport the font."},
        {LiveFontId, 0, FontPageIssue::NotPrebaked,
         "This font draws its glyphs on demand. Only prebaked fonts can be used in a material."},
    };
    for (const auto& item : cases) {
        REQUIRE(bench.SetFont(item.font) && bench.SetPage(item.page));
        const MaterialTextureFinding found = bench.Check();
        CHECK(found.problem == MaterialTextureProblem::FontPage && found.IsError());
        CHECK(found.fontIssue == item.issue);
        CHECK(DescribesFont(found, item.text));
        CHECK(bench.used.Contains(FixedId(item.font)));
    }

    // 덮었지만 비운 글꼴은 부모의 값을 쓰므로 알릴 것이 없다.
    MaterialInstanceRow row(bench.env.allocator);
    row.cell = MaterialInstanceCell::Font;
    auto found =
        editor::CheckMaterialInstanceTexture(*bench.set, bench.catalog.Catalog(), row, bench.used);
    CHECK(found && found.Value() == MaterialTextureFinding{});

    row.own.value.asset = Guid{0x4d49, 99};
    found =
        editor::CheckMaterialInstanceTexture(*bench.set, bench.catalog.Catalog(), row, bench.used);
    REQUIRE(found && found.Value().fontIssue == FontPageIssue::MissingFont);
    CHECK(DescribesFont(found.Value(), "This font is missing or cannot be opened."));
}

// 셰이더는 기본 페이지의 샘플러 종류로 지어진다. 다른 종류의 페이지는 경고이고 막지 않는다.
TEST(MaterialInstanceFont_ReportsSamplerTypes) {
    FontBench bench;
    REQUIRE(bench.ok && bench.row != IndexNone);
    REQUIRE(bench.ConfigureNew(TextureCompressionSettings::DistanceFieldFont, false));
    REQUIRE(bench.Override(bench.row, true) && bench.SetPage(SecondPage));
    const MaterialTextureFinding found = bench.Check();
    CHECK(found.problem == MaterialTextureProblem::SamplerType && !found.IsError());
    CHECK(found.sampler == material::SamplerType::Color &&
          found.textureSampler == material::SamplerType::DistanceFieldFont);

    REQUIRE(bench.ConfigureNew(TextureCompressionSettings::Default, true));
    CHECK(bench.Check() == MaterialTextureFinding{});
}

} // namespace material_instance_test

#endif // ROCKS_WITH_EDITOR_DATA
