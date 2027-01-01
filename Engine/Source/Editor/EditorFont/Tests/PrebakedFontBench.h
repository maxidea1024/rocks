#pragma once

#include "../Private/CompositeFontEdits.h"
#include "../Private/FontPages.h"
#include "../Private/FontTypeEdits.h"
#include "FontTestBench.h"

#include <Base/Compiler.h>
#include <FontTools/PrebakedFontImporter.h>
#include <ReflectionText/TextAssignments.h>
#include <TextLayoutBackend/BakeFontGlyphs.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

// 미리 구운 글꼴의 편집 시험이 함께 쓰는 장면이다(Docs/Design/Font 17.14절 9): On Demand인
// "/Game/Title_Font"를 편집기처럼 열어 실제 글꼴 파일로 굽는다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::font_test {

inline constexpr StringView TitleFontPath = "/Game/Title_Font";

struct PrebakedBench {
    PrebakedBench(AssetEnv& env, const char* projectTag, const char* engineTag) noexcept
        : font(env, projectTag, engineTag), tokens(env.allocator), pages(env.allocator) {
        importer.SetBaker(&text::BakeFontGlyphs);
        ready = font.ready &&
                RegisterPrebakedFontImporter(&importer, font.faces.scene.importers, tokens);
    }

    // 종류를 바꾸며 굽는다. 글자는 A·B·C이고 file은 SourceArt의 이름이다.
    ErrorCode Switch(StringView file, StringView height = "20") noexcept {
        editor::PrebakedSwitchEdits edits(font.faces.allocator, font.Packages(), font.font);
        return Import(file, height,
                      {.importer = PrebakedFontImporterName,
                       .title = editor::FontTypeEditTitle,
                       .edits = &edits});
    }

    // 이미 Prebaked인 글꼴을 기록된 원본으로 다시 굽는다.
    ErrorCode Rebake(StringView height) noexcept {
        return Import({}, height, {});
    }

    // 지금 페이지들이다. 읽지 못하면 빈 목록이다.
    const Array<editor::FontPageView>& Pages() noexcept {
        if (!editor::ReadFontPages(font.document->History(), font.Packages(), font.font, pages)) {
            pages.Clear();
        }

        return pages;
    }

    bool IsPrebaked() noexcept {
        return font.Object()->cacheType == FontCacheType::Prebaked;
    }

    // 페이지의 지금 화소다. 읽지 못하면 빈 배열이다.
    Array<uint8> Pixels(const editor::FontPageView& page) noexcept {
        Allocator& allocator = font.faces.allocator;
        Array<uint8> scratch(allocator);
        Array<uint8> copy(allocator);
        const EditorPackageInfo* const info = font.Packages().Find(page.asset);
        if (info == nullptr || info->store == nullptr) {
            return copy;
        }

        const auto read = info->store->ReadTransientBulk(page.pixels, scratch);
        if (!read || !copy.TryAppend(read.Value())) {
            copy.Clear();
        }

        return copy;
    }

    // 임포터는 등록보다 오래 산다.
    PrebakedFontImporter importer;
    FontBench font;
    Array<AssetImporterRegistration> tokens;
    Array<editor::FontPageView> pages;
    bool ready = false;

private:
    ErrorCode Import(StringView file, StringView height,
                     const editor::AssetImporterSwitch& change) noexcept {
        const reflection_text::TextAssignment options[] = {{.path = "height", .value = height},
                                                           {.path = "characters", .value = "ABC"}};
        const String path =
            file.IsEmpty() ? String(font.faces.allocator) : font.faces.scene.SourcePath(file);
        const auto done = font.faces.Session().ReimportOpen(
            TitleFontPath, path.View(), options, change, font.faces.editing, font.faces.report);
        return done ? ErrorCode::None : done.Error();
    }
};

} // namespace rocks::font_test

#endif // ROCKS_WITH_EDITOR_DATA
