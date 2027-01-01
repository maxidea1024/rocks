#include <EditorFramework/Import/ImportReport.h>

#include <Core/Memory/Allocator.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <Localization/TextContext.h>
#include <TestSupport/Test.h>

// 다시 가져올 임포터가 없는 까닭의 글이다(Docs/Design/BuildTargets 3.15절 BD69): 플러그인의 상태
// 넷과 플러그인을 모를 때.
namespace import_report_tests_file {

using namespace rocks;
using editor::MissingImporter;
using editor::MissingImporterReasonText;

namespace {

bool ReasonIs(const MissingImporter& missing, StringView expected) noexcept {
    auto resolved = ResolveText(MissingImporterReasonText(missing), TextContextSnapshot::Source());
    return resolved && resolved.Value().value.View() == expected;
}

} // namespace

TEST(ImportReport_MissingImporterReasons) {
    SystemAllocator allocator;
    MissingImporter missing(allocator);
    missing.isMissing = true;
    REQUIRE(missing.importer.TryAssign("SkeletalMeshes"));
    CHECK(ReasonIs(missing, "its importer (SkeletalMeshes) is not available"));

    REQUIRE(missing.plugin.TryAssign("Unreal Exchange"));
    missing.state = PluginTypeState::Disabled;
    CHECK(ReasonIs(missing, "it needs the Unreal Exchange plugin, which this project turns off"));
    missing.state = PluginTypeState::NotInBuild;
    CHECK(ReasonIs(missing,
                   "it needs the Unreal Exchange plugin, which is not part of this editor build"));
    missing.state = PluginTypeState::Retired;
    CHECK(ReasonIs(missing,
                   "the Unreal Exchange plugin no longer has its importer (SkeletalMeshes)"));
    missing.state = PluginTypeState::Available;
    CHECK(ReasonIs(missing, "the Unreal Exchange plugin it needs did not start"));

    MissingImporter copy(allocator);
    REQUIRE(copy.TryAssign(missing));
    CHECK(copy.isMissing && copy.importer.View() == "SkeletalMeshes" &&
          copy.plugin.View() == "Unreal Exchange" && copy.state == PluginTypeState::Available);
    copy.Clear();
    CHECK(!copy.isMissing && copy.importer.IsEmpty() && copy.plugin.IsEmpty());
}

} // namespace import_report_tests_file
