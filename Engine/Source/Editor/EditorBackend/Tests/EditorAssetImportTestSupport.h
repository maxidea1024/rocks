#pragma once

#include "../../../Developer/AssetDatabase/Tests/AssetImportTestSupport.h"
#include "EditorAssetSessionTestSupport.h"

#include <Base/Compiler.h>
#include <AssetDatabase/AssetImportArguments.h>
#include <AssetDatabase/AssetImporter.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Platform/File.h>

// 에디터 에셋 세션 임포트 시험 장면이다(Docs/Design/RocksStrata/23-AssetImport.ko.md 23장 23.5절):
// 시험 임포터(TestImporter — 확장자 trock) 표로 연 세션, 프로젝트 SourceArt 원본 쓰기, 시험
// 번역기(.tstone → TestImporter). EditorBackend 임포트 시험과 AssetBrowser 조작 시험이 같이 쓴다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::editor_import_test {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using namespace rocks::editor_session_test;
using namespace rocks::import_test;
using editor::EditorAssetSessionConfig;

// 번역기만 아는 확장자다(확장자 표에는 없다).
inline constexpr StringView TranslatedExtension = ".tstone";

// .tstone 원본이면 TestImporter를 고르고, 아니면 고르지 않는 번역기다(원본은 그대로).
inline Result<bool> TranslateStone(void* state, Allocator& allocator,
                                   Span<const AssetImportReservedArgument> reserved,
                                   Span<const AssetImportSourceInput> sources, StringView importer,
                                   AssetImportTranslation& out) noexcept {
    (void)allocator;
    (void)reserved;
    (void)importer;
    ++*static_cast<uint32*>(state);
    if (sources.Size() == 1 && sources[0].path.EndsWith(TranslatedExtension)) {
        out.importer = "TestImporter";
    }

    return Result<bool>::Success(true);
}

// 시험 임포터 표로 연 세션 장면이다(표·임포터·등록은 세션보다 오래 산다 — 멤버 순서). sources가
// 있으면 시험 원본 다섯(Base·Derived·Hero·Villain·Leaf)도 둔다(sources는 장면보다 오래 산다).
struct ImportSessionScene {
    ImportSessionScene(AssetEnv& env, const char* projectTag, const char* engineTag,
                       bool withTable = true, bool withTranslator = false,
                       const Sources* sources = nullptr) noexcept
        : allocator(env.allocator), importers(env.allocator, env.types),
          importer(TestImporterInfo()), scene(env, projectTag, engineTag) {
        auto registered = importers.Register(importer);
        if (registered) {
            token = rocks::Move(registered.Value());
        }

        EditorAssetSessionConfig config = scene.Config(env);
        if (withTable) {
            config.importers = &importers;
        }

        if (withTranslator) {
            config.importTranslator = {&TranslateStone, &translations};
        }

        ready = registered && scene.Prepare(env, sources) &&
                scene.MakeDirectory(scene.project.Root(), "/SourceArt") &&
                static_cast<bool>(scene.session.Open(config));
    }

    // 프로젝트 SourceArt 아래 name의 절대 경로다(세션 계약 — 레이아웃 루트가 절대 경로다).
    String SourcePath(StringView name) noexcept {
        String path(allocator);
        (void)(path.TryAssign(scene.session.Layout().Root()) && path.TryAppend("/SourceArt/") &&
               path.TryAppend(name));
        return path;
    }

    // SourceArt/name에 text를 쓴다(있으면 바꾼다).
    bool PutSource(StringView name, StringView text) noexcept {
        const String path = SourcePath(name);
        platform::File file;
        if (!file.Open(platform::PhysicalFileSystem(), path.View().Data(), path.View().ByteCount(),
                       platform::FileOpenMode::CreateAlways)) {
            return false;
        }

        const bool written = static_cast<bool>(
            file.WriteAll(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()).status);
        return static_cast<bool>(file.Close()) && written;
    }

    // SourceArt/name을 지운다.
    bool RemoveSource(StringView name) noexcept {
        const String path = SourcePath(name);
        return static_cast<bool>(
            platform::PhysicalFileSystem().Delete(path.View().Data(), path.View().ByteCount()));
    }

    // id 패키지를 열어 대표 TestAsset의 value다(못 열면 -1).
    int32 ValueOf(AssetId id) noexcept {
        EditorPackageSet& set = scene.session.Packages();
        if (!set.Open(id)) {
            return -1;
        }

        const EditorPackageInfo* info = set.Find(id);
        TestAsset* asset = info == nullptr ? nullptr : AssetOf(set, info->package);
        return asset == nullptr ? -1 : asset->value;
    }

    Allocator& allocator;
    AssetImporterTable importers;
    TestImporter importer;
    AssetImporterRegistration token;
    uint32 translations = 0;
    SessionScene scene;
    bool ready = false;
};

} // namespace rocks::editor_import_test

#endif
