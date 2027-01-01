#include "PlacedLevelTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <EditorBackend/AssetEditing/AssetOperationHistory.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <TestSupport/Test.h>

// 에디터 에셋 세션 시험이다(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39절 PA1f3c3): 제품
// hook을 건 세션에서 prefab을 놓은 레벨과 그 prefab을 한 묶음으로 Advanced Copy하면 레벨 사본의
// 배치가 prefab 사본을 따르고, undo·redo가 두 사본을 함께 지우고 되살린다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace editor_asset_session_group_tests_file {

using namespace rocks::editor_session_test;
using namespace rocks::placed_level_test;
using editor::AssetDeleteMode;
using editor::AssetOperationKind;
using editor::AssetOperationReport;

namespace {

template <class T>
ErrorCode GroupErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

constexpr StringView GroupPrefabCopyPath = "/Game/Kit/Props/Lamp";
constexpr StringView GroupLevelCopyPath = "/Game/Kit/Maps/Placed";
constexpr StringView AloneLevelCopyPath = "/Game/Alone/Placed";
constexpr uint64 CopyCheckSalt = 3;
constexpr uint64 RedoCheckSalt = 4;

} // namespace

// 레벨·prefab 묶음 Advanced Copy(16.39절 PA1f3c3): prefab P를 놓은 레벨 L과 P를 한 묶음으로
// 복사하면 (L 먼저) 기록 하나(Duplicate 둘)이고 열린 패키지 수가 그대로이며, L' Hard 의존이 P'
// 하나다(원본 L은 P). L'를 열면 배치가 P'(지금 revision)를 펼친다. undo는 두 사본을 지우고(L'가
// 가리키는 P'를 먼저 지운다 — peers) redo는 같은 id로 되살려 의존·열기 결과가 같다. L만 복사하면
// 사본은 P를 가리킨다.
TEST(EditorAssetSession_AdvancedCopyLevelPrefab) {
    AssetEnv env;
    REQUIRE(env.Ready());
    GroupScene scene(env);
    REQUIRE(scene.Start(env));
    EditorAssetSession& session = scene.base.session;
    const editor::AssetOperationHistory& history = session.History();
    AssetOperationReport report(env.allocator);
    const AssetId prefab = FixedId(GroupPrefabId);
    const AssetId level = FixedId(GroupLevelId);
    REQUIRE(scene.HardTargetIs(env, level, prefab));

    const usize before = history.UndoCount();
    const usize openBefore = session.Packages().Count();
    const editor::AssetCopyRequest items[] = {{GroupLevelPath, GroupLevelCopyPath},
                                              {GroupPrefabPath, GroupPrefabCopyPath}};
    REQUIRE(session.AdvancedCopy(items, report));
    REQUIRE(report.copied.Size() == 2);
    CHECK(report.recorded && session.Packages().Count() == openBefore);
    const AssetId levelCopy = report.copied[0].id;
    const AssetId prefabCopy = report.copied[1].id;
    CHECK(levelCopy != level && prefabCopy != prefab);
    const AssetIndexEntry* levelEntry = scene.base.Entry(GroupLevelCopyPath);
    const AssetIndexEntry* prefabEntry = scene.base.Entry(GroupPrefabCopyPath);
    REQUIRE(levelEntry != nullptr && prefabEntry != nullptr);
    CHECK(levelEntry->id == levelCopy && prefabEntry->id == prefabCopy);
    REQUIRE(history.UndoCount() == before + 1 && history.PeekUndo()->steps.Size() == 2);
    CHECK(history.PeekUndo()->steps[0].kind == AssetOperationKind::Duplicate &&
          history.PeekUndo()->steps[1].kind == AssetOperationKind::Duplicate);
    // 단계는 요청 차례(L' 다음 P')라 undo가 L'가 가리키는 P'를 먼저 지운다(peers 길).
    CHECK(history.PeekUndo()->steps[0].id == levelCopy &&
          history.PeekUndo()->steps[1].id == prefabCopy);

    CHECK(scene.HardTargetIs(env, levelCopy, prefabCopy));
    CHECK(scene.HardTargetIs(env, level, prefab));
    CHECK(scene.CopyPlacesPrefab(env, levelCopy, prefabCopy, prefab, CopyCheckSalt));
    CHECK(session.Packages().Count() == openBefore);

    // 대조: P'만 Normal로 지우면 L'가 참조해 거부된다(undo는 peers라 지운다).
    CHECK(GroupErrorOf(session.Delete(GroupPrefabCopyPath, AssetDeleteMode::Normal, report)) ==
              ErrorCode::InvalidArgument &&
          report.diagnostic.code == AssetDiagnosticCode::ReferencedBy);
    CHECK(report.referencerPaths.Size() == 1 &&
          report.referencerPaths[0].View() == GroupLevelCopyPath);
    CHECK(scene.base.Entry(GroupPrefabCopyPath) != nullptr && history.UndoCount() == before + 1);

    // undo: 두 사본이 없고 원본은 그대로다.
    REQUIRE(session.Undo(report));
    CHECK(scene.base.Entry(GroupLevelCopyPath) == nullptr &&
          scene.base.Entry(GroupPrefabCopyPath) == nullptr);
    CHECK(scene.base.Entry(GroupLevelPath) != nullptr &&
          scene.base.Entry(GroupPrefabPath) != nullptr);
    CHECK(scene.HardTargetIs(env, level, prefab));

    // redo: 같은 id로 되살아나 의존과 열기 결과가 같다.
    REQUIRE(session.Redo(report));
    levelEntry = scene.base.Entry(GroupLevelCopyPath);
    prefabEntry = scene.base.Entry(GroupPrefabCopyPath);
    REQUIRE(levelEntry != nullptr && prefabEntry != nullptr);
    CHECK(levelEntry->id == levelCopy && prefabEntry->id == prefabCopy);
    CHECK(scene.HardTargetIs(env, levelCopy, prefabCopy));
    CHECK(scene.CopyPlacesPrefab(env, levelCopy, prefabCopy, prefab, RedoCheckSalt));
    CHECK(session.Packages().Count() == openBefore);

    // 레벨만 복사한 사본은 원본 P를 가리킨다.
    const editor::AssetCopyRequest alone[] = {{GroupLevelPath, AloneLevelCopyPath}};
    REQUIRE(session.AdvancedCopy(alone, report));
    REQUIRE(report.copied.Size() == 1);
    CHECK(scene.HardTargetIs(env, report.copied[0].id, prefab));
}

} // namespace editor_asset_session_group_tests_file

#endif
