#include "../Private/LspText.h"
#include "SparksToolsLspTestSupport.h"

// `file` URI와 경로의 변환 시험이다(Docs/Design/SparksTools/06-LanguageServer.ko.md 10.6절):
// 드라이브 경로, 네트워크 경로(`//서버/공유/…`), 받지 않는 URI, 네트워크 폴더를 작업 공간으로 연
// 서버.
using namespace rocks;
namespace sparks_tools_lsp_text_tests_file {

using namespace rocks::test::sparks_lsp;
using sparks::tools::detail::LspPathFromUri;
using sparks::tools::detail::LspPathKey;
using sparks::tools::detail::LspUriFromPath;

namespace {

// 시험의 네트워크 폴더다. 아래 ShareFiles가 시험 폴더로 바꿔 읽는다.
constexpr StringView LspShareRoot = "//build$/Share";
constexpr StringView LspShareUri = "file://build%24/Share";

struct LspUriCase {
    StringView uri;
    StringView path;
};

// LspShareRoot 아래 경로를 시험 폴더의 경로로 바꿔 읽는 파일 체계다.
class ShareFiles final : public platform::FileSystem {
public:
    ShareFiles(Allocator& allocator, StringView folder) noexcept
        : allocator_(allocator), folder_(folder) {
    }

    platform::FileStatus Open(const char* path, usize pathBytes, platform::FileOpenMode mode,
                              platform::FileHandle*& out) noexcept override {
        const String real = Real(path, pathBytes);
        return Physical().Open(real.View().Data(), real.ByteCount(), mode, out);
    }

    platform::FileStatus FileExists(const char* path, usize pathBytes,
                                    bool& exists) noexcept override {
        const String real = Real(path, pathBytes);
        return Physical().FileExists(real.View().Data(), real.ByteCount(), exists);
    }

    platform::FileStatus Delete(const char* path, usize pathBytes) noexcept override {
        const String real = Real(path, pathBytes);
        return Physical().Delete(real.View().Data(), real.ByteCount());
    }

    platform::FileStatus Stat(const char* path, usize pathBytes,
                              platform::FileInfo& info) noexcept override {
        const String real = Real(path, pathBytes);
        return Physical().Stat(real.View().Data(), real.ByteCount(), info);
    }

    platform::FileStatus EnumerateDirectory(const char* path, usize pathBytes,
                                            platform::DirectoryVisitor visitor,
                                            void* context) noexcept override {
        const String real = Real(path, pathBytes);
        return Physical().EnumerateDirectory(real.View().Data(), real.ByteCount(), visitor,
                                             context);
    }

private:
    static platform::FileSystem& Physical() noexcept {
        return platform::PhysicalFileSystem();
    }

    // 네트워크 폴더 밖(그 위의 폴더 포함)은 시험 폴더의 없는 이름이다 — 실제 네트워크를 찾지
    // 않는다.
    String Real(const char* path, usize pathBytes) const noexcept {
        const StringView text(path, pathBytes);
        const bool inside = text.StartsWith(LspShareRoot, StringComparison::CaseSensitive);
        String real(allocator_);
        CHECK(real.TryAssign(folder_));
        CHECK(real.TryAppend(inside ? StringView(path + LspShareRoot.ByteCount(),
                                                 pathBytes - LspShareRoot.ByteCount())
                                    : StringView("/outside the share")));
        return real;
    }

