#include <AssetDatabase/AssetSourceRoots.h>
#include <AssetDatabase/ImportRecord.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/PackageRangeReader.h>
#include <AssetRuntime/PackageReader.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>

#include <stdio.h>

// 저장소에 든 에셋이 지금 원본으로 가져온 것인지 보는 시험이다(Docs/Design/AssetSystem 4.5절).
// 원본을 고치고 다시 가져오지 않으면 쿠킹은 옛 내용으로 잘되고 화면만 틀린다. 쿠킹 없이 .rasset에
// 적힌 원본의 해시를 원본 파일과 견주고, 어긋나면 파일 이름과 다시 가져오는 명령을 찍는다.
using namespace rocks;

namespace repository_asset_source_tests {

namespace {

constexpr StringView AssetExtension = ".rasset";
constexpr StringView ContentFolder = "/Content";

// 에셋이 있는 프로젝트 폴더를 품은 폴더들이다(저장소 기준). 바로 아래 폴더 가운데 Content가 있는
// 것을 모두 본다.
constexpr const char* ProjectParents[] = {"Programs/Sandbox", "Programs/UiDemo"};

// 에셋을 저장소에 두지 않는 프로젝트다(.gitignore). 그 폴더에 있는 것은 그 컴퓨터의 작업물이다.
constexpr StringView UntrackedProject = "SkyCarrierContent";

// 원본을 저장소에 두지 않고 스크립트로 다시 만드는 폴더다(Sources/.gitignore). 원본이 없는 것은
// 정상이고, 만들어 둔 컴퓨터에서는 다른 원본과 똑같이 견준다.
struct RebuiltSources {
    StringView project;
    StringView folder;
};

constexpr RebuiltSources RebuiltSourceFolders[] = {{"TestContentSponza", "Sources/Sponza/"}};

// source가 project의 다시 만드는 원본인지다. project는 프로젝트 폴더의 경로다.
bool IsRebuiltSource(StringView project, const ImportSource& source) noexcept {
    for (const RebuiltSources& rebuilt : RebuiltSourceFolders) {
        if (project.EndsWith(rebuilt.project, StringComparison::CaseSensitive) &&
            source.relativePath.View().StartsWith(rebuilt.folder,
                                                  StringComparison::CaseSensitive)) {
            return true;
        }
    }

    return false;
}

struct Folder {
    explicit Folder(Allocator& allocator) noexcept : folders(allocator), assets(allocator) {
    }

    Array<String> folders;
    Array<String> assets;
    bool failed = false;
};

bool VisitEntry(const platform::DirectoryEntry& entry, void* context) noexcept {
    Folder& out = *static_cast<Folder*>(context);
    const StringView name(entry.name, entry.nameBytes);
    const bool isFolder = entry.info.type == platform::FileType::Directory && !entry.info.isLink;
    if (!isFolder && !name.EndsWith(AssetExtension, StringComparison::CaseSensitive)) {
        return true;
    }

    Array<String>& list = isFolder ? out.folders : out.assets;
    auto added = list.TryEmplaceBack(list.GetAllocator());
    out.failed = !added || !added.Value()->TryAssign(name);
    return !out.failed;
}

// 이 파일의 자리에서 저장소 폴더를 얻는다(Engine/Source/Developer/AssetDatabase/Tests). 끝은 `/`다.
bool RepositoryFolder(String& out) noexcept {
    constexpr uint32 LevelsBelowRepository = 6;
    const StringView source(__FILE__);
    usize cut = source.ByteCount();
    for (uint32 level = 0; level < LevelsBelowRepository && cut > 0; ++level) {
        --cut;
        while (cut > 0 && source.Data()[cut - 1] != '/' && source.Data()[cut - 1] != '\\') {
            --cut;
        }
    }

    return out.TryAssign(StringView(source.Data(), cut)).IsOk() &&
           (cut != 0 || out.TryAssign("./").IsOk());
}

class SourceCheck {
public:
    explicit SourceCheck(Allocator& allocator) noexcept
        : allocator_(allocator), repository_(allocator), buffer_(allocator) {
    }

