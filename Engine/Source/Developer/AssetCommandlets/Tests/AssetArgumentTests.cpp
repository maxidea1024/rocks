// 에셋을 가리키는 인수 풀이(ResolveAssetArgument)의 시험이다(Docs/Design/Prefab/
// 35-Pf9cMeshBatch.ko.md 16.43.8절 3): 경로는 색인에서 찾고, AssetId는 색인을 보지 않으며, 실패는
// 명령 이름을 단 한 줄과 종료 코드 1이다.
#include "AssetCommandletTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <TestSupport/Test.h>

namespace rocks::asset_argument_tests_file {

namespace {

using namespace rocks::commandlet_host;
using namespace rocks::commandlet_test;

constexpr AssetId LevelId{Guid{0x4153534554415247ull, 1}};
constexpr AssetId UnknownId{Guid{0x4153534554415247ull, 2}};
constexpr StringView LevelPath = "/Game/Maps/Fade";
constexpr StringView CommandName = "asset-argument-test";

struct ArgumentScene {
    explicit ArgumentScene(const char* tag) noexcept
        : project(tag), captured(allocator), session(Context()) {
        CommandletOutput output = captured.Output();
        auto failure = Result<int32>::Success(1);
        if (!project.ready || !OpenSession(output, allocator, CommandName, project.root.Root(),
                                           StringView(), StringView(), true, session, failure)) {
            return;
        }

        auto path = ParseLogicalPath(allocator, LevelPath);
        EditorPackageSet& packages = session.service->Packages();
        ready = path &&
                NewLevelAsset(allocator, packages, session.types.Types(), path.Value(), LevelId) &&
                packages.Save(LevelId, session.lock, EditorSaveOptions{});
    }

    const AssetCommandContext& Context() noexcept {
        context.allocator = &allocator;
        context.modules = &test::ProcessModules();
        return context;
    }

    // 풀리면 id를 돌려주고, 아니면 null id다. 종료 코드는 code에 남는다.
    AssetId Resolve(StringView argument) noexcept {
        captured.out.Clear();
        captured.error.Clear();
        code = Result<int32>::Success(0);
        CommandletOutput output = captured.Output();
        AssetId id;
        return ResolveAssetArgument(output, allocator, CommandName, session, argument, id, code)
                   ? id
                   : AssetId{};
    }

    bool Refuses(StringView argument, StringView line) noexcept {
        return Resolve(argument).IsNull() && code && code.Value() == 1 && captured.out.IsEmpty() &&
               StringView(captured.error.View()) == line;
    }

    SystemAllocator allocator;
    CommandScene project;
    AssetCommandContext context;
    Captured captured;
    EditSession session;
    Result<int32> code = Result<int32>::Success(0);
    bool ready = false;
};

} // namespace

TEST(AssetArgument_ResolvesPathsAndIds) {
    ArgumentScene scene("asset-argument");
    REQUIRE(scene.ready);
    CHECK(scene.Resolve(LevelPath) == LevelId);
    CHECK(scene.captured.error.IsEmpty());
    for (const AssetId id : {LevelId, UnknownId}) {
        // 색인에 없는 id도 풀린다. 여는 쪽이 NotFound를 낸다.
        auto text = TryFormat(scene.allocator, "{}", id);
        REQUIRE(text);
        CHECK(scene.Resolve(text.Value().View()) == id);
        CHECK(scene.captured.error.IsEmpty());
    }
}

TEST(AssetArgument_RefusesBadNames) {
    ArgumentScene scene("asset-argument-bad");
    REQUIRE(scene.ready);
    CHECK(scene.Refuses("/Game/Maps/None",
                        "asset-argument-test: NotFound: /Game/Maps/None: no package\n"));
    CHECK(scene.Refuses("/Game//Fade", "asset-argument-test: InvalidPath: /Game//Fade: not a "
                                       "path\n"));
    CHECK(scene.Refuses("Fade", "asset-argument-test: InvalidPath: Fade: not a path or AssetId\n"));
    CHECK(scene.Refuses("0", "asset-argument-test: InvalidPath: 0: not a path or AssetId\n"));
    CHECK(scene.Refuses(
        "00000000-0000-0000-0000-000000000000",
        "asset-argument-test: InvalidPath: 00000000-0000-0000-0000-000000000000: not a path or "
        "AssetId\n"));
}

} // namespace rocks::asset_argument_tests_file