    Allocator& allocator_;
    StringView folder_;
};

} // namespace

TEST(SparksLspText_UriPathRoundTrip) {
    // 서버 이름은 대소문자를 가리지 않으므로 소문자로 둔다. 나머지 경로는 그대로다.
    SystemAllocator allocator;
    {
        constexpr LspUriCase Cases[] = {
            {"file:///c%3A/Work/a%20b.spark", "c:/Work/a b.spark"},
            {"file:///home/me/a.spark", "/home/me/a.spark"},
            {"file://server/Share/a%20b.spark", "//server/Share/a b.spark"},
            {"file://wsl%24/Ubuntu/home/a.spark", "//wsl$/Ubuntu/home/a.spark"},
            {"file://10.0.0.7/Share/a.spark", "//10.0.0.7/Share/a.spark"},
            {"file://%ED%95%9C/Share/a.spark", "//\xED\x95\x9C/Share/a.spark"},
        };
        for (const LspUriCase& entry : Cases) {
            String path(allocator);
            auto read = LspPathFromUri(entry.uri, path);
            CHECK(read && read.Value());
            LspExpectText(path.View(), entry.path, "path of a file uri");
            String uri(allocator);
            CHECK(LspUriFromPath(entry.path, uri));
            LspExpectText(uri.View(), entry.uri, "file uri of a path");
        }

        // 같은 경로의 다른 표기다.
        constexpr LspUriCase Spellings[] = {
            {"file://localhost/c:/Work/a.spark", "c:/Work/a.spark"},
            {"file://SERVER/Share/a.spark", "//server/Share/a.spark"},
            {"file:////Server/Share/a.spark", "//server/Share/a.spark"},
        };
        for (const LspUriCase& entry : Spellings) {
            String path(allocator);
            auto read = LspPathFromUri(entry.uri, path);
            CHECK(read && read.Value());
            LspExpectText(path.View(), entry.path, "path of a file uri spelling");
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksLspText_RefusedUris) {
    // 장치 경로(`//./`, `//?/`), 서버 이름이 아닌 authority, 공유 이름이 없는 것은 받지 않는다.
    SystemAllocator allocator;
    {
        constexpr StringView Refused[] = {
            "https://server/Share/a.spark",
            "file://./pipe/name",
            "file:////./pipe/name",
            "file:////%3F/c%3A/a.spark",
            "file://user@server/Share/a",
            "file://server:445/Share/a",
            "file://[::1]/Share/a",
            "file://server%2FShare/a.spark",
            "file://server%5CShare/a",
            "file://ser%20ver/Share/a",
            "file://ser%C3/Share/a",
            "file://server",
            "file://server/",
            "file://server/Share%2Fa.spark",
        };
        for (const StringView uri : Refused) {
            String path(allocator);
            auto read = LspPathFromUri(uri, path);
            CHECK(read);
            if (!read || read.Value()) {
                LspExpectText(path.View(), uri, "a refused uri gave a path");
            }
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksLspText_PathKeys) {
    SystemAllocator allocator;
    {
        constexpr LspUriCase Keys[] = {
            {"C:\\Work\\Sub\\", "c:/Work/Sub"},
            {"\\\\Server\\Share\\Sub\\", "//server/Share/Sub"},
            {"//SERVER/Share/A.spark", "//server/Share/A.spark"},
            {"\\\\\xED\x95\x9C-PC\\Share", "//\xED\x95\x9C-pc/Share"},
            {"/Home/Me", "/Home/Me"},
        };
        for (const LspUriCase& entry : Keys) {
            String key(allocator);
            CHECK(LspPathKey(entry.uri, key));
            LspExpectText(key.View(), entry.path, "path key");
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksLspText_NetworkWorkspace) {
    // 네트워크 폴더를 연 서버는 그 모양의 URI로 발행하고, 서버 이름의 대소문자가 다른 문서도 같은
    // 파일로 본다.
    SystemAllocator allocator;
    {
        const LspFolder folder(allocator);
        REQUIRE(folder.Write("Game/SparksPackage.json5",
                             "{ name: \"Game\", sparks: 1, profile: \"core\" }\n"));
        REQUIRE(folder.Write("Game/Bad.spark", "import Nope;\n"));
        ShareFiles files(allocator, folder.Root());
        LspScript script(allocator);
        script.Initialize(1, "file://BUILD%24/Share/Game")
            .Notify("initialized")
            .Open("file://Build%24/Share/Game/Bad.spark", 4, "\nimport Nope;\n")
            .End(2);
        const LspRun run =
            LspRunScript(allocator, {}, script.text.View(), LspTestWholeChunk, files);
        CHECK(run.code == LspTestClean);
        LspExpectText(LspPublishText(allocator, run.output.View(), LspShareUri).View(),
                      "Game/Bad.spark [S0301 0:7-0:11]\n"
                      "Game/Bad.spark []\n"
                      "file://Build%24/Share/Game/Bad.spark v4 [S0301 1:7-1:11]\n",
                      "network workspace publishes");
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace sparks_tools_lsp_text_tests_file