    bool Initialize() noexcept {
        return RepositoryFolder(repository_) && buffer_.TryResize(ImportStatusReadBytes).IsOk();
    }

    // 엔진 에셋(`/Engine`)이다.
    bool CheckEngine() noexcept {
        String engine(allocator_);
        ProjectLayout layout(allocator_);
        return Join(repository_.View(), "Engine", engine) &&
               layout.Initialize({}, engine.View()).IsOk() &&
               CheckContent(layout, engine.View(), "/Engine");
    }

    // parent 바로 아래에서 Content가 있는 프로젝트를 모두 본다.
    bool CheckProjects(StringView parent) noexcept {
        String base(allocator_);
        String engine(allocator_);
        Folder found(allocator_);
        if (!Join(repository_.View(), parent, base) ||
            !Join(repository_.View(), "Engine", engine) || !List(base.View(), found)) {
            return false;
        }

        for (const String& name : found.folders) {
            String project(allocator_);
            String content(allocator_);
            if (!project.TryAppend(base.View()) || !project.TryAppend("/") ||
                !project.TryAppend(name.View()) || !Join(project.View(), ContentFolder, content)) {
                return false;
            }

            bool exists = false;
            (void)Files().DirectoryExists(content.Data(), content.ByteCount(), exists);
            if (!exists || name.View() == UntrackedProject) {
                continue;
            }

            ProjectLayout layout(allocator_);
            if (!layout.Initialize(project.View(), engine.View()) ||
                !CheckContent(layout, project.View(), "/Game")) {
                printf("  could not check the assets of %s\n", project.CStr());
                return false;
            }
        }

        return true;
    }

    // 원본이 있는 에셋의 수와, 그 가운데 어긋났거나 읽지 못한 에셋의 수다.
    uint32 Checked() const noexcept {
        return checked_;
    }

    uint32 Failures() const noexcept {
        return failures_;
    }

private:
    static platform::FileSystem& Files() noexcept {
        return platform::PhysicalFileSystem();
    }

    static bool Join(StringView folder, StringView name, String& out) noexcept {
        out.Clear();
        return out.TryAppend(folder).IsOk() && out.TryAppend(name).IsOk();
    }

    static bool List(StringView folder, Folder& out) noexcept {
        const platform::FileStatus listed =
            Files().EnumerateDirectory(folder.Data(), folder.ByteCount(), &VisitEntry, &out);
        return listed && !out.failed;
    }

    // root 폴더의 Content 아래 .rasset을 모두 본다. mount는 논리 경로의 앞부분이다.
    bool CheckContent(const ProjectLayout& layout, StringView root, StringView mount) noexcept {
        AssetSourceRoots roots(allocator_, layout);
        // Content 기준 상대 폴더다(빈 문자열이거나 `/`로 시작한다).
        Array<String> pending(allocator_);
        if (!roots.Load(Files()) || !pending.TryEmplaceBack(allocator_)) {
            return false;
        }

        String content(allocator_);
        if (!Join(root, ContentFolder, content)) {
            return false;
        }

        while (!pending.IsEmpty()) {
            const String relative = Move(pending[pending.Size() - 1]);
            (void)pending.TryPopBack();
            String folder(allocator_);
            Folder found(allocator_);
            if (!Join(content.View(), relative.View(), folder) || !List(folder.View(), found)) {
                printf("  could not list %s\n", folder.CStr());
                return false;
            }

            for (const String& name : found.folders) {
                auto child = pending.TryEmplaceBack(allocator_);
                if (!child || !child.Value()->TryAppend(relative.View()) ||
                    !child.Value()->TryAppend("/") || !child.Value()->TryAppend(name.View())) {
                    return false;
                }
            }

            for (const String& name : found.assets) {
                String logical(allocator_);
                if (!logical.TryAppend(mount) || !logical.TryAppend(relative.View()) ||
                    !logical.TryAppend("/") ||
                    !logical.TryAppend(
                        StringView(name.Data(), name.ByteCount() - AssetExtension.ByteCount())) ||
                    !folder.TryAppend("/") || !folder.TryAppend(name.View())) {
                    return false;
                }

                if (!CheckAsset(roots, folder.View(), logical.View(), root)) {
                    printf("  could not read the import record of %s\n", folder.CStr());
                    ++failures_;
                }

                if (!Join(content.View(), relative.View(), folder)) {
                    return false;
                }
            }
        }

        return true;
    }

