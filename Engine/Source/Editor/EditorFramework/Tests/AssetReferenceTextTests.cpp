#include <EditorFramework/Shell/AssetReferenceText.h>

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 에셋 참조 글 시험이다(Docs/Design/RocksStrata/33-AssetKinds.ko.md 33.11절 4 — UE
// FAssetData::GetExportTextName): `<도구 이름>'<경로>'`로 쓰고 같은 글을 되읽는다. 경로만 있는 글도
// 읽고(도구 이름이 빈다), 앞뒤 공백은 무시한다. 빈 입력·깨진 따옴표·빈 경로는 InvalidArgument다.
using namespace rocks;

namespace asset_reference_text_tests_file {

namespace {

ErrorCode ReferenceErrorOf(StringView text) noexcept {
    auto parsed = editor::ParseAssetReference(text);
    return parsed ? ErrorCode::None : parsed.Error();
}

} // namespace

TEST(AssetReferenceText_FormatsAndParses) {
    SystemAllocator allocator;
    String text(allocator);
    REQUIRE(editor::FormatAssetReference("Material", "/Engine/Materials/M_Default", text));
    CHECK(text.View() == "Material'/Engine/Materials/M_Default'");

    // 쓴 글을 되읽는다.
    auto parsed = editor::ParseAssetReference(text.View());
    REQUIRE(parsed);
    CHECK(parsed.Value().toolName == "Material");
    CHECK(parsed.Value().path == "/Engine/Materials/M_Default");

    // 쓰기는 뒤에 더한다(여러 줄을 잇는 쪽이 줄바꿈을 넣는다).
    REQUIRE(editor::FormatAssetReference("Texture2D", "/Game/T_A", text));
    CHECK(text.View() == "Material'/Engine/Materials/M_Default'Texture2D'/Game/T_A'");

    // 빈 도구 이름·경로는 쓰지 않는다.
    String empty(allocator);
    auto noTool = editor::FormatAssetReference("", "/Game/A", empty);
    REQUIRE(!noTool);
    CHECK(noTool.Error() == ErrorCode::InvalidArgument);
    auto noPath = editor::FormatAssetReference("Material", "", empty);
    REQUIRE(!noPath);
    CHECK(noPath.Error() == ErrorCode::InvalidArgument);
    CHECK(empty.IsEmpty());

    // 경로만 있는 글과 앞뒤 공백.
    auto pathOnly = editor::ParseAssetReference("  /Game/Levels/L_Main\r\n");
    REQUIRE(pathOnly);
    CHECK(pathOnly.Value().toolName.IsEmpty());
    CHECK(pathOnly.Value().path == "/Game/Levels/L_Main");
    auto spaced = editor::ParseAssetReference("\tLevelAsset'/Game/L_A' ");
    REQUIRE(spaced);
    CHECK(spaced.Value().toolName == "LevelAsset");
    CHECK(spaced.Value().path == "/Game/L_A");

    // 깨진 글.
    CHECK(ReferenceErrorOf("") == ErrorCode::InvalidArgument);
    CHECK(ReferenceErrorOf("   ") == ErrorCode::InvalidArgument);
    CHECK(ReferenceErrorOf("'/Game/A'") == ErrorCode::InvalidArgument);
    CHECK(ReferenceErrorOf("Material'/Game/A") == ErrorCode::InvalidArgument);
    CHECK(ReferenceErrorOf("Material''") == ErrorCode::InvalidArgument);
    CHECK(ReferenceErrorOf("Material'") == ErrorCode::InvalidArgument);
    CHECK(ReferenceErrorOf("Material'/Game/A'B'") == ErrorCode::InvalidArgument);
    CHECK(ReferenceErrorOf("Material'/Game/A'x") == ErrorCode::InvalidArgument);
}

} // namespace asset_reference_text_tests_file
