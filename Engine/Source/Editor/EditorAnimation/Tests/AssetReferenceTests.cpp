#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/AssetReference.h"
#include "AnimationEditsTestSupport.h"

#include <Animation/AnimationClip.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <TestSupport/Test.h>

// 한 에셋에 다른 에셋을 적어도 저장할 수 있는지를 마운트로 보는 시험이다.
namespace asset_reference_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_edits_test_support;

namespace {

constexpr uint64 SharedClipId = ExtraId;
constexpr uint64 SharedOtherId = ExtraId + 1;
constexpr uint64 MissingId = ExtraId + 2;

} // namespace

// 프로젝트는 엔진의 에셋을 참조할 수 있고, 거꾸로는 안 된다.
TEST(EditorAnimation_AssetReferenceFollowsTheMounts) {
    AssetEditsScene scene("AssetReferenceProject", "AssetReferenceEngine");
    REQUIRE(scene.areClipsReady && scene.Create<AnimationClip>("/Engine/Shared", SharedClipId) &&
            scene.Create<AnimationClip>("/Engine/Other", SharedOtherId));
    const EditorPackageSet& packages = scene.Packages();
    const AssetId walk = FixedId(WalkId);
    const AssetId shared = FixedId(SharedClipId);
    CHECK(CanReferenceAsset(packages, walk, FixedId(RunId)));
    CHECK(CanReferenceAsset(packages, walk, shared));
    CHECK(CanReferenceAsset(packages, shared, FixedId(SharedOtherId)));
    CHECK(!CanReferenceAsset(packages, shared, walk));

    // 모르는 에셋이다.
    CHECK(!CanReferenceAsset(packages, walk, FixedId(MissingId)));
    CHECK(!CanReferenceAsset(packages, FixedId(MissingId), walk));
    CHECK(!CanReferenceAsset(packages, walk, {}));
}

// 닫힌 에셋은 색인으로 안다.
TEST(EditorAnimation_AssetReferenceToAClosedAsset) {
    AssetEditsScene scene("AssetReferenceClosed", "AssetReferenceClosedEngine");
    REQUIRE(scene.areClipsReady && scene.Create<AnimationClip>("/Engine/Shared", SharedClipId) &&
            scene.OpenDocument(RunId) && scene.editing->ClosePackage(FixedId(WalkId), true));
    const EditorPackageSet& packages = scene.Packages();
    REQUIRE(packages.Find(FixedId(WalkId)) == nullptr);
    CHECK(CanReferenceAsset(packages, FixedId(RunId), FixedId(WalkId)));
    CHECK(!CanReferenceAsset(packages, FixedId(SharedClipId), FixedId(WalkId)));
}

} // namespace asset_reference_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
