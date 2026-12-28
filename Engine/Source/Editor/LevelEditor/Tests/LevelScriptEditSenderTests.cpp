#include "../Private/LevelScript/LevelScriptEditSender.h"
#include "LevelScriptTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/EditorBackend.module.generated.h>
#include <EditorBackend/SourceCode/SourceCodeAccessSettings.generated.h>
#include <EditorBackend/SourceCode/SourceCodeAccessSettings.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <TestSupport/Test.h>

// 계산한 레벨 스크립트 편집을 원천 편집기로 보내는 시험이다(Docs/Design/LevelScript 11.10절 LS4d3):
// VS Code는 주소만 열고 파일을 그대로 둠, 다른 편집기는 파일을 바꾸고 엶, 넣을 것이 없으면 쓰지
// 않음, 쓰지 못하면 열지 않음, 줄과 열.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace level_script_edit_sender_tests_file {

using editor::FindLevelScriptPosition;
using editor::LevelScriptPosition;
using editor::SendLevelScriptEdit;
using level_script_test::RecordingLauncher;
using sparks::tools::LevelScriptEdit;
using sparks::tools::LevelScriptEditRequest;
using sparks::tools::LevelScriptInsertion;

namespace {

constexpr ContextId SenderConfigContext{0x4c534553ull, 1};
constexpr StringView OldSource = "class Stage : LevelScript {\n}\n";
constexpr StringView NewSource = "class Stage : LevelScript {\n    @edit var Gate: Actor?;\n}\n";
constexpr usize ReadBytes = 256;

// 시험 폴더의 파일 하나와, 설정한 편집기로 여는 서비스다. 폴더는 끝나면 지운다.
struct SenderBench {
    explicit SenderBench(Allocator& memory) noexcept
        : allocator(memory), types(memory), registration(types, memory), names(memory),
          objects(memory, types, SenderConfigContext, OptionsOf(names)), launcher(memory),
          folder(memory), path(memory), edit(memory) {
        REQUIRE(names.Initialize());
        REQUIRE(generated::EditorBackend::RegisterModuleTypes(registration));
        auto made = UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects,
                                                              config::ConfigContextOptions{});
        REQUIRE(made);
        settings = Move(made.Value());
        REQUIRE(settings->Initialize());
        REQUIRE(settings->RegisterSettings<editor::SourceCodeAccessSettings>());
        REQUIRE(settings->Sync());
        auto opened = UniquePtr<editor::SourceCodeAccess>::TryMake(allocator, allocator, launcher,
                                                                   settings.Get(), notifications);
        REQUIRE(opened);
        access = Move(opened.Value());

        folder.AppendFormat("rocks-level-script-sender-{}", platform::CurrentProcessId());
        REQUIRE(platform::MakeDirectoryTree(platform::PhysicalFileSystem(), folder.View().Data(),
                                            folder.ByteCount()));
        path.AppendFormat("{}/Stage.spark", folder.View());
        WriteFile(OldSource);
        request.className = "Stage";
        request.reference = {.name = "Gate", .type = "Actor", .module = {}};
        REQUIRE(edit.text.TryAssign(NewSource));
        LevelScriptInsertion insertion(allocator);
        REQUIRE(insertion.text.TryAssign("    @edit var Gate: Actor?;\n"));
        REQUIRE(edit.insertions.TryPushBack(Move(insertion)));
        edit.cursor =
            static_cast<uint32>(NewSource.Find("?;", StringComparison::CaseSensitive) + 2);
    }

