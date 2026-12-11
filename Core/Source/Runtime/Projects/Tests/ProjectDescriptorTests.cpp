#include "ProjectTestTree.h"

#include <Core/Text/StringBuilder.h>
#include <Projects/ProjectDescriptor.h>
#include <TestSupport/Test.h>

// 프로젝트 기술자 읽기 시험이다(Docs/Design/RocksStrata 30.4절 5, ST7b2b): 모든 키의 양성과 생략
// 기본값, 실패 계약(없는 파일 NotFound, 확장자·이름, JSON·키·값 위반 CorruptData, 크기 한도
// CapacityExceeded)과 실패 뒤 빈 내용·경로가 든 이유 문장(C# DescriptorReader와 같은 문장).
using namespace rocks;
using namespace rocks::projects_test;

namespace project_descriptor_tests_file {

namespace {

// tree 아래 relative 기술자를 text로 쓰고 읽는다.
Result<void> WriteAndRead(const ProjectTestTree& tree, StringView relative, StringView text,
                          ProjectDescriptor& descriptor) noexcept {
    if (!tree.Write(relative, text)) {
        return Result<void>::Failure(ErrorCode::IoError);
    }

    char path[256];
    FixedStringBuilder pathText{Span<char>(path)};
    if (!pathText.TryAppendFormat("{}/{}", tree.Root(), relative)) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    return descriptor.TryRead(pathText.View());
}

// 최소 올바른 기술자다.
constexpr StringView MinimalProject = "{\"fileVersion\": 1, \"engineVersion\": \"0.1\"}";

} // namespace

TEST(ProjectDescriptor_ReadsEveryKey) {
    ProjectTestTree tree;
    REQUIRE(tree.ready);
    ProjectDescriptor descriptor;
    REQUIRE(WriteAndRead(
        tree, "Scene.rocksproject",
        "{\"fileVersion\": 1, \"engineVersion\": \"12.65535\", \"engineAssociation\": \"D:/Sdk\", "
        "\"description\": \"\xEC\x98\x88\xEC\xA0\x9C\", \"modules\": ["
        "{\"name\": \"Scene\", \"type\": \"Runtime\"}, "
        "{\"name\": \"SceneEditor\", \"type\": \"Editor\", \"loadingPhase\": \"PostDefault\", "
        "\"platforms\": [\"MacOS\", \"Windows\"], \"requiresEditorData\": true}], "
        "\"plugins\": [{\"name\": \"Water\", \"enabled\": true, \"targets\": [\"Editor\"], "
        "\"platforms\": [\"Windows\"], \"configurations\": [\"Development\", \"Release\"]}, "
        "{\"name\": \"Debug\", \"enabled\": false}], "
        "\"targetPlatforms\": [\"Windows\", \"MacOS\"]}",
        descriptor));
    CHECK(descriptor.ErrorText().IsEmpty());
    CHECK(descriptor.Name() == StringView("Scene"));
    CHECK(descriptor.FilePath().EndsWith("/Scene.rocksproject", StringComparison::CaseSensitive));
    CHECK(descriptor.EngineMajorVersion() == 12 && descriptor.EngineMinorVersion() == 65535);
    CHECK(descriptor.EngineAssociation() == StringView("D:/Sdk"));
    CHECK(descriptor.Description() == StringView("\xEC\x98\x88\xEC\xA0\x9C"));

    REQUIRE(descriptor.ModuleCount() == 2);
    const ModuleDescriptor& game = descriptor.Module(0);
    CHECK(game.name == StringView("Scene") && game.type == DescriptorModuleType::Runtime);
    CHECK(game.loadingPhase == DescriptorLoadingPhase::Default && !game.platforms.listed &&
          !game.requiresEditorData);
    const ModuleDescriptor& editor = descriptor.Module(1);
    CHECK(editor.name == StringView("SceneEditor") && editor.type == DescriptorModuleType::Editor);
    CHECK(editor.loadingPhase == DescriptorLoadingPhase::PostDefault && editor.requiresEditorData);
    CHECK(editor.platforms.listed && editor.platforms.Contains(DescriptorPlatform::MacOS) &&
          editor.platforms.Contains(DescriptorPlatform::Windows) &&
          !editor.platforms.Contains(DescriptorPlatform::Android));

    REQUIRE(descriptor.PluginCount() == 2);
    const PluginReference& water = descriptor.Plugin(0);
    CHECK(water.name == StringView("Water") && water.enabled && water.HasConditions());
    CHECK(water.targets.Contains(DescriptorTargetType::Editor) &&
          !water.targets.Contains(DescriptorTargetType::Game));
    CHECK(water.configurations.Contains(DescriptorConfiguration::Release) &&
          !water.configurations.Contains(DescriptorConfiguration::Debug));
    CHECK(water.Matches({.targetType = DescriptorTargetType::Editor,
                         .platform = DescriptorPlatform::Windows,
                         .configuration = DescriptorConfiguration::Development}));
    CHECK(!water.Matches({.targetType = DescriptorTargetType::Editor,
                          .platform = DescriptorPlatform::MacOS,
                          .configuration = DescriptorConfiguration::Development}));
    CHECK(descriptor.Plugin(1).name == StringView("Debug") && !descriptor.Plugin(1).enabled &&
          !descriptor.Plugin(1).HasConditions());
    CHECK(descriptor.TargetPlatforms().listed &&
          !descriptor.TargetPlatforms().Contains(DescriptorPlatform::IOS));
}

TEST(ProjectDescriptor_DefaultsWhenOptionalKeysAreMissing) {
    ProjectTestTree tree;
    REQUIRE(tree.ready);
    ProjectDescriptor descriptor;
    REQUIRE(WriteAndRead(tree, "Full.rocksproject",
                         "{\"fileVersion\": 1, \"engineVersion\": \"0.1\", \"modules\": ["
                         "{\"name\": \"Full\", \"type\": \"Runtime\"}]}",
                         descriptor));
    CHECK(descriptor.ModuleCount() == 1);
    // 다시 읽으면 내용을 바꾼다. 생략한 키는 C#과 같은 기본값이다.
    REQUIRE(WriteAndRead(tree, "Empty.rocksproject", MinimalProject, descriptor));
    CHECK(descriptor.Name() == StringView("Empty"));
    CHECK(descriptor.ModuleCount() == 0 && descriptor.PluginCount() == 0);
    CHECK(descriptor.EngineMajorVersion() == 0 && descriptor.EngineMinorVersion() == 1);
    CHECK(descriptor.EngineAssociation().IsEmpty() && descriptor.Description().IsEmpty());
    CHECK(!descriptor.TargetPlatforms().listed &&
          descriptor.TargetPlatforms().Contains(DescriptorPlatform::Android));
    REQUIRE(WriteAndRead(tree, "None.rocksproject",
                         "{\"fileVersion\": 1, \"engineVersion\": \"0.0\", \"modules\": [], "
                         "\"plugins\": []}",
                         descriptor));
    CHECK(descriptor.ModuleCount() == 0 && descriptor.PluginCount() == 0);
}

TEST(ProjectDescriptor_RejectsMissingFilesAndBadNames) {
    ProjectTestTree tree;
    REQUIRE(tree.ready);
    ProjectDescriptor descriptor;
    REQUIRE(WriteAndRead(tree, "Good.rocksproject", MinimalProject, descriptor));

    char missing[256];
    FixedStringBuilder missingText{Span<char>(missing)};
    REQUIRE(missingText.TryAppendFormat("{}/Absent.rocksproject", tree.Root()));
    CHECK(descriptor.TryRead(missingText.View()).Error() == ErrorCode::NotFound);
    CHECK(descriptor.Name().IsEmpty());
    CHECK(descriptor.ErrorText().Contains("descriptor file does not exist",
                                          StringComparison::CaseSensitive));

    struct Case {
        const char* file;
        const char* reason;
    };
    const Case cases[] = {
        {"Good.json", "descriptor file must end with '.rocksproject'"},
        {"Good.Rocksproject", "descriptor file must end with '.rocksproject'"},
        {"1Good.rocksproject", "descriptor name '1Good' must be an identifier"},
        {"Bad-Name.rocksproject", "descriptor name 'Bad-Name' must be an identifier"},
    };
    for (const Case& test : cases) {
        const Result<void> read = WriteAndRead(tree, test.file, MinimalProject, descriptor);
        CHECK(!read && read.Error() == ErrorCode::CorruptData);
        CHECK(descriptor.ErrorText().Contains(test.reason, StringComparison::CaseSensitive));
    }
}

TEST(ProjectDescriptor_RejectsMalformedContent) {
    ProjectTestTree tree;
    REQUIRE(tree.ready);
    ProjectDescriptor descriptor;

    struct Case {
        const char* text;
        const char* reason;
    };
    // 머리 두 키 뒤에 붙일 내용과 기대 문장이다(text가 '{'로 시작하면 전체 기술자).
    const Case cases[] = {
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.1\", }", "invalid JSON at 1:"},
        {"// comment\n{}", "invalid JSON at 1:1"},
        {"{\"fileVersion\": 1, \"fileVersion\": 1, \"engineVersion\": \"0.1\"}", "invalid JSON"},
        {"[]", "descriptor root must be a JSON object."},
        {"{\"engineVersion\": \"0.1\"}", "'fileVersion' is required."},
        {"{\"fileVersion\": 2, \"engineVersion\": \"0.1\"}",
         "fileVersion 2 is not supported (supported: 1)."},
        {"{\"fileVersion\": 1.0, \"engineVersion\": \"0.1\"}", "'fileVersion' must be an integer."},
        {"{\"fileVersion\": \"1\", \"engineVersion\": \"0.1\"}",
         "'fileVersion' must be an integer."},
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.1\", \"foo\": 1}",
         "unknown project field 'foo'."},
        {"{\"fileVersion\": 1}", "'engineVersion' is required and must be a non-empty string."},
        {"{\"fileVersion\": 1, \"engineVersion\": \" \"}",
         "'engineVersion' is required and must be a non-empty string."},
        {"{\"fileVersion\": 1, \"engineVersion\": 1}", "engineVersion must be a JSON string."},
        {"{\"fileVersion\": 1, \"engineVersion\": \"01.1\"}",
         "engineVersion '01.1' must be '<major>.<minor>' in decimal without leading zeros, each "
         "0-65535 (e.g. '0.1')."},
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.65536\"}", "engineVersion '0.65536' must be"},
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.1.2\"}", "engineVersion '0.1.2' must be"},
        {"{\"fileVersion\": 1, \"engineVersion\": \"1\"}", "engineVersion '1' must be"},
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.x\"}", "engineVersion '0.x' must be"},
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.1\", \"engineAssociation\": \"\\t \"}",
         "engineAssociation must be an SDK path or a registered SDK id"},
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.1\", \"description\": 3}",
         "description must be a JSON string."},
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.1\", \"targetPlatforms\": [\"Linux\"]}",
         "unknown value 'Linux' in targetPlatforms (expected: Windows, MacOS, Android, IOS)."},
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.1\", \"targetPlatforms\": []}",
         "targetPlatforms must not be empty (leave the field out to allow every value)."},
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.1\", \"targetPlatforms\": \"Windows\"}",
         "targetPlatforms must be a JSON array."},
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.1\", \"modules\": {}}",
         "modules must be a JSON array."},
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.1\", \"modules\": [\"Scene\"]}",
         "modules[] must be a JSON object."},
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.1\", \"modules\": [{\"name\": \"1Scene\", "
         "\"type\": \"Runtime\"}]}",
         "'1Scene' is not a valid name (letters, digits, '_', max 64)."},
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.1\", \"modules\": [{\"name\": "
         "\"A1234567890123456789012345678901234567890123456789012345678901234\", \"type\": "
         "\"Runtime\"}]}",
         "is not a valid name"},
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.1\", \"modules\": [{\"name\": \"Scene\"}]}",
         "'type' is required and must be a non-empty string."},
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.1\", \"modules\": [{\"name\": \"Scene\", "
         "\"type\": \"runtime\"}]}",
         "'type' value 'runtime' is not one of: Runtime, Developer, Editor, ServerOnly, "
         "ClientOnly."},
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.1\", \"modules\": [{\"name\": \"Scene\", "
         "\"type\": \"Runtime\", \"loadingPhase\": \"Late\"}]}",
         "'loadingPhase' value 'Late' is not one of: EarliestPossible, PostConfigInit, "
         "PreDefault, Default, PostDefault, PostEngineInit, None."},
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.1\", \"modules\": [{\"name\": \"Scene\", "
         "\"type\": \"Runtime\"}, {\"name\": \"scene\", \"type\": \"Runtime\"}]}",
         "duplicate module 'scene'."},
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.1\", \"modules\": [{\"name\": \"Scene\", "
         "\"type\": \"Runtime\", \"kind\": 1}]}",
         "unknown module field 'kind'."},
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.1\", \"modules\": [{\"name\": \"Scene\", "
         "\"type\": \"Runtime\", \"platforms\": []}]}",
         "modules 'Scene' platforms must not be empty"},
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.1\", \"modules\": [{\"name\": \"Scene\", "
         "\"type\": \"Runtime\", \"requiresEditorData\": \"yes\"}]}",
         "'requiresEditorData' must be true or false."},
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [{\"name\": \"Water\"}]}",
         "plugin reference 'Water' requires 'enabled'."},
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [{\"name\": \"Water\", "
         "\"enabled\": true}, {\"name\": \"water\", \"enabled\": false}]}",
         "duplicate plugin reference 'water'."},
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [{\"name\": \"Water\", "
         "\"enabled\": false, \"targets\": [\"Game\"]}]}",
         "plugin reference 'Water' has conditions but \"enabled\": false; conditions apply only "
         "to enabled references."},
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [{\"name\": \"Water\", "
         "\"enabled\": true, \"targets\": []}]}",
         "plugin reference 'Water' 'targets' must not be empty"},
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [{\"name\": \"Water\", "
         "\"enabled\": true, \"platforms\": [\"Windows\", \"Windows\"]}]}",
         "plugin reference 'Water' 'platforms' lists 'Windows' twice."},
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [{\"name\": \"Water\", "
         "\"enabled\": true, \"configurations\": [\"Shipping\"]}]}",
         "unknown value 'Shipping' in plugin reference 'Water' 'configurations' (expected: "
         "Debug, Development, Release)."},
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [{\"name\": \"Water\", "
         "\"enabled\": true, \"targets\": [\"game\"]}]}",
         "unknown value 'game' in plugin reference 'Water' 'targets'"},
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [{\"name\": \"Water\", "
         "\"enabled\": \"true\"}]}",
         "'enabled' must be true or false."},
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [{\"name\": \"Water\", "
         "\"enabled\": true, \"when\": 1}]}",
         "unknown plugin reference field 'when'."},
        {"{\"fileVersion\": 1, \"engineVersion\": \"0.1\", \"targetPlatforms\": [\"Windows\"], "
         "\"plugins\": [{\"name\": \"Steam\", \"enabled\": true, \"platforms\": [\"Android\"]}]}",
         "project plugin reference 'Steam' lists a platform outside targetPlatforms (Windows)."},
    };
    for (const Case& test : cases) {
        REQUIRE(WriteAndRead(tree, "Good.rocksproject", MinimalProject, descriptor));
        const Result<void> read = WriteAndRead(tree, "Bad.rocksproject", test.text, descriptor);
        CHECK(!read && read.Error() == ErrorCode::CorruptData);
        CHECK(descriptor.Name().IsEmpty() && descriptor.ModuleCount() == 0 &&
              descriptor.PluginCount() == 0);
        CHECK(descriptor.ErrorText().Contains(test.reason, StringComparison::CaseSensitive));
        CHECK(descriptor.ErrorText().Contains("Bad.rocksproject: ",
                                              StringComparison::CaseSensitive));
    }
}

TEST(ProjectDescriptor_RejectsOversizedFiles) {
    ProjectTestTree tree;
    REQUIRE(tree.ready);
    // 한도보다 1 byte 큰 파일이다(공백으로 채운 객체).
    constexpr usize Bytes = 1024 * 1024 + 1;
    static char text[Bytes];
    for (usize index = 0; index < Bytes; ++index) {
        text[index] = ' ';
    }

    text[0] = '{';
    text[Bytes - 1] = '}';
    ProjectDescriptor descriptor;
    const Result<void> read =
        WriteAndRead(tree, "Large.rocksproject", StringView(text, Bytes), descriptor);
    CHECK(!read && read.Error() == ErrorCode::CapacityExceeded);
    CHECK(descriptor.ErrorText().Contains("descriptor file is larger than 1 MiB.",
                                          StringComparison::CaseSensitive));
}

} // namespace project_descriptor_tests_file
