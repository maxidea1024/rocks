#pragma once

#include "../../../Runtime/TextLayoutBackend/Tests/TextLibrariesTestSupport.h"
#include "../../AssetDatabase/Tests/AssetImportSceneTestSupport.h"

#include <AssetRuntime/Package.h>

// 글꼴 임포터 시험의 장면이다(Docs/Design/Font 14.4·16.8절). 실제 글꼴 파일을 메모리 파일 시스템의
// 임포트 장면에 넣는다. 임포터를 등록하고 서비스를 초기화하는 것은 쓰는 쪽이 한다.
namespace rocks::font_import_test {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using namespace rocks::import_scene_test;

#define ROCKS_GENERATED_FONTS "Engine/Source/ThirdParty/TestFontGenerated/generated-2026-11-24/"

inline constexpr const char* OpenTypePath = ROCKS_GENERATED_FONTS "Roboto-Ascii.otf";
inline constexpr const char* CollectionPath = ROCKS_GENERATED_FONTS "Roboto-NotoNaskhArabic.ttc";
inline constexpr const char* EmojiPath = ROCKS_GENERATED_FONTS "NotoColorEmoji-U1F600.ttf";
inline constexpr const char* WoffPath = ROCKS_GENERATED_FONTS "Roboto-Regular.woff";
inline constexpr const char* RobotoPath =
    "Engine/Source/ThirdParty/TestFontRoboto/"
    "roboto-3-classic-v3.016/hinted/static/Roboto-Regular.ttf";

#undef ROCKS_GENERATED_FONTS

struct FontImportRig {
    FontImportRig(AssetEnv& env, Sources& sources, const char* tag) noexcept
        : env(env), scene(env, sources, tag),
          service(env.allocator, scene.layout, scene.Config(env)), diagnostics(env.allocator),
          warnings(env.allocator), result(env.allocator), bytes(env.allocator),
          source(env.allocator) {
    }

    // fontPath의 글꼴을 원본 파일 name으로 둔다.
    bool Put(const char* fontPath, StringView name) noexcept {
        return textlayouttest::ReadTestFile(fontPath, bytes) && PutBytes(name);
    }

    // 지금 bytes를 원본 파일 name으로 둔다.
    bool PutBytes(StringView name) noexcept {
        source.Clear();
        if (!source.TryAppend("SourceArt/") || !source.TryAppend(name)) {
            return false;
        }

        scene.files.Remove(source.View());
        return scene.files.AddFile(source.View(), bytes.View());
    }

    // 경고가 이 하나뿐인지다.
    bool Warned(AssetDiagnosticCode code, uint64 detail) const noexcept {
        return warnings.Size() == 1 && warnings[0].diagnostic.code == code &&
               warnings[0].diagnostic.detail == detail;
    }

    // path의 에셋을 열어 fn(에셋, 패키지)을 부르고 닫는다. 타입이 다르면 거짓이다.
    template <class T, class Fn>
    bool With(StringView path, Fn&& fn) noexcept {
        auto parsed = scene.layout.ParsePath(path);
        if (!parsed) {
            return false;
        }

        auto entry = service.Index().FindByPath(parsed.Value());
        if (!entry) {
            return false;
        }

        const AssetId id = entry.Value()->id;
        EditorPackageSet& packages = service.Packages();
        Array<AssetId> before(env.allocator);
        if (!packages.CollectOpen(before) || !packages.Open(id)) {
            return false;
        }

        const ObjectHandle package = packages.Find(id)->package;
        auto asset = packages.Registry().FindChild(packages.Access(), package, "");
        T* value = asset ? Pointer<T>(packages.Registry(), asset.Value()) : nullptr;
        const bool passed =
            value != nullptr && fn(*value, *Pointer<Package>(packages.Registry(), package));
        return packages.CloseOpened(before.View()) && passed;
    }

    AssetEnv& env;
    ImportScene scene;
    AssetService service;
    reflection_text::TextDiagnostics diagnostics;
    Array<EditorWarning> warnings;
    AssetImportResult result;
    AssetDiagnostic failure;
    Array<uint8> bytes;
    String source;
    bool ready = false;
};

} // namespace rocks::font_import_test