    // 패키지의 원본 기록을 지금 파일과 견준다. 원본 없이 만든 것과 다른 패키지의 출력(참조 기록)은
    // 볼 것이 없다. 읽지 못하면 거짓이다.
    bool CheckAsset(const AssetSourceRoots& roots, StringView path, StringView logical,
                    StringView project) noexcept {
        FilePackageRangeReader reader;
        if (!reader.Open(Files(), path)) {
            return false;
        }

        PackageReadOptions options;
        options.expectedKind = PackageKind::Editor;
        auto view = ReadPackageIndex(allocator_, reader, options);
        if (!view) {
            return false;
        }

        const PackageContents& contents = view.Value().contents;
        if (contents.importRecord.IsEmpty()) {
            return true;
        }

        const AssetId id = contents.header.assetId;
        auto record = ReadImportRecord(allocator_, id, contents.importRecord);
        if (!record) {
            return false;
        }

        if (!record.Value().OwnedBy(id) || record.Value().IsGenerated()) {
            return true;
        }

        ++checked_;
        for (const ImportSource& source : record.Value().sources) {
            const char* const reason = WhyStale(roots, project, source);
            if (reason == nullptr) {
                continue;
            }

            ++failures_;
            printf(
                "  %.*s\n    its source '%s' (root '%s') %s\n    import it again: RocksCommandlet "
                "asset-reimport %.*s --project=%.*s%s\n",
                static_cast<int>(path.ByteCount()), path.Data(), source.relativePath.CStr(),
                source.root.CStr(), reason, static_cast<int>(logical.ByteCount()), logical.Data(),
                static_cast<int>(project.ByteCount()), project.Data(),
                source.root.IsEmpty() ? " --source=<a file inside the project>" : "");
            // 다시 가져오면 원본을 모두 새로 읽는다. 에셋마다 하나만 알린다.
            break;
        }

        return true;
    }

    // 어긋난 까닭이다. 지금 파일과 같으면 null이다.
    const char* WhyStale(const AssetSourceRoots& roots, StringView project,
                         const ImportSource& source) noexcept {
        // 루트 없이 절대 경로로 적힌 원본은 다른 컴퓨터에서 찾을 수 없다.
        if (source.root.IsEmpty()) {
            return "is recorded as an absolute path, so other machines cannot find it";
        }

        String path(allocator_);
        if (!roots.Resolve(source.root.View(), source.relativePath.View(), path)) {
            return "has a source root that this project does not have";
        }

        ErrorCode error = ErrorCode::None;
        switch (CheckImportSource(Files(), path.View(), source.bytes, source.hash, buffer_.View(),
                                  error)) {
        case AssetDiagnosticCode::None:
            return nullptr;
        case AssetDiagnosticCode::MissingSource:
            return IsRebuiltSource(project, source) ? nullptr : "does not exist";
        case AssetDiagnosticCode::SourceChanged:
            return "has changed since the asset was imported";
        default:
            return "could not be read";
        }
    }

    Allocator& allocator_;
    // 끝이 `/`인 저장소 폴더다.
    String repository_;
    Array<uint8> buffer_;
    uint32 checked_ = 0;
    uint32 failures_ = 0;
};

} // namespace

} // namespace repository_asset_source_tests

TEST(AssetDatabase_RepositoryAssetsMatchTheirSources) {
    using namespace repository_asset_source_tests;
    SystemAllocator allocator;
    SourceCheck check(allocator);
    REQUIRE(check.Initialize());
    CHECK(check.CheckEngine());
    for (const char* parent : ProjectParents) {
        CHECK(check.CheckProjects(parent));
    }

    // 폴더를 잘못 찾아 하나도 보지 않은 것을 통과로 세지 않는다.
    CHECK(check.Checked() != 0);
    CHECK(check.Failures() == 0);
}