    ~SenderBench() noexcept {
        CHECK(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), folder.View().Data(),
                                            folder.ByteCount()));
        access.Reset();
        settings.Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(registration.Unregister());
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    static RegistryOptions OptionsOf(NamePool& pool) noexcept {
        RegistryOptions options;
        options.names = &pool;
        return options;
    }

    void UseSystemDefault() noexcept {
        REQUIRE(settings->AddLayerText(config::ConfigLayer::Session, "sender-test", "Editor",
                                       "<sender-test>",
                                       "{\"SourceCodeAccess\": {\"editor\": \"SystemDefault\"}}"));
        REQUIRE(settings->Sync());
    }

    void WriteFile(StringView text) noexcept {
        platform::File file;
        REQUIRE(file.Open(platform::PhysicalFileSystem(), path.View().Data(), path.ByteCount(),
                          platform::FileOpenMode::CreateAlways));
        REQUIRE(file.WriteAll(text.Data(), text.ByteCount()).status);
        REQUIRE(file.Close());
    }

    bool FileIs(StringView text) noexcept {
        platform::File file;
        char bytes[ReadBytes];
        uint64 size = 0;
        const bool read = file.Open(platform::PhysicalFileSystem(), path.View().Data(),
                                    path.ByteCount(), platform::FileOpenMode::ReadExisting) &&
                          file.Size(size) && size <= sizeof(bytes) &&
                          file.ReadExact(bytes, static_cast<usize>(size)).status;
        (void)file.Close();
        return read && StringView(bytes, static_cast<usize>(size)) == text;
    }

    // folder는 프로젝트 폴더다. URI는 절대 경로만 받으므로 VS Code 시험은 절대 경로를 넘긴다.
    Result<bool> Send(StringView file) noexcept {
        return SendLevelScriptEdit(*access, platform::PhysicalFileSystem(),
                                   {.path = file, .folder = {}}, request, edit);
    }

    Allocator& allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    ObjectRegistry objects;
    UniquePtr<config::ConfigContext> settings;
    RecordingLauncher launcher;
    editor::EditorNotifications notifications;
    UniquePtr<editor::SourceCodeAccess> access;
    StringBuilder<ReadBytes> folder;
    StringBuilder<ReadBytes> path;
    LevelScriptEditRequest request;
    LevelScriptEdit edit;
};

} // namespace

TEST(LevelScriptEditSender_AsksVisualStudioCode) {
    SystemAllocator allocator;
    SenderBench bench(allocator);
    auto sent = bench.Send("C:/Game/Stage.spark");
    REQUIRE(sent && sent.Value());
    CHECK(bench.launcher.launches == 1);
    CHECK(bench.launcher.location.View().StartsWith(
        "vscode://rocks.sparks/levelScript/addReference?"));
    CHECK(bench.FileIs(OldSource));

    // 주소를 지을 수 없으면 띄우지 않는다.
    CHECK(bench.Send("Stage.spark").Error() == ErrorCode::InvalidArgument);
    CHECK(bench.launcher.launches == 1);

    // 띄우지 못하면 보낸 것이 없다.
    bench.launcher.fails = true;
    sent = bench.Send("C:/Game/Stage.spark");
    CHECK(sent && !sent.Value());
    CHECK(bench.FileIs(OldSource));
}

TEST(LevelScriptEditSender_WritesTheFileForOtherEditors) {
    SystemAllocator allocator;
    SenderBench bench(allocator);
    bench.UseSystemDefault();
    auto sent = bench.Send(bench.path.View());
    REQUIRE(sent && sent.Value());
    CHECK(bench.launcher.launches == 0);
    CHECK(bench.launcher.defaultOpens == 1);
    CHECK(bench.launcher.location.View() == bench.path.View());
    CHECK(bench.FileIs(NewSource));

    // 이미 있는 필드면 넣을 것이 없다. 쓰지 않고 열기만 한다.
    bench.WriteFile(OldSource);
    bench.edit.insertions.Clear();
    sent = bench.Send(bench.path.View());
    REQUIRE(sent && sent.Value());
    CHECK(bench.launcher.defaultOpens == 2);
    CHECK(bench.FileIs(OldSource));

    // 쓴 뒤에 열지 못한 것은 보낸 것이다.
    REQUIRE(bench.edit.insertions.TryPushBack(LevelScriptInsertion(allocator)));
    bench.launcher.fails = true;
    sent = bench.Send(bench.path.View());
    CHECK(sent && sent.Value());
    CHECK(bench.FileIs(NewSource));
}

TEST(LevelScriptEditSender_FindsThePosition) {
    constexpr StringView Text = "a\r\n\xEA\xB0\x80"
                                "b\n";
    const auto at = [&](uint32 offset, uint32 line, uint32 column) noexcept {
        const LevelScriptPosition found = FindLevelScriptPosition(Text, offset);
        return found.line == line && found.column == column;
    };
    CHECK(at(0, 1, 1));
    CHECK(at(1, 1, 2));
    CHECK(at(3, 2, 1));
    CHECK(at(6, 2, 2));
    CHECK(at(7, 2, 3));
    CHECK(at(static_cast<uint32>(Text.ByteCount()), 3, 1));
}

} // namespace level_script_edit_sender_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
