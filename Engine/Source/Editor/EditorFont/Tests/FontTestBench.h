#pragma once

#include "../Private/CompositeFontView.h"
#include "FontFaceTestBench.h"

#include <Base/Compiler.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Font/FontSubTypeface.generated.h>
#include <Font/FontSubTypeface.h>

// Font 창 시험의 장면이다(Docs/Design/Font 17.14절 7·8): 글꼴 파일을 임포트하면 짝으로 생기는
// Font를 편집기처럼 연다. 그 기본 typeface에는 "Default" entry 하나가 있고 임포트한 face를 쓴다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::font_test {

using asset_test::AssetEnv;

struct FontBench {
    FontBench(AssetEnv& env, const char* projectTag, const char* engineTag,
              const char* fontPath = font_import_test::RobotoPath,
              StringView name = "Title.ttf") noexcept
        : faces(env, projectTag, engineTag), view(env.allocator) {
        ready = faces.ready && faces.OpenTitle(fontPath, name) && OpenFont();
    }

    EditorPackageSet& Packages() noexcept {
        return faces.Packages();
    }

    const editor::TransactionHistory& History() const noexcept {
        return document->History();
    }

    // 실행 취소할 거래의 제목이다.
    StringView UndoTitle() const noexcept {
        return History().NextUndoTitle();
    }

    bool Undo() noexcept {
        return static_cast<bool>(faces.editing.History().Undo());
    }

    bool Redo() noexcept {
        return static_cast<bool>(faces.editing.History().Redo());
    }

    // 지금 글꼴이다. 읽지 못하면 빈 목록이다.
    const editor::CompositeFontView& View() noexcept {
        if (!editor::ReadCompositeFont(document->History(), font, view)) {
            view.families.Clear();
        }

        return view;
    }

    // family의 entry 번째 이름이 expected인지다.
    bool EntryIsNamed(usize family, usize entry, StringView expected) noexcept {
        const editor::CompositeFontView& now = View();
        if (family >= now.families.Size() || entry >= now.families[family].entries.Size()) {
            return false;
        }

        const auto name =
            faces.Registry().Names()->Acquire(now.families[family].entries[entry].name);
        return name && name.Value().View() == expected;
    }

    Font* Object() noexcept {
        return asset_test::Pointer<Font>(faces.Registry(), font);
    }

    font_face_test::FontFaceBench faces;
    editor::CompositeFontView view;
    AssetId asset{};
    ObjectHandle font{};
    editor::AssetDocument* document = nullptr;
    bool ready = false;

private:
    bool OpenFont() noexcept {
        const AssetIndexEntry* const entry = faces.scene.scene.Entry("/Game/Title_Font");
        if (entry == nullptr) {
            return false;
        }

        asset = entry->id;
        const auto package = Packages().Open(asset);
        auto opened = package ? faces.editing.OpenDocument(asset)
                              : Result<editor::AssetDocument*>::Failure(package.Error());
        if (!opened) {
            return false;
        }

        document = opened.Value();
        const auto object =
            faces.Registry().FindChild(Packages().Access(), package.Value(), StringView());
        font = object ? object.Value() : ObjectHandle{};
        return Object() != nullptr && View().families.Size() == 2;
    }
};

} // namespace rocks::font_test

#endif // ROCKS_WITH_EDITOR_DATA
