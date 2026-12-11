#include "ProjectTestTree.h"

#include <Core/Text/StringBuilder.h>
#include <Projects/ProjectDescriptor.h>
#include <TestSupport/Test.h>

// 프로젝트 기술자 읽기 시험이다(Docs/Design/RocksStrata 30.4절 5, ST7b1 범위): modules 이름 목록과
// 없는 modules(0개), 실패 계약(없는 파일 NotFound, JSON 아님·모양 위반 CorruptData, 크기 한도
// CapacityExceeded)과 실패 뒤 빈 내용·이유 문구.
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

} // namespace

TEST(ProjectDescriptor_ReadsModuleNamesInOrder) {
    ProjectTestTree tree;
    REQUIRE(tree.ready);
    ProjectDescriptor descriptor;
    REQUIRE(WriteAndRead(tree, "Scene.rocksproject",
                         "{\"fileVersion\": 1, \"engineVersion\": \"0.1\", \"modules\": ["
                         "{\"name\": \"Scene\", \"type\": \"Runtime\"}, "
                         "{\"name\": \"SceneLaunch\", \"type\": \"Runtime\", "
                         "\"loadingPhase\": \"Default\"}], \"targetPlatforms\": [\"Windows\"]}",
                         descriptor));
    REQUIRE(descriptor.ModuleCount() == 2);
    CHECK(descriptor.ModuleName(0) == StringView("Scene"));
    CHECK(descriptor.ModuleName(1) == StringView("SceneLaunch"));
    CHECK(descriptor.ErrorText().IsEmpty());

    // modules 키가 없으면 코드 모듈 없는 프로젝트다(C#과 같다). 다시 읽으면 내용을 바꾼다.
    REQUIRE(WriteAndRead(tree, "Empty.rocksproject", "{\"fileVersion\": 1}", descriptor));
    CHECK(descriptor.ModuleCount() == 0);
    REQUIRE(WriteAndRead(tree, "None.rocksproject", "{\"modules\": []}", descriptor));
    CHECK(descriptor.ModuleCount() == 0);
}

TEST(ProjectDescriptor_RejectsMissingAndMalformedFiles) {
    ProjectTestTree tree;
    REQUIRE(tree.ready);
    ProjectDescriptor descriptor;
    REQUIRE(WriteAndRead(tree, "Good.rocksproject", "{\"modules\": [{\"name\": \"Good\"}]}",
                         descriptor));

    char missing[256];
    FixedStringBuilder missingText{Span<char>(missing)};
    REQUIRE(missingText.TryAppendFormat("{}/Absent.rocksproject", tree.Root()));
    CHECK(descriptor.TryRead(missingText.View()).Error() == ErrorCode::NotFound);
    CHECK(descriptor.ModuleCount() == 0);
    CHECK(descriptor.ErrorText().Contains("does not exist", StringComparison::CaseSensitive));

    struct Case {
        const char* text;
        const char* reason;
    };
    const Case cases[] = {
        {"{\"modules\": [], }", "is not valid JSON"},
        {"// comment\n{}", "is not valid JSON"},
        {"[]", "root must be a JSON object"},
        {"{\"modules\": {}}", "modules must be an array"},
        {"{\"modules\": [\"Scene\"]}", "modules[0] must be an object whose name is a C identifier"},
        {"{\"modules\": [{\"name\": \"1Scene\"}]}", "modules[0] must be an object"},
        {"{\"modules\": [{\"type\": \"Runtime\"}]}", "modules[0] must be an object"},
        {"{\"modules\": [{\"name\": \"Scene\"}, {\"name\": \"scene\"}]}",
         "lists module scene twice"},
    };
    for (const Case& test : cases) {
        REQUIRE(WriteAndRead(tree, "Good.rocksproject", "{\"modules\": [{\"name\": \"Good\"}]}",
                             descriptor));
        const Result<void> read = WriteAndRead(tree, "Bad.rocksproject", test.text, descriptor);
        CHECK(!read && read.Error() == ErrorCode::CorruptData);
        CHECK(descriptor.ModuleCount() == 0);
        CHECK(descriptor.ErrorText().Contains(test.reason, StringComparison::CaseSensitive));
        CHECK(descriptor.ErrorText().Contains("Bad.rocksproject", StringComparison::CaseSensitive));
    }
}

TEST(ProjectDescriptor_RejectsOversizedFiles) {
    ProjectTestTree tree;
    REQUIRE(tree.ready);
    // 한도보다 1 byte 큰 파일이다(공백으로 채운 객체).
    constexpr usize Bytes = static_cast<usize>(ProjectDescriptor::MaxDescriptorBytes) + 1;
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
    CHECK(descriptor.ErrorText().Contains("is larger than", StringComparison::CaseSensitive));
}

} // namespace project_descriptor_tests_file
