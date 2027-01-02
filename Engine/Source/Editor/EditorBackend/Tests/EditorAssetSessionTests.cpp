#include "EditorAssetSessionTestSupport.h"

#include <AssetDatabase/AssetAliasTable.h>
#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/AssetDuplicateGroup.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetTestFixtures/EditableAssets.generated.h>
#include <AssetTestFixtures/EditableAssets.h>
#include <Base/Compiler.h>
#include <EditorBackend/AssetEditing/AssetOperationHistory.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Core/FileRead.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>

// 에디터 에셋 세션 시험이다(Docs/Design/RocksStrata/22-AssetBrowser.ko.md 22.7절 ST8a2): 디스크
// 임시 프로젝트(시험 원본 패키지 Base·Derived·Hero·Villain·Leaf — Hero가 Base·Derived를, Villain이
// Hero를 참조)와 임시 엔진 폴더, 마운트별 가짜 변경 원천으로 연다. 열기(프로젝트·엔진 전용·감시
// 실패), 감시 이벤트 → Tick → revision, 쓰기 구간(겹침·다른 잠금 객체 Busy·열 때 Pump), 조작
// 넷(이름 바꾸기·이동·삭제·복제 — 성공·거부), 열린 패키지(dirty 삭제 Busy·버리기·닫는 쪽 거부·
// 이동 경로·새 패키지), 복제 이름 규칙(별칭·새 패키지·missing 자리 건너뜀), 실행별 휴지통(옛 폴더
// 정리·잠긴 폴더·잠금 파일 없는 폴더 보존·닫기 정리), 삭제 검사(닫기 전 거부 — 참조자·휴지통
// 자리·/Engine Force, 닫는 쪽 계약 위반, missing 둘), 휴지통 준비 실패(엔진은 경고·게임은 열기
// 실패), 닫은 뒤 다시 연 세션의 옛 쓰기 구간, 새 에셋 만들기(CreateAsset — init·복제 이름·되돌림).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace editor_asset_session_tests_file {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using namespace rocks::editor_session_test;
using asset_fixture::EditableAsset;
using editor::AssetDeleteMode;
using editor::AssetOperationReport;
using editor::AssetPackageCloser;
using editor::EditorAssetSession;
using editor::EditorAssetSessionConfig;
using platform::DirectoryChangeKind;
using platform::DirectoryEntryKind;

namespace {

constexpr uint64 RockId = 2960;
constexpr uint64 RockNineId = 2961;
constexpr uint64 RockPaddedId = 2962;
constexpr uint64 NumberId = 2963;
constexpr uint64 GemId = 2964;
constexpr uint64 FreshId = 2965;
constexpr uint64 RockZeroId = 2966;
constexpr uint64 RockNinetyNineId = 2967;
constexpr uint64 OreId = 2968;
constexpr uint64 OreOneId = 2969;
constexpr uint64 PebbleId = 2970;
constexpr uint64 PebbleOneId = 2971;
constexpr uint64 StoneId = 2972;
constexpr uint64 StoneOneId = 2973;
constexpr uint64 EngineProbeId = 2974;
// 폴더 지우기 시험의 저장하지 않은 새 패키지 id다.
constexpr uint64 PendingPackageId = 2975;
// 다른 폴더로 복사 시험의 원본 id다(36장 36.3절 21).
constexpr uint64 CopyRockId = 2976;
constexpr uint64 CopyStoreRockId = 2977;
constexpr uint64 CopyEngineId = 2978;
constexpr uint64 CopyDirtyId = 2979;
// 복사 시험에서 dirty 원본에 넣는 저장하지 않은 편집 값이다.
constexpr int32 CopyEditedLevel = 37;

// 삭제 전 닫기를 시험이 정하는 닫는 쪽이다.
class TestCloser final : public AssetPackageCloser {
public:
    Result<void> ClosePackage(AssetId id, bool discard) noexcept override {
        ++calls;
        lastDiscard = discard;
        if (refuse != ErrorCode::None) {
            return Result<void>::Failure(refuse);
        }

        // 계약 위반: 닫지 않고 성공을 돌려준다.
        if (pretend) {
            return Result<void>::Success();
        }

        return set->Close(id);
    }

    EditorPackageSet* set = nullptr;
    ErrorCode refuse = ErrorCode::None;
    bool pretend = false;
    uint32 calls = 0;
    bool lastDiscard = false;
};

bool DirectoryExists(StringView path) noexcept {
    bool exists = false;
    return platform::PhysicalFileSystem().DirectoryExists(path.Data(), path.ByteCount(), exists) &&
           exists;
}

constexpr usize MaxComparedFileBytes = usize{16} << 20;

// path 파일 내용이 expected와 byte 단위로 같은지. 읽지 못하면 false.
bool SameFileBytes(Allocator& allocator, StringView path, Span<const uint8> expected) noexcept {
    Array<uint8> bytes(allocator);
    bool existed = false;
    if (!ReadWholeFile(platform::PhysicalFileSystem(), path, MaxComparedFileBytes, bytes,
                       existed) ||
        !existed || bytes.Size() != expected.Size()) {
        return false;
    }

    for (usize i = 0; i < bytes.Size(); ++i) {
        if (bytes[i] != expected[i]) {
            return false;
        }
    }

    return true;
}

// path에 빈 파일을 만든다(부모 디렉터리도).
bool TouchFile(StringView path) noexcept {
    usize slash = path.ByteCount();
    while (slash > 0 && path.Data()[slash - 1] != '/') {
        --slash;
    }

    platform::FileSystem& files = platform::PhysicalFileSystem();
    if (slash > 1 && !platform::MakeDirectoryTree(files, path.Data(), slash - 1)) {
        return false;
    }

    platform::File file;
    if (!file.Open(files, path.Data(), path.ByteCount(), platform::FileOpenMode::CreateAlways)) {
        return false;
    }

    return static_cast<bool>(file.Close());
}

bool RemoveFile(StringView path) noexcept {
    return static_cast<bool>(platform::PhysicalFileSystem().Delete(path.Data(), path.ByteCount()));
}

// 열린 패키지 id의 대표 EditableAsset이다(없으면 null — 다음 Open까지 쓴다).
EditableAsset* OpenEditable(EditorPackageSet& set, AssetId id) noexcept {
    const EditorPackageInfo* info = set.Find(id);
    if (info == nullptr) {
        return nullptr;
    }

    auto child = set.Registry().FindChild(set.Access(), info->package, StringView());
    if (!child) {
        return nullptr;
    }

    auto borrowed = set.Registry().Resolve<EditableAsset>(set.Access(), child.Value());
    if (!borrowed) {
        return nullptr;
    }

    auto value = borrowed.Value().Get();
    return value ? value.Value() : nullptr;
}

// root + child.
String JoinText(Allocator& allocator, StringView root, StringView child) noexcept {
    String text(allocator);
    (void)(text.TryAssign(root) && text.TryAppend(child));
    return text;
}

} // namespace

// 열기: 프로젝트(두 마운트·감시·휴지통·revision), 다시 열기·필수 인자 거부, 감시 시작 실패는
// 그 마운트만 자동 갱신 없음, 엔진 전용(게임 마운트·휴지통 없음), 닫기가 실행 휴지통을 지움.
TEST(EditorAssetSession_Opens) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SessionScene scene(env, "session-open", "session-open-engine");
    REQUIRE(scene.Prepare(env, &sources));
    scene.engineSource.openError = ErrorCode::Busy;
    REQUIRE(scene.Open(env));
    EditorAssetSession& session = scene.session;
    CHECK(session.IsOpen() && !session.IsEngineOnly() && session.Revision() != 0);
    CHECK(session.IsWatching(AssetMount::Game) && !session.IsWatching(AssetMount::Engine));
    CHECK(scene.Entry("/Game/Hero") != nullptr && scene.Entry("/Game/Leaf") != nullptr);
    CHECK(ErrorOf(session.Open(scene.Config(env))) == ErrorCode::InvalidArgument);

    String gameTrash(env.allocator);
    String engineTrash(env.allocator);
    REQUIRE(gameTrash.TryAssign(session.TrashDirectory(AssetMount::Game)));
    REQUIRE(engineTrash.TryAssign(session.TrashDirectory(AssetMount::Engine)));
    // 임시 루트는 상대 경로라 배치가 절대 경로로 바꾼다 — 게임은 프로젝트 Saved 아래, 엔진은 엔진
    // 폴더의 Saved 아래다.
    CHECK(gameTrash.View().StartsWith(session.Layout().SavedDirectory(),
                                      StringComparison::CaseSensitive) &&
          gameTrash.View().Contains("/Saved/AssetTrash/", StringComparison::CaseSensitive));
    CHECK(engineTrash.View().Contains(scene.engine.Root(), StringComparison::CaseSensitive) &&
          engineTrash.View().Contains("/Saved/AssetTrash/", StringComparison::CaseSensitive));
    // 필수 hook 표.
    EditorAssetSession noHooks(env.allocator);
    EditorAssetSessionConfig hookless = scene.Config(env);
    hookless.hooks = nullptr;
    CHECK(ErrorOf(noHooks.Open(hookless)) == ErrorCode::InvalidArgument);
    CHECK(DirectoryExists(gameTrash.View()) && DirectoryExists(engineTrash.View()));
    String lockFile(env.allocator);
    REQUIRE(lockFile.TryAssign(gameTrash.View()) && lockFile.TryAppend("/Session.lock"));
    CHECK(FileExists(lockFile.View()));

    session.Close();
    CHECK(!session.IsOpen() && !DirectoryExists(gameTrash.View()) &&
          !DirectoryExists(engineTrash.View()));

    // 필수 인자.
    EditorAssetSessionConfig missing = scene.Config(env);
    missing.types = nullptr;
    CHECK(ErrorOf(session.Open(missing)) == ErrorCode::InvalidArgument && !session.IsOpen());

    // 엔진 전용.
    scene.engineSource.openError = ErrorCode::None;
    REQUIRE(scene.Open(env, true));
    CHECK(session.IsEngineOnly() && session.IsWatching(AssetMount::Engine) &&
          !session.IsWatching(AssetMount::Game));
    CHECK(session.TrashDirectory(AssetMount::Game).IsEmpty() &&
          !session.TrashDirectory(AssetMount::Engine).IsEmpty());
    CHECK(scene.Entry("/Game/Hero") == nullptr);
    // 엔진 콘텐츠 보호는 기본 꺼짐이고 설정이 패키지 집합에 닿는다(MaterialEditor 5.7절 ME1b4
    // 세부 1).
    CHECK(!session.Packages().ProtectsMount(AssetMount::Engine));
    session.Close();
    EditorAssetSessionConfig protecting = scene.Config(env);
    protecting.protectEngineContent = true;
    REQUIRE(session.Open(protecting));
    CHECK(session.Packages().ProtectsMount(AssetMount::Engine) &&
          !session.Packages().ProtectsMount(AssetMount::Game));
}

// 감시: 원천 이벤트를 Tick이 반영해 revision이 오르고, 이벤트가 없으면 그대로다. 쓰기 구간을 열
// 때도 쌓인 이벤트를 반영한다.
TEST(EditorAssetSession_TickAppliesChanges) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SessionScene scene(env, "session-tick", "session-tick-engine");
    REQUIRE(scene.Prepare(env, &sources));
    REQUIRE(scene.Open(env));
    EditorAssetSession& session = scene.session;
    uint64 seen = session.Revision();
    session.Tick();
    CHECK(session.Revision() == seen);

    REQUIRE(WriteContentFile(env.allocator, scene.project, "Extra.rasset", sources.cycleA.View()));
    REQUIRE(scene.gameSource.Push(DirectoryChangeKind::Added, "Extra.rasset"));
    session.Tick();
    CHECK(session.Revision() > seen && scene.Entry("/Game/Extra") != nullptr);
    seen = session.Revision();

    REQUIRE(WriteContentFile(env.allocator, scene.project, "Other.rasset", sources.cycleB.View()));
    REQUIRE(scene.gameSource.Push(DirectoryChangeKind::Added, "Other.rasset"));
    {
        auto scope = session.BeginWrite();
        REQUIRE(scope);
        CHECK(session.Revision() > seen && scene.Entry("/Game/Other") != nullptr);
    }
}

// 쓰기 구간: 겹친 구간은 잠금 하나(깊이), 쥔 동안 다른 잠금 객체는 Busy, 다 닫으면 놓는다. 다른
// 잠금 객체가 쥐면 구간·조작이 Busy다(기다리지 않는다).
TEST(EditorAssetSession_WriteScopes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SessionScene scene(env, "session-write", "session-write-engine");
    REQUIRE(scene.Prepare(env, &sources));
    REQUIRE(scene.Open(env));
    EditorAssetSession& session = scene.session;
    AssetDatabaseLock other;
    {
        auto outer = session.BeginWrite();
        auto inner = session.BeginWrite();
        REQUIRE(outer && inner);
        CHECK(session.WriteDepth() == 2 && &outer.Value().Lock() == &inner.Value().Lock() &&
              outer.Value().Lock().IsHeld());
        CHECK(ErrorOf(other.Acquire(session.Layout(), 0)) == ErrorCode::Busy);
        inner.Value().End();
        CHECK(session.WriteDepth() == 1 && !inner.Value().IsActive() &&
              outer.Value().Lock().IsHeld());
        // 옮긴 구간이 깊이를 잇는다.
        auto moved = Move(outer.Value());
        CHECK(!outer.Value().IsActive() && moved.IsActive() && session.WriteDepth() == 1);
    }

    CHECK(session.WriteDepth() == 0);
    REQUIRE(other.Acquire(session.Layout(), 0));
    CHECK(ErrorOf(session.BeginWrite()) == ErrorCode::Busy && session.WriteDepth() == 0);
    AssetOperationReport report(env.allocator);
    CHECK(ErrorOf(session.Duplicate("/Game/Leaf", report)) == ErrorCode::Busy);
    CHECK(ErrorOf(session.Delete("/Game/Leaf", AssetDeleteMode::Normal, report)) ==
          ErrorCode::Busy);
    CHECK(ErrorOf(session.Rename("/Game/Leaf", "Stone", report)) == ErrorCode::Busy);
    String leaf = scene.ContentPath("Leaf.rasset");
    CHECK(FileExists(leaf.View()) && session.WriteDepth() == 0);
    other.Release();
    REQUIRE(session.Rename("/Game/Leaf", "Stone", report));

    // 열린 구간으로 닫으면 잠금을 놓고(Error), 다시 연 세션에서 옛 구간이 끝나도 새 구간의 깊이는
    // 그대로다.
    auto stale = session.BeginWrite();
    REQUIRE(stale);
    session.Close();
    CHECK(!session.IsOpen() && session.WriteDepth() == 0);
    REQUIRE(other.Acquire(session.Layout(), 0));
    other.Release();
    REQUIRE(scene.Open(env));
    auto fresh = session.BeginWrite();
    REQUIRE(fresh);
    stale.Value().End();
    CHECK(session.WriteDepth() == 1 && fresh.Value().Lock().IsHeld());
    fresh.Value().End();
    CHECK(session.WriteDepth() == 0);
}

// 조작: 이름 바꾸기(별칭·id·잘못된 이름), 이동(마운트 넘음·경로 규칙), 삭제(참조됨 거부·Force·
// 휴지통), 복제 원본이 열려 있지 않았으면 닫음.
TEST(EditorAssetSession_Operations) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SessionScene scene(env, "session-ops", "session-ops-engine");
    REQUIRE(scene.Prepare(env, &sources));
    REQUIRE(scene.Open(env));
    EditorAssetSession& session = scene.session;
    AssetOperationReport report(env.allocator);

    // 이름 바꾸기.
    REQUIRE(session.Rename("/Game/Leaf", "Stone", report));
    CHECK(report.path.View() == "/Game/Stone" && report.id == FixedId(LeafId));
    CHECK(FileExists(scene.ContentPath("Stone.rasset").View()) &&
          !FileExists(scene.ContentPath("Leaf.rasset").View()));
    {
        auto aliases = session.Service().Aliases(AssetMount::Game);
        auto old = ParseLogicalPath(env.allocator, "/Game/Leaf");
        REQUIRE(aliases && old);
        CHECK(aliases.Value()->Find(old.Value().Key()) != AssetAliasNone);
    }

    const StringView badNames[] = {"", "Sub/Stone", "Bad Name"};
    for (StringView name : badNames) {
        CHECK(ErrorOf(session.Rename("/Game/Stone", name, report)) == ErrorCode::InvalidArgument &&
              report.diagnostic.code == AssetDiagnosticCode::InvalidPath);
    }

    // 이동.
    REQUIRE(session.Move("/Game/Stone", "/Game/Dir/Stone", report));
    CHECK(report.path.View() == "/Game/Dir/Stone" &&
          FileExists(scene.ContentPath("Dir/Stone.rasset").View()));
    CHECK(ErrorOf(session.Move("/Game/Dir/Stone", "/Engine/Stone", report)) ==
              ErrorCode::InvalidArgument &&
          report.diagnostic.code == AssetDiagnosticCode::None);
    CHECK(ErrorOf(session.Move("Game/Dir/Stone", "/Game/Stone", report)) ==
              ErrorCode::InvalidArgument &&
          report.diagnostic.code == AssetDiagnosticCode::InvalidPath && report.path.IsEmpty());
    // 디렉터리 이름 바꾸기는 id가 없다.
    REQUIRE(session.Rename("/Game/Dir", "Folder", report));
    CHECK(report.path.View() == "/Game/Folder" && report.id.IsNull() &&
          FileExists(scene.ContentPath("Folder/Stone.rasset").View()));

    // 참조된 삭제는 거부하고 참조자를 보인다. Force는 휴지통으로 옮긴다.
    CHECK(ErrorOf(session.Delete("/Game/Hero", AssetDeleteMode::Normal, report)) ==
              ErrorCode::InvalidArgument &&
          report.diagnostic.code == AssetDiagnosticCode::ReferencedBy);
    CHECK(report.referencerPaths.Size() == 1 &&
          report.referencerPaths[0].View() == "/Game/Villain");
    CHECK(FileExists(scene.ContentPath("Hero.rasset").View()));
    REQUIRE(session.Delete("/Game/Hero", AssetDeleteMode::Force, report));
    CHECK(report.id == FixedId(HeroId) && report.path.View() == "/Game/Hero" &&
          report.referencerPaths.Size() == 1);
    CHECK(report.trashFile.View().StartsWith(session.TrashDirectory(AssetMount::Game),
                                             StringComparison::CaseSensitive) &&
          FileExists(report.trashFile.View()));
    CHECK(!FileExists(scene.ContentPath("Hero.rasset").View()) &&
          scene.Entry("/Game/Hero") == nullptr);

    // 복제: 열려 있지 않던 원본은 끝나면 닫힌다.
    CHECK(session.Packages().Find(FixedId(BaseId)) == nullptr);
    REQUIRE(session.Duplicate("/Game/Base", report));
    CHECK(report.path.View() == "/Game/Base1" && !report.id.IsNull() &&
          report.id != FixedId(BaseId) && scene.Entry("/Game/Base1") != nullptr);
    CHECK(session.Packages().Find(FixedId(BaseId)) == nullptr);
}

// 열린 패키지: dirty 삭제는 Normal이면 Busy(파일·패키지 그대로), DiscardChanges면 닫고 지움, 닫는
// 쪽이 거부하면 삭제 거부, 닫는 쪽이 닫으면 지움, 이동은 열린 채 새 경로, 저장하지 않은 새 패키지는
// 닫기만(휴지통 없음), 복제 원본이 열려 있었으면 그대로.
TEST(EditorAssetSession_OpenPackages) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SessionScene scene(env, "session-open-packages", "session-open-packages-engine");
    REQUIRE(scene.Prepare(env, &sources));
    REQUIRE(scene.Open(env));
    EditorAssetSession& session = scene.session;
    EditorPackageSet& set = session.Packages();
    AssetOperationReport report(env.allocator);

    // dirty 열린 패키지.
    REQUIRE(set.Open(FixedId(VillainId)));
    REQUIRE(set.MarkDirty(FixedId(VillainId)));
    CHECK(ErrorOf(session.Delete("/Game/Villain", AssetDeleteMode::Normal, report)) ==
              ErrorCode::Busy &&
          report.unsavedEdits);
    CHECK(set.Find(FixedId(VillainId)) != nullptr &&
          FileExists(scene.ContentPath("Villain.rasset").View()));
    REQUIRE(session.Delete("/Game/Villain", AssetDeleteMode::DiscardChanges, report));
    CHECK(report.discardedEdits && !report.unsavedEdits && !report.trashFile.IsEmpty() &&
          set.Find(FixedId(VillainId)) == nullptr &&
          !FileExists(scene.ContentPath("Villain.rasset").View()));

    // 닫는 쪽: 거부하면 삭제 거부, 닫으면 지움(깨끗한 패키지 — 버리기 아님).
    TestCloser closer;
    closer.set = &set;
    closer.refuse = ErrorCode::Busy;
    session.SetPackageCloser(&closer);
    REQUIRE(set.Open(FixedId(LeafId)));
    CHECK(ErrorOf(session.Delete("/Game/Leaf", AssetDeleteMode::Normal, report)) ==
              ErrorCode::Busy &&
          closer.calls == 1 && !closer.lastDiscard && !report.unsavedEdits);
    CHECK(set.Find(FixedId(LeafId)) != nullptr &&
          FileExists(scene.ContentPath("Leaf.rasset").View()));
    closer.refuse = ErrorCode::None;
    REQUIRE(session.Delete("/Game/Leaf", AssetDeleteMode::Normal, report));
    CHECK(closer.calls == 2 && set.Find(FixedId(LeafId)) == nullptr && !report.discardedEdits &&
          !FileExists(scene.ContentPath("Leaf.rasset").View()));
    session.SetPackageCloser(nullptr);

    // 이동: 열린 패키지는 열린 채 새 경로다.
    REQUIRE(set.Open(FixedId(DerivedId)));
    REQUIRE(session.Move("/Game/Derived", "/Game/Moved/Derived", report));
    const EditorPackageInfo* derived = set.Find(FixedId(DerivedId));
    REQUIRE(derived != nullptr);
    CHECK(derived->fileName.View() == "Moved/Derived.rasset" && report.id == FixedId(DerivedId));

    // 저장하지 않은 새 패키지: 늘 dirty — Normal은 Busy, DiscardChanges는 닫기만.
    auto fresh = ParseLogicalPath(env.allocator, "/Game/Fresh");
    REQUIRE(fresh);
    REQUIRE(set.Create(fresh.Value(), GeneratedType<EditableAsset>::Id(), FixedId(FreshId)));
    CHECK(ErrorOf(session.Delete("/Game/Fresh", AssetDeleteMode::Normal, report)) ==
              ErrorCode::Busy &&
          report.unsavedEdits);
    REQUIRE(session.Delete("/Game/Fresh", AssetDeleteMode::DiscardChanges, report));
    CHECK(report.trashFile.IsEmpty() && report.discardedEdits && report.id == FixedId(FreshId) &&
          set.Find(FixedId(FreshId)) == nullptr);

    // 복제: 열려 있던 원본은 열린 채 남는다.
    REQUIRE(session.Duplicate("/Game/Moved/Derived", report));
    CHECK(report.path.View() == "/Game/Moved/Derived1" && set.Find(FixedId(DerivedId)) != nullptr);
}

// 복제 이름(UE CreateUniqueAssetName): 원래 이름부터, 끝 숫자를 올림·자릿수 0 채움, 숫자만인 이름은
// `_2`부터, 쓰인 이름·디스크에만 있는 파일은 건너뜀.
TEST(EditorAssetSession_DuplicateNames) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SessionScene scene(env, "session-names", "session-names-engine");
    REQUIRE(scene.Prepare(env, nullptr));
    REQUIRE(scene.Open(env));
    EditorAssetSession& session = scene.session;
    REQUIRE(scene.CreateSaved("/Game/Names/Rock", RockId));
    REQUIRE(scene.CreateSaved("/Game/Names/Rock9", RockNineId));
    REQUIRE(scene.CreateSaved("/Game/Names/Rock007", RockPaddedId));
    REQUIRE(scene.CreateSaved("/Game/Names/123", NumberId));
    REQUIRE(scene.CreateSaved("/Game/Names/Gem", GemId));
    REQUIRE(scene.CreateSaved("/Game/Zero/Rock0", RockZeroId));
    REQUIRE(scene.CreateSaved("/Game/Names/Rock99", RockNinetyNineId));
    const uint8 junk[] = {1, 2, 3};
    REQUIRE(WriteContentFile(env.allocator, scene.project, "Names/Gem1.rasset",
                             Span<const uint8>(junk, 3)));
    AssetOperationReport report(env.allocator);
    EditorPackageSet& set = session.Packages();
    // 별칭 자리(Ore1을 옮겨 남은 옛 경로).
    REQUIRE(scene.CreateSaved("/Game/Alias/Ore", OreId));
    REQUIRE(scene.CreateSaved("/Game/Alias/Ore1", OreOneId));
    REQUIRE(session.Move("/Game/Alias/Ore1", "/Game/Alias/Moved", report));
    // 저장하지 않은 새 패키지 자리.
    REQUIRE(scene.CreateSaved("/Game/Unsaved/Pebble", PebbleId));
    auto pebbleOne = ParseLogicalPath(env.allocator, "/Game/Unsaved/Pebble1");
    REQUIRE(pebbleOne && set.Create(pebbleOne.Value(), GeneratedType<EditableAsset>::Id(),
                                    FixedId(PebbleOneId)));
    // missing 패키지 자리(파일·색인 항목은 사라지고 열린 채 남음).
    REQUIRE(scene.CreateSaved("/Game/Gone/Stone", StoneId));
    REQUIRE(scene.CreateSaved("/Game/Gone/Stone1", StoneOneId));
    REQUIRE(RemoveFile(scene.ContentPath("Gone/Stone1.rasset").View()));
    REQUIRE(scene.gameSource.Push(DirectoryChangeKind::Removed, "Gone/Stone1.rasset"));
    session.Tick();
    REQUIRE(scene.Entry("/Game/Gone/Stone1") == nullptr);
    REQUIRE(set.MarkMissing(FixedId(StoneOneId)));

    struct Case {
        StringView source;
        StringView expected;
    };

    const Case cases[] = {{"/Game/Names/Rock", "/Game/Names/Rock1"},
                          {"/Game/Names/Rock", "/Game/Names/Rock2"},
                          {"/Game/Names/Rock9", "/Game/Names/Rock10"},
                          {"/Game/Names/Rock007", "/Game/Names/Rock008"},
                          {"/Game/Names/123", "/Game/Names/123_2"},
                          {"/Game/Names/Gem", "/Game/Names/Gem2"},
                          {"/Game/Zero/Rock0", "/Game/Zero/Rock1"},
                          {"/Game/Names/Rock99", "/Game/Names/Rock100"},
                          {"/Game/Alias/Ore", "/Game/Alias/Ore2"},
                          {"/Game/Unsaved/Pebble", "/Game/Unsaved/Pebble2"},
                          {"/Game/Gone/Stone", "/Game/Gone/Stone2"}};
    for (const Case& testCase : cases) {
        REQUIRE(session.Duplicate(testCase.source, report));
        CHECK(report.path.View() == testCase.expected && scene.Entry(testCase.expected) != nullptr);
    }

    CHECK(ErrorOf(session.Duplicate("/Game/Names/Missing", report)) == ErrorCode::NotFound);
    CHECK(ErrorOf(session.Duplicate("Names/Rock", report)) == ErrorCode::InvalidArgument &&
          report.diagnostic.code == AssetDiagnosticCode::InvalidPath);
}

// 다른 폴더로 복사(36장 36.3절 21 — 끌어 놓기 Copy Here): 같은 이름·새 id, 기록 Duplicate와
// undo·redo(같은 id), 겹치면 복제 이름, 마운트 뿌리, `/Engine` → `/Game`, 이 호출이 연 원본은
// 닫히고 열린 dirty 원본은 그대로, 경로 규칙 오류.
TEST(EditorAssetSession_Copy) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SessionScene scene(env, "session-copy", "session-copy-engine");
    REQUIRE(scene.Prepare(env, nullptr));
    REQUIRE(scene.Open(env));
    EditorAssetSession& session = scene.session;
    const editor::AssetOperationHistory& history = session.History();
    EditorPackageSet& set = session.Packages();
    REQUIRE(scene.CreateSaved("/Game/Kit/Rock", CopyRockId));
    REQUIRE(scene.CreateSaved("/Game/Store/Rock", CopyStoreRockId));
    REQUIRE(scene.CreateSaved("/Engine/Granite", CopyEngineId));
    REQUIRE(scene.CreateSaved("/Game/Kit/Dirty", CopyDirtyId));
    const bool rockOpen = set.Find(FixedId(CopyRockId)) != nullptr;
    AssetOperationReport report(env.allocator);

    // 다른 폴더: 같은 이름, 새 id, 기록 하나(Duplicate).
    const usize before = history.UndoCount();
    REQUIRE(session.Copy("/Game/Kit/Rock", "/Game/Shelf", report));
    const AssetIndexEntry* copy = scene.Entry("/Game/Shelf/Rock");
    REQUIRE(copy != nullptr);
    const AssetId copyId = copy->id;
    CHECK(report.path.View() == "/Game/Shelf/Rock" && report.id == copyId &&
          copyId != FixedId(CopyRockId) && scene.Entry("/Game/Kit/Rock") != nullptr);
    REQUIRE(history.UndoCount() == before + 1 && history.PeekUndo()->steps.Size() == 1);
    CHECK(history.PeekUndo()->steps[0].kind == editor::AssetOperationKind::Duplicate);
    CHECK((set.Find(FixedId(CopyRockId)) != nullptr) == rockOpen);

    // undo는 사본을 지우고 redo는 같은 id로 되살린다.
    REQUIRE(session.Undo(report));
    CHECK(scene.Entry("/Game/Shelf/Rock") == nullptr && scene.Entry("/Game/Kit/Rock") != nullptr);
    REQUIRE(session.Redo(report));
    copy = scene.Entry("/Game/Shelf/Rock");
    CHECK(copy != nullptr && copy->id == copyId);

    // 대상에 같은 이름이 있으면 복제 이름이다. 마운트 뿌리와 `/Engine` → `/Game`도 된다.
    REQUIRE(session.Copy("/Game/Kit/Rock", "/Game/Store", report));
    CHECK(report.path.View() == "/Game/Store/Rock1" && scene.Entry("/Game/Store/Rock1") != nullptr);
    REQUIRE(session.Copy("/Game/Kit/Rock", "/Game", report));
    CHECK(report.path.View() == "/Game/Rock" && scene.Entry("/Game/Rock") != nullptr);
    REQUIRE(session.Copy("/Engine/Granite", "/Game/Kit", report));
    CHECK(report.path.View() == "/Game/Kit/Granite" &&
          scene.Entry("/Game/Kit/Granite") != nullptr && scene.Entry("/Engine/Granite") != nullptr);

    // 열린 dirty 원본은 열린 채 dirty이고, 사본은 그 메모리 상태다(저장하지 않은 편집 포함 —
    // Duplicate와 같다).
    REQUIRE(set.Open(FixedId(CopyDirtyId)));
    EditableAsset* edited = OpenEditable(set, FixedId(CopyDirtyId));
    REQUIRE(edited != nullptr);
    edited->level = CopyEditedLevel;
    REQUIRE(set.MarkDirty(FixedId(CopyDirtyId)));
    REQUIRE(session.Copy("/Game/Kit/Dirty", "/Game/Shelf", report));
    const EditorPackageInfo* dirty = set.Find(FixedId(CopyDirtyId));
    CHECK(report.path.View() == "/Game/Shelf/Dirty" && dirty != nullptr && dirty->dirty);
    const AssetId dirtyCopy = report.id;
    REQUIRE(!dirtyCopy.IsNull() && set.Open(dirtyCopy));
    const EditableAsset* copiedValue = OpenEditable(set, dirtyCopy);
    CHECK(copiedValue != nullptr && copiedValue->level == CopyEditedLevel);

    // 경로 규칙: 대상 디렉터리, 없는 원본.
    CHECK(ErrorOf(session.Copy("/Game/Kit/Rock", "Kit", report)) == ErrorCode::InvalidArgument &&
          report.diagnostic.code == AssetDiagnosticCode::InvalidPath);
    CHECK(ErrorOf(session.Copy("/Game/Kit/Missing", "/Game/Shelf", report)) == ErrorCode::NotFound);
}

// 참조를 고쳐 쓰는 복사(Docs/Design/AssetSystem 7.1절 26 A2k — Advanced Copy Here): Villain(→
// Hero)과 Hero(→ Base·Derived·SoftOnly)를 함께 복사하면 사본 Villain은 사본 Hero를, 사본 Hero는
// 그대로 원래 Base를 가리킨다. 기록 하나(Duplicate 둘), undo로 둘 다 없고 redo로 같은 id·같은
// 참조다. 열린 패키지 수는 호출 전과 같다(이 호출이 연 원본은 닫는다). 저장하지 않은 새 패키지도
// 원본이 된다. 바깥 묶음 안에서 부르면 바깥 묶음의 기록 하나에 든다.
TEST(EditorAssetSession_AdvancedCopy) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SessionScene scene(env, "session-advanced-copy", "session-advanced-copy-engine");
    REQUIRE(scene.Prepare(env, &sources));
    REQUIRE(scene.Open(env));
    EditorAssetSession& session = scene.session;
    const editor::AssetOperationHistory& history = session.History();
    AssetOperationReport report(env.allocator);

    const usize before = history.UndoCount();
    const usize openBefore = session.Packages().Count();
    const editor::AssetCopyRequest items[] = {{"/Game/Villain", "/Game/Kit/Villain"},
                                              {"/Game/Hero", "/Game/Kit/Sub/Hero"}};
    REQUIRE(session.AdvancedCopy(items, report));
    CHECK(session.Packages().Count() == openBefore);
    REQUIRE(report.copied.Size() == 2);
    CHECK(report.copied[0].path.View() == "/Game/Kit/Villain" &&
          report.copied[1].path.View() == "/Game/Kit/Sub/Hero" && report.recorded);
    const AssetId villainCopy = report.copied[0].id;
    const AssetId heroCopy = report.copied[1].id;
    const AssetIndexEntry* villainEntry = scene.Entry("/Game/Kit/Villain");
    const AssetIndexEntry* heroEntry = scene.Entry("/Game/Kit/Sub/Hero");
    REQUIRE(villainEntry != nullptr && heroEntry != nullptr);
    CHECK(villainEntry->id == villainCopy && heroEntry->id == heroCopy &&
          villainCopy != FixedId(VillainId) && heroCopy != FixedId(HeroId));
    CHECK(scene.Entry("/Game/Villain") != nullptr && scene.Entry("/Game/Hero") != nullptr);

    // 참조: 사본 Villain → 사본 Hero, 사본 Hero → 원래 Base(Hard)·Derived(EditorOnly).
    const auto hardTargets = [&](AssetId id, AssetId expected) noexcept {
        Array<const PackageDependencyEntry*> found(env.allocator);
        if (!session.Service().Index().Dependencies(
                id, DependencyKindBit(PackageDependencyKind::Hard), found)) {
            return false;
        }

        return found.Size() == 1 && found[0]->asset == expected;
    };
    CHECK(hardTargets(villainCopy, heroCopy));
    CHECK(hardTargets(heroCopy, FixedId(BaseId)));
    Array<const PackageDependencyEntry*> editorOnly(env.allocator);
    REQUIRE(session.Service().Index().Dependencies(
        heroCopy, DependencyKindBit(PackageDependencyKind::EditorOnly), editorOnly));
    CHECK(editorOnly.Size() == 1 && editorOnly[0]->asset == FixedId(DerivedId));
    // 원래 Villain은 원래 Hero를 가리킨다.
    CHECK(hardTargets(FixedId(VillainId), FixedId(HeroId)));

    // 기록 하나, 단계 둘(Duplicate).
    REQUIRE(history.UndoCount() == before + 1 && history.PeekUndo()->steps.Size() == 2);
    CHECK(history.PeekUndo()->steps[0].kind == editor::AssetOperationKind::Duplicate &&
          history.PeekUndo()->steps[1].kind == editor::AssetOperationKind::Duplicate);

    // undo는 둘 다 지우고 redo는 같은 id·같은 참조로 되살린다.
    REQUIRE(session.Undo(report));
    CHECK(scene.Entry("/Game/Kit/Villain") == nullptr &&
          scene.Entry("/Game/Kit/Sub/Hero") == nullptr && scene.Entry("/Game/Villain") != nullptr);
    REQUIRE(session.Redo(report));
    villainEntry = scene.Entry("/Game/Kit/Villain");
    heroEntry = scene.Entry("/Game/Kit/Sub/Hero");
    CHECK(villainEntry != nullptr && villainEntry->id == villainCopy && heroEntry != nullptr &&
          heroEntry->id == heroCopy);
    CHECK(hardTargets(villainCopy, heroCopy));

    // 저장하지 않은 새 패키지 원본: 사본은 저장된 새 파일이고 원본은 그대로 새 패키지다.
    constexpr uint64 FreshId = 0x5a01;
    {
        auto freshPath = ParseLogicalPath(env.allocator, "/Game/Fresh");
        REQUIRE(freshPath);
        auto scope = session.BeginWrite();
        REQUIRE(scope);
        REQUIRE(session.Packages().Create(freshPath.Value(), GeneratedType<EditableAsset>::Id(),
                                          FixedId(FreshId)));
    }

    const editor::AssetCopyRequest fresh[] = {{"/Game/Fresh", "/Game/Kit/Fresh"}};
    REQUIRE(session.AdvancedCopy(fresh, report));
    REQUIRE(report.copied.Size() == 1);
    const AssetIndexEntry* freshEntry = scene.Entry("/Game/Kit/Fresh");
    CHECK(freshEntry != nullptr && freshEntry->id == report.copied[0].id &&
          FileExists(scene.ContentPath("Kit/Fresh.rasset").View()));
    const EditorPackageInfo* freshInfo = session.Packages().Find(FixedId(FreshId));
    CHECK(freshInfo != nullptr && freshInfo->unsaved && scene.Entry("/Game/Fresh") == nullptr);

    // 바깥 묶음 안: 기록은 바깥 묶음이 끝날 때 하나다.
    const usize outer = history.UndoCount();
    {
        auto group = session.BeginGroup();
        REQUIRE(group);
        const editor::AssetCopyRequest leaf[] = {{"/Game/Leaf", "/Game/Kit/Leaf"}};
        REQUIRE(session.AdvancedCopy(leaf, report));
        CHECK(history.UndoCount() == outer);
        group.Value().End();
    }

    CHECK(history.UndoCount() == outer + 1 && history.PeekUndo()->steps.Size() == 1);
}

// 쓰기 전 검사: 빈 목록·대상 겹침(대소문자만 다름)·같은 원본 둘·`/Engine` 대상·경로 규칙은
// InvalidArgument, 없는 원본은 NotFound, 차 있는 대상은 AlreadyExists(report.path)다. 어느 것도
// 쓰지 않고 기록을 남기지 않는다. 닫힌 세션은 InvalidArgument다.
TEST(EditorAssetSession_AdvancedCopyChecks) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SessionScene scene(env, "session-advanced-checks", "session-advanced-checks-engine");
    REQUIRE(scene.Prepare(env, &sources));
    REQUIRE(scene.Open(env));
    EditorAssetSession& session = scene.session;
    const editor::AssetOperationHistory& history = session.History();
    AssetOperationReport report(env.allocator);
    const usize before = history.UndoCount();
    using Request = editor::AssetCopyRequest;

    CHECK(ErrorOf(session.AdvancedCopy({}, report)) == ErrorCode::InvalidArgument);
    const Request overlap[] = {{"/Game/Leaf", "/Game/Kit/Leaf"}, {"/Game/Hero", "/Game/kit/LEAF"}};
    CHECK(ErrorOf(session.AdvancedCopy(overlap, report)) == ErrorCode::InvalidArgument &&
          report.path.View() == "/Game/kit/LEAF");
    const Request twice[] = {{"/Game/Leaf", "/Game/Kit/Leaf"}, {"/Game/Leaf", "/Game/Kit/Leaf2"}};
    CHECK(ErrorOf(session.AdvancedCopy(twice, report)) == ErrorCode::InvalidArgument &&
          report.path.View() == "/Game/Leaf");
    const Request engine[] = {{"/Game/Leaf", "/Engine/Leaf"}};
    CHECK(ErrorOf(session.AdvancedCopy(engine, report)) == ErrorCode::InvalidArgument &&
          report.path.View() == "/Engine/Leaf");
    const Request badSource[] = {{"Leaf", "/Game/Kit/Leaf"}};
    CHECK(ErrorOf(session.AdvancedCopy(badSource, report)) == ErrorCode::InvalidArgument &&
          report.diagnostic.code == AssetDiagnosticCode::InvalidPath &&
          report.path.View() == "Leaf");
    const Request badPath[] = {{"/Game/Leaf", "Kit/Leaf"}};
    CHECK(ErrorOf(session.AdvancedCopy(badPath, report)) == ErrorCode::InvalidArgument &&
          report.diagnostic.code == AssetDiagnosticCode::InvalidPath &&
          report.path.View() == "Kit/Leaf");
    const Request missing[] = {{"/Game/Leaf", "/Game/Kit/Leaf"},
                               {"/Game/Nowhere", "/Game/Kit/Nowhere"}};
    CHECK(ErrorOf(session.AdvancedCopy(missing, report)) == ErrorCode::NotFound &&
          report.path.View() == "/Game/Nowhere");
    const Request occupied[] = {{"/Game/Leaf", "/Game/Kit/Leaf"}, {"/Game/Hero", "/Game/Villain"}};
    CHECK(ErrorOf(session.AdvancedCopy(occupied, report)) == ErrorCode::AlreadyExists &&
          report.path.View() == "/Game/Villain");
    CHECK(scene.Entry("/Game/Kit/Leaf") == nullptr && history.UndoCount() == before &&
          report.copied.IsEmpty());

    session.Close();
    const Request leaf[] = {{"/Game/Leaf", "/Game/Kit/Leaf"}};
    CHECK(ErrorOf(session.AdvancedCopy(leaf, report)) == ErrorCode::InvalidArgument);
}

// 중간 실패: Base 파일이 없어 Hero에 미해결 import가 있으면(MissingDependency) 앞서 만든 Leaf
// 사본도 되돌려 없고, 기록이 없으며, 원본은 그대로다(report.path = 실패한 원본, 원본 파일 byte
// 그대로, 열린 패키지 수 그대로). 앞 사본(Villain)이 뒤 사본(Hero)을 참조한 채 셋째(Hub — CycleA
// 파일이 없다)가 실패해도 이번 사본들이 서로의 peers라 모두 되돌린다.
TEST(EditorAssetSession_AdvancedCopyRollsBack) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SessionScene scene(env, "session-advanced-rollback", "session-advanced-rollback-engine");
    REQUIRE(scene.Prepare(env, &sources));
    const String baseFile = scene.ContentPath("Base.rasset");
    REQUIRE(RemoveFile(baseFile.View()));
    REQUIRE(scene.Open(env));
    EditorAssetSession& session = scene.session;
    const editor::AssetOperationHistory& history = session.History();
    AssetOperationReport report(env.allocator);
    const usize before = history.UndoCount();

    const usize openBefore = session.Packages().Count();
    const editor::AssetCopyRequest items[] = {{"/Game/Leaf", "/Game/Kit/Leaf"},
                                              {"/Game/Hero", "/Game/Kit/Hero"}};
    auto copied = session.AdvancedCopy(items, report);
    CHECK(!copied && report.diagnostic.code == AssetDiagnosticCode::MissingDependency &&
          report.path.View() == "/Game/Hero" && report.copied.IsEmpty() && !report.recorded);
    CHECK(scene.Entry("/Game/Kit/Leaf") == nullptr && scene.Entry("/Game/Kit/Hero") == nullptr &&
          !FileExists(scene.ContentPath("Kit/Leaf.rasset").View()));
    CHECK(scene.Entry("/Game/Leaf") != nullptr && scene.Entry("/Game/Hero") != nullptr &&
          history.UndoCount() == before && session.Packages().Count() == openBefore);
    CHECK(
        SameFileBytes(env.allocator, scene.ContentPath("Leaf.rasset").View(), sources.leaf.View()));
}

// 앞 사본이 뒤 사본을 참조한 채 실패: Villain 사본(→ Hero 사본)과 Hero 사본을 만든 뒤 Hub(CycleA
// 파일이 없어 MissingDependency)가 실패하면 Hero 사본을 먼저 되돌려도 참조자 Villain 사본이 같은
// 동작의 사본이라 지운다. 사본·기록이 남지 않고 원본 파일은 그대로다.
TEST(EditorAssetSession_AdvancedCopyRollsBackLinkedCopies) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SessionScene scene(env, "session-advanced-linked", "session-advanced-linked-engine");
    REQUIRE(scene.Prepare(env, &sources));
    REQUIRE(WriteContentFile(env.allocator, scene.project, "Hub.rasset", sources.hub.View()));
    REQUIRE(scene.Open(env));
    EditorAssetSession& session = scene.session;
    const editor::AssetOperationHistory& history = session.History();
    AssetOperationReport report(env.allocator);
    const usize before = history.UndoCount();
    const usize openBefore = session.Packages().Count();

    const editor::AssetCopyRequest items[] = {{"/Game/Villain", "/Game/Kit/Villain"},
                                              {"/Game/Hero", "/Game/Kit/Hero"},
                                              {"/Game/Hub", "/Game/Kit/Hub"}};
    auto copied = session.AdvancedCopy(items, report);
    CHECK(!copied && report.diagnostic.code == AssetDiagnosticCode::MissingDependency &&
          report.path.View() == "/Game/Hub" && report.copied.IsEmpty() && !report.recorded);
    CHECK(scene.Entry("/Game/Kit/Villain") == nullptr && scene.Entry("/Game/Kit/Hero") == nullptr &&
          scene.Entry("/Game/Kit/Hub") == nullptr &&
          !FileExists(scene.ContentPath("Kit/Villain.rasset").View()) &&
          !FileExists(scene.ContentPath("Kit/Hero.rasset").View()));
    CHECK(history.UndoCount() == before && session.Packages().Count() == openBefore);
    CHECK(
        SameFileBytes(env.allocator, scene.ContentPath("Villain.rasset").View(),
                      sources.villain.View()) &&
        SameFileBytes(env.allocator, scene.ContentPath("Hero.rasset").View(), sources.hero.View()));
}

namespace {

// 원본 열어 두기 시험의 복제 hook 관찰이다(전역 — 한 시험 안에서만 쓴다).
EditorPackageSet* groupPackages = nullptr;
uint32 groupHookCalls = 0;
uint32 groupSourcesOpen = 0;
uint32 groupContexts = 0;
// 이 번호(1부터 센 hook 호출)의 복제 hook이 Unsupported로 실패한다(0이면 실패하지 않는다).
uint32 groupFailAt = 0;

// 관찰 전역을 시험 하나 동안만 건다(REQUIRE로 빠져나가도 다음 시험에 남지 않게).
struct GroupObserveScope {
    explicit GroupObserveScope(EditorPackageSet& packages) noexcept {
        groupPackages = &packages;
        groupHookCalls = 0;
        groupSourcesOpen = 0;
        groupContexts = 0;
        groupFailAt = 0;
    }

    ~GroupObserveScope() {
        groupPackages = nullptr;
        groupFailAt = 0;
    }

    GroupObserveScope(const GroupObserveScope&) = delete;
    GroupObserveScope& operator=(const GroupObserveScope&) = delete;
};

// TestAsset 복제 hook: 부를 때마다 묶음 원본이 모두 열려 있는지 센다.
Result<void> CountOpenGroupSources(const AssetTypeHookContext& context,
                                   AssetDuplicateSink&) noexcept {
    ++groupHookCalls;
    if (groupFailAt != 0 && groupHookCalls == groupFailAt) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (context.group == nullptr || groupPackages == nullptr) {
        return Result<void>::Success();
    }

    ++groupContexts;
    bool open = true;
    for (const PackageAssetRemap& entry : context.group->Table()) {
        open = open && groupPackages->Find(entry.from) != nullptr;
    }

    groupSourcesOpen += open ? 1 : 0;
    return Result<void>::Success();
}

} // namespace

// 원본 열어 두기(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 G2): 닫힌 원본 셋(Leaf·
// CycleA·CycleB — 서로 참조하지 않는 Leaf와 서로 Hard로 묶인 둘)을 Advanced Copy하면 복제 hook이
// 불릴 때마다 묶음 원본이 모두 열려 있고 hook 문맥에 묶음이 있다. 끝나면 이 호출이 연 것만 닫아
// 열린 패키지 수가 호출 전과 같다. 이미 열려 있던 원본(Leaf)은 그대로 열려 있다. 쓰기 전 실패와
// 연 뒤 복제 실패(둘째 hook이 Unsupported — 앞 사본은 되돌린다)도 연 것을 닫는다. 여는 중
// 실패는 EditorAssetSession_AdvancedCopyRollsBack이 본다(Hero 열기 실패 — 앞서 연 Leaf를 닫는다).
TEST(EditorAssetSession_AdvancedCopyOpensSources) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SessionScene scene(env, "session-advanced-sources", "session-advanced-sources-engine");
    REQUIRE(scene.Prepare(env, &sources));
    REQUIRE(WriteContentFile(env.allocator, scene.project, "CycleA.rasset", sources.cycleA.View()));
    REQUIRE(WriteContentFile(env.allocator, scene.project, "CycleB.rasset", sources.cycleB.View()));
    AssetTypeHooks observe;
    observe.duplicate = &CountOpenGroupSources;
    auto registration = scene.hooks.Register(GeneratedType<TestAsset>::Id(), observe);
    REQUIRE(registration);
    REQUIRE(scene.Open(env));
    EditorAssetSession& session = scene.session;
    GroupObserveScope observing(session.Packages());
    AssetOperationReport report(env.allocator);

    // Leaf는 미리 연다(호출 전에 열린 원본은 그대로다).
    REQUIRE(session.Packages().Open(FixedId(LeafId)));
    const usize openBefore = session.Packages().Count();
    CHECK(session.Packages().Find(FixedId(CycleAId)) == nullptr &&
          session.Packages().Find(FixedId(CycleBId)) == nullptr);
    const editor::AssetCopyRequest items[] = {{"/Game/CycleA", "/Game/Kit/CycleA"},
                                              {"/Game/Leaf", "/Game/Kit/Leaf"},
                                              {"/Game/CycleB", "/Game/Kit/CycleB"}};
    REQUIRE(session.AdvancedCopy(items, report));
    REQUIRE(report.copied.Size() == 3);
    CHECK(groupHookCalls == 3 && groupContexts == 3 && groupSourcesOpen == 3);
    CHECK(session.Packages().Count() == openBefore);
    CHECK(session.Packages().Find(FixedId(LeafId)) != nullptr &&
          session.Packages().Find(FixedId(CycleAId)) == nullptr &&
          session.Packages().Find(FixedId(CycleBId)) == nullptr);

    // 실패(대상 점유는 쓰기 전 검사)도 연 것을 남기지 않는다: 둘째 대상이 이미 있는 묶음.
    const editor::AssetCopyRequest occupied[] = {{"/Game/CycleA", "/Game/Kit/CycleA2"},
                                                 {"/Game/CycleB", "/Game/Kit/CycleB"}};
    CHECK(ErrorOf(session.AdvancedCopy(occupied, report)) == ErrorCode::AlreadyExists);
    CHECK(session.Packages().Count() == openBefore);

    // 연 뒤 실패: 둘째 복제 hook이 Unsupported다(쓰기 전 실패는 hook을 부르지 않았다).
    CHECK(groupHookCalls == 3);
    groupFailAt = groupHookCalls + 2;
    const editor::AssetCopyRequest refused[] = {{"/Game/CycleA", "/Game/Kit/CycleA3"},
                                                {"/Game/CycleB", "/Game/Kit/CycleB3"}};
    CHECK(ErrorOf(session.AdvancedCopy(refused, report)) == ErrorCode::Unsupported);
    CHECK(groupHookCalls == 5 && groupSourcesOpen == 4);
    CHECK(report.path.View() == "/Game/CycleB" && report.copied.IsEmpty() && !report.recorded);
    CHECK(scene.Entry("/Game/Kit/CycleA3") == nullptr &&
          scene.Entry("/Game/Kit/CycleB3") == nullptr);
    CHECK(session.Packages().Count() == openBefore);
    CHECK(session.Packages().Find(FixedId(LeafId)) != nullptr &&
          session.Packages().Find(FixedId(CycleAId)) == nullptr &&
          session.Packages().Find(FixedId(CycleBId)) == nullptr);
}

// 실행별 휴지통: 시작이 잠금을 잡을 수 있는 옛 실행 폴더만 지우고(다른 실행이 쥔 폴더는 둔다),
// 닫기가 자기 실행 폴더를 지운다.
TEST(EditorAssetSession_TrashRuns) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SessionScene scene(env, "session-trash", "session-trash-engine");
    REQUIRE(scene.Prepare(env, &sources));
    REQUIRE(scene.MakeDirectory(scene.project.Root(), "/Saved/AssetTrash/old-held"));
    REQUIRE(scene.MakeDirectory(scene.project.Root(), "/Saved/AssetTrash/old-unlocked"));
    const String held = JoinText(env.allocator, scene.project.Root(), "/Saved/AssetTrash/old-held");
    const String free = JoinText(env.allocator, scene.project.Root(), "/Saved/AssetTrash/old-free");
    // 잠금 파일이 없는 폴더는 막 만들어진 다른 실행의 것일 수 있어 남긴다.
    const String unlocked =
        JoinText(env.allocator, scene.project.Root(), "/Saved/AssetTrash/old-unlocked");
    const String heldLock = JoinText(env.allocator, held.View(), "/Session.lock");
    REQUIRE(TouchFile(JoinText(env.allocator, free.View(), "/Session.lock").View()));
    platform::FileLock other;
    REQUIRE(other.Acquire(heldLock.View().Data(), heldLock.View().ByteCount(), 0));

    REQUIRE(scene.Open(env));
    EditorAssetSession& session = scene.session;
    CHECK(!DirectoryExists(free.View()) && DirectoryExists(held.View()) &&
          DirectoryExists(unlocked.View()));
    AssetOperationReport report(env.allocator);
    REQUIRE(session.Delete("/Game/Leaf", AssetDeleteMode::Normal, report));
    CHECK(FileExists(report.trashFile.View()));
    String run(env.allocator);
    REQUIRE(run.TryAssign(session.TrashDirectory(AssetMount::Game)));
    session.Close();
    CHECK(!DirectoryExists(run.View()) && !FileExists(report.trashFile.View()) &&
          DirectoryExists(held.View()));
    other.Release();
}

// 삭제 검사: 참조된 dirty 패키지는 DiscardChanges여도 닫기 전에 거부(열린 채 dirty), 휴지통 자리
// 점유는 닫기 전에 거부, 닫는 쪽 계약 위반(성공인데 열림)은 Busy, 파일이 돌아온 missing 패키지는
// 휴지통으로, 파일 없는 missing 패키지는 닫기만.
TEST(EditorAssetSession_DeleteChecks) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SessionScene scene(env, "session-delete-checks", "session-delete-checks-engine");
    REQUIRE(scene.Prepare(env, &sources));
    REQUIRE(scene.Open(env));
    EditorAssetSession& session = scene.session;
    EditorPackageSet& set = session.Packages();
    AssetOperationReport report(env.allocator);
    const String hero = scene.ContentPath("Hero.rasset");

    REQUIRE(set.Open(FixedId(HeroId)));
    REQUIRE(set.MarkDirty(FixedId(HeroId)));
    CHECK(ErrorOf(session.Delete("/Game/Hero", AssetDeleteMode::DiscardChanges, report)) ==
              ErrorCode::InvalidArgument &&
          report.diagnostic.code == AssetDiagnosticCode::ReferencedBy && !report.closedPackage);
    const EditorPackageInfo* opened = set.Find(FixedId(HeroId));
    CHECK(opened != nullptr && opened->dirty);

    auto slot = TryFormat(env.allocator, "{}/{}.rasset", session.TrashDirectory(AssetMount::Game),
                          FixedId(HeroId));
    REQUIRE(slot && TouchFile(slot.Value().View()));
    CHECK(ErrorOf(session.Delete("/Game/Hero", AssetDeleteMode::ForceDiscardChanges, report)) ==
              ErrorCode::AlreadyExists &&
          !report.closedPackage);
    CHECK(set.Find(FixedId(HeroId)) != nullptr && FileExists(hero.View()));
    REQUIRE(RemoveFile(slot.Value().View()));

    TestCloser closer;
    closer.set = &set;
    closer.pretend = true;
    session.SetPackageCloser(&closer);
    CHECK(ErrorOf(session.Delete("/Game/Hero", AssetDeleteMode::ForceDiscardChanges, report)) ==
              ErrorCode::Busy &&
          closer.calls == 1);
    CHECK(set.Find(FixedId(HeroId)) != nullptr && FileExists(hero.View()));
    session.SetPackageCloser(nullptr);

    // 파일이 돌아온 missing(색인 항목 있음): 서비스가 휴지통으로 옮긴다.
    REQUIRE(set.Open(FixedId(VillainId)));
    REQUIRE(set.MarkMissing(FixedId(VillainId)));
    REQUIRE(session.Delete("/Game/Villain", AssetDeleteMode::DiscardChanges, report));
    CHECK(report.closedPackage && FileExists(report.trashFile.View()) &&
          !FileExists(scene.ContentPath("Villain.rasset").View()) &&
          scene.Entry("/Game/Villain") == nullptr);

    // 파일 없는 missing(색인 항목 없음): 닫기만.
    REQUIRE(set.Open(FixedId(LeafId)));
    REQUIRE(RemoveFile(scene.ContentPath("Leaf.rasset").View()));
    REQUIRE(scene.gameSource.Push(DirectoryChangeKind::Removed, "Leaf.rasset"));
    session.Tick();
    REQUIRE(scene.Entry("/Game/Leaf") == nullptr);
    REQUIRE(set.MarkMissing(FixedId(LeafId)));
    REQUIRE(session.Delete("/Game/Leaf", AssetDeleteMode::DiscardChanges, report));
    CHECK(report.closedPackage && report.trashFile.IsEmpty() && report.id == FixedId(LeafId) &&
          set.Find(FixedId(LeafId)) == nullptr);
}

// 휴지통 준비 실패: 엔진 휴지통 자리가 파일이면 프로젝트는 열리고 /Engine 삭제만 NotReady, 게임
// 휴지통 자리가 파일이면 열기 실패(다시 열 수 있음). /Engine 삭제는 엔진 휴지통으로 간다.
TEST(EditorAssetSession_TrashFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SessionScene scene(env, "session-trash-fail", "session-trash-fail-engine");
    REQUIRE(scene.Prepare(env, &sources));
    EditorAssetSession& session = scene.session;
    AssetOperationReport report(env.allocator);
    const String engineTrash = JoinText(env.allocator, scene.engine.Root(), "/Saved/AssetTrash");
    const String gameTrash = JoinText(env.allocator, scene.project.Root(), "/Saved/AssetTrash");

    REQUIRE(TouchFile(engineTrash.View()));
    REQUIRE(scene.Open(env));
    CHECK(session.HasTrash(AssetMount::Game) && !session.HasTrash(AssetMount::Engine));
    CHECK(ErrorOf(session.Delete("/Engine/Anything", AssetDeleteMode::Normal, report)) ==
          ErrorCode::NotReady);
    REQUIRE(session.Delete("/Game/Leaf", AssetDeleteMode::Normal, report));
    session.Close();
    REQUIRE(RemoveFile(engineTrash.View()));

    // 첫 열기가 만든 게임 휴지통 뿌리를 지우고 그 자리에 파일을 둔다.
    REQUIRE(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), gameTrash.View().Data(),
                                          gameTrash.View().ByteCount()));
    REQUIRE(TouchFile(gameTrash.View()));
    CHECK(!scene.Open(env) && !session.IsOpen());
    REQUIRE(RemoveFile(gameTrash.View()));
    REQUIRE(scene.Open(env));
    CHECK(session.HasTrash(AssetMount::Game) && session.HasTrash(AssetMount::Engine));

    // /Engine 삭제는 늘 Force다(다른 프로젝트의 참조자를 볼 수 없다) — 열린 패키지를 닫기 전에
    // 거부한다.
    REQUIRE(scene.CreateSaved("/Engine/Probe", EngineProbeId));
    CHECK(ErrorOf(session.Delete("/Engine/Probe", AssetDeleteMode::Normal, report)) ==
              ErrorCode::InvalidArgument &&
          report.diagnostic.code == AssetDiagnosticCode::ReferencedBy && !report.closedPackage &&
          session.Packages().Find(FixedId(EngineProbeId)) != nullptr);
    REQUIRE(session.Delete("/Engine/Probe", AssetDeleteMode::Force, report));
    CHECK(report.closedPackage &&
          report.trashFile.View().StartsWith(session.TrashDirectory(AssetMount::Engine),
                                             StringComparison::CaseSensitive) &&
          FileExists(report.trashFile.View()));
}

// 폴더 만들기(33.12절 3): 디스크에 만들고 색인 폴더 목록에 기록하며 Revision이 오른다. 이미 있으면
// AlreadyExists, 규칙 위반은 InvalidArgument, 닫힌 세션은 InvalidArgument다.
TEST(EditorAssetSession_AddFolder) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SessionScene scene(env, "session-folders", "session-folders-engine");
    REQUIRE(scene.Prepare(env, &sources));
    REQUIRE(scene.Open(env));
    EditorAssetSession& session = scene.session;

    const uint64 before = session.Revision();
    REQUIRE(session.AddFolder("/Game/Props/NewFolder"));
    CHECK(session.Revision() != before);
    CHECK(DirectoryExists(scene.ContentPath("Props/NewFolder").View()));
    Array<const AssetIndexFolder*> folders(env.allocator);
    REQUIRE(session.Service().Index().Folders(AssetMount::Game, folders));
    bool parent = false;
    bool created = false;
    for (const AssetIndexFolder* folder : folders) {
        parent = parent || folder->path.View() == "/Game/Props";
        created = created || folder->path.View() == "/Game/Props/NewFolder";
    }

    CHECK(parent && created);
    CHECK(ErrorOf(session.AddFolder("/Game/Props/NewFolder")) == ErrorCode::AlreadyExists);
    CHECK(ErrorOf(session.AddFolder("/Game/Bad Name")) == ErrorCode::InvalidArgument);
    CHECK(ErrorOf(session.AddFolder("/Game")) == ErrorCode::InvalidArgument);
    session.Close();
    CHECK(ErrorOf(session.AddFolder("/Game/Later")) == ErrorCode::InvalidArgument);
}

// 폴더 지우기(36장 36.3절 11): 빈 폴더 하나를 지우고 RemoveFolder 단계를 남긴다. undo는 다시
// 만들고 redo는 다시 지운다. 묶음 안에서 에셋 삭제 뒤 폴더를 지우면 기록 하나이고 undo가 폴더와
// 에셋을 되살린다. 다시 하기 때 기록이 이미 없으면 성공이다. 아래에 에셋·하위 폴더·에셋이 아닌
// 파일·저장하지 않은 새 패키지가 있으면 AlreadyExists, 기록 없음
// NotFound, 규칙 위반 InvalidPath 진단, 닫힌 세션 InvalidArgument다.
TEST(EditorAssetSession_DeleteFolderUndoRedo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SessionScene scene(env, "session-remove-folder", "session-remove-folder-engine");
    REQUIRE(scene.Prepare(env, &sources));
    REQUIRE(scene.Open(env));
    EditorAssetSession& session = scene.session;
    const editor::AssetOperationHistory& history = session.History();
    AssetOperationReport report(env.allocator);
    REQUIRE(session.AddFolder("/Game/Box/Inner"));
    REQUIRE(session.Move("/Game/Leaf", "/Game/Box/Leaf", report));
    const usize undoBefore = history.UndoCount();

    // 하위 폴더 기록·에셋이 있으면 지우지 않는다.
    CHECK(ErrorOf(session.RemoveFolder("/Game/Box", report)) == ErrorCode::AlreadyExists);
    CHECK(history.UndoCount() == undoBefore && DirectoryExists(scene.ContentPath("Box").View()));

    // 빈 폴더 → undo(다시 만듦) → redo(다시 지움).
    REQUIRE(session.RemoveFolder("/game/box/inner", report));
    CHECK(report.recorded && report.path.View() == "/Game/Box/Inner");
    CHECK(!DirectoryExists(scene.ContentPath("Box/Inner").View()));
    const editor::AssetOperationRecord* top = history.PeekUndo();
    REQUIRE(top != nullptr && top->steps.Size() == 1);
    CHECK(top->steps[0].kind == editor::AssetOperationKind::RemoveFolder &&
          top->steps[0].before.View() == "/Game/Box/Inner" && top->steps[0].after.IsEmpty() &&
          top->steps[0].id.IsNull() && top->steps[0].trashFile.IsEmpty());
    REQUIRE(session.Undo(report));
    CHECK(DirectoryExists(scene.ContentPath("Box/Inner").View()));
    REQUIRE(session.Redo(report));
    CHECK(!DirectoryExists(scene.ContentPath("Box/Inner").View()));

    // 다시 하기 때 기록이 이미 없으면(밖에서 지워 감시가 뺀 것과 같다) 목표가 이뤄져 성공이다.
    REQUIRE(session.Undo(report));
    REQUIRE(
        session.Service().Index().RemoveFolder(platform::PhysicalFileSystem(), "/Game/Box/Inner"));
    REQUIRE(session.Redo(report));
    CHECK(!history.CanRedo() && !report.droppedStep);

    // 하위 폴더 없이 에셋만 든 폴더는 남는다(색인 항목 검사).
    CHECK(ErrorOf(session.RemoveFolder("/Game/Box", report)) == ErrorCode::AlreadyExists);
    CHECK(DirectoryExists(scene.ContentPath("Box").View()) &&
          scene.Entry("/Game/Box/Leaf") != nullptr);

    // 묶음: 에셋 삭제 뒤 폴더 지우기 → 기록 하나 → undo가 폴더·에셋을 되살린다 → redo.
    {
        auto group = session.BeginGroup();
        REQUIRE(group);
        REQUIRE(session.Delete("/Game/Box/Leaf", AssetDeleteMode::Normal, report));
        REQUIRE(session.RemoveFolder("/Game/Box", report));
    }

    CHECK(!DirectoryExists(scene.ContentPath("Box").View()));
    top = history.PeekUndo();
    REQUIRE(top != nullptr && top->steps.Size() == 2);
    CHECK(top->steps[0].kind == editor::AssetOperationKind::Delete &&
          top->steps[1].kind == editor::AssetOperationKind::RemoveFolder &&
          top->steps[1].before.View() == "/Game/Box");
    REQUIRE(session.Undo(report));
    CHECK(DirectoryExists(scene.ContentPath("Box").View()) &&
          scene.Entry("/Game/Box/Leaf") != nullptr);
    REQUIRE(session.Redo(report));
    CHECK(!DirectoryExists(scene.ContentPath("Box").View()) &&
          scene.Entry("/Game/Box/Leaf") == nullptr);

    // 에셋이 아닌 파일이 남은 폴더는 남는다(기록 없음).
    const uint8 notes[] = {'n', 'o', 't', 'e'};
    REQUIRE(session.AddFolder("/Game/Notes"));
    REQUIRE(WriteContentFile(env.allocator, scene.project, "Notes/readme.txt",
                             Span<const uint8>(notes)));
    const usize undoNotes = history.UndoCount();
    CHECK(ErrorOf(session.RemoveFolder("/Game/Notes", report)) == ErrorCode::AlreadyExists);
    CHECK(history.UndoCount() == undoNotes && DirectoryExists(scene.ContentPath("Notes").View()));

    // 색인에 없는 열린 패키지(저장하지 않은 새 패키지)가 든 폴더도 남는다.
    REQUIRE(session.AddFolder("/Game/Pending"));
    auto fresh = ParseLogicalPath(env.allocator, "/Game/Pending/Fresh");
    REQUIRE(fresh);
    REQUIRE(session.Packages().Create(fresh.Value(), GeneratedType<EditableAsset>::Id(),
                                      FixedId(PendingPackageId)));
    CHECK(ErrorOf(session.RemoveFolder("/Game/Pending", report)) == ErrorCode::AlreadyExists &&
          report.id == FixedId(PendingPackageId));
    CHECK(DirectoryExists(scene.ContentPath("Pending").View()));

    // 기록 없음, 마운트 뿌리, 규칙 위반(진단), 닫힌 세션.
    CHECK(ErrorOf(session.RemoveFolder("/Game/Never", report)) == ErrorCode::NotFound);
    CHECK(ErrorOf(session.RemoveFolder("/Game", report)) == ErrorCode::InvalidArgument);
    CHECK(ErrorOf(session.RemoveFolder("/Game/Bad Name", report)) == ErrorCode::InvalidArgument &&
          report.diagnostic.code == AssetDiagnosticCode::InvalidPath);
    session.Close();
    CHECK(ErrorOf(session.RemoveFolder("/Game/Notes", report)) == ErrorCode::InvalidArgument);
}

namespace {

// 새 에셋 init이 대표 객체에 쓰는 값이다.
constexpr int32 CreatedAssetLevel = 7;

Result<void> WriteCreatedAssetLevel(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    ObjectHandle asset, void*) noexcept {
    auto borrowed = registry.ResolveForWrite<EditableAsset>(access, asset);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    value.Value()->level = CreatedAssetLevel;
    return Result<void>::Success();
}

// 닫힌 패키지 id를 열어 대표 EditableAsset의 level을 읽고 다시 닫는다(읽지 못하면 -1).
int32 ReadCreatedAssetLevel(EditorPackageSet& set, AssetId id) noexcept {
    constexpr int32 Unreadable = -1;
    auto package = set.Open(id);
    if (!package) {
        return Unreadable;
    }

    int32 level = Unreadable;
    {
        ObjectRegistry& registry = set.Registry();
        auto representative =
            registry.FindChild(registry.OwnerAccess(), package.Value(), StringView());
        if (representative) {
            auto asset =
                registry.Resolve<EditableAsset>(registry.OwnerAccess(), representative.Value());
            if (asset) {
                auto value = asset.Value().Get();
                if (value) {
                    level = value.Value()->level;
                }
            }
        }
    }

    return set.Close(id) ? level : Unreadable;
}

} // namespace

// CreateAsset(Docs/Design/MaterialEditor 5.8절 끝): init은 쓰기 구간 안에서 dirty 새 패키지의 대표
// 객체를 채우고, 만든 에셋은 저장·닫힘·색인에 오르고 Create 단계 하나를 남긴다. 같은 이름은 복제
// 이름 규칙의 다음 이름이다. init이 실패하면 그 오류이고 새 패키지는 닫혀 파일·색인·기록에 남지
// 않는다. 빈 init은 타입 기본값이다. type 0·`/Engine` 대상은 InvalidArgument다(CreateLevel 회귀는
// EditorAssetSession_CreateLevel).
TEST(EditorAssetSession_CreateAsset) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SessionScene scene(env, "session-create-asset", "session-create-asset-engine");
    REQUIRE(scene.Prepare(env, nullptr));
    REQUIRE(scene.Open(env));
    EditorAssetSession& session = scene.session;
    EditorPackageSet& set = session.Packages();
    AssetOperationReport report(env.allocator);
    const TypeId type = GeneratedType<EditableAsset>::Id();

    usize calls = 0;
    bool sawDirty = false;
    const auto init = editor::AssetCreateInitializer::CreateLambda(
        [&calls, &sawDirty](const editor::AssetCreateInitArgs& args) noexcept {
            ++calls;
            const EditorPackageInfo* info = args.packages.Find(args.asset);
            sawDirty = info != nullptr && info->dirty && !args.object.IsNull();
            return args.packages.WriteSaveFields(args.asset, &WriteCreatedAssetLevel, nullptr);
        });

    REQUIRE(session.CreateAsset("/Game/Created/Thing", type, init, report));
    CHECK(report.path.View() == "/Game/Created/Thing" && !report.id.IsNull());
    CHECK(calls == 1 && sawDirty);
    CHECK(report.recorded && set.Find(report.id) == nullptr);
    CHECK(scene.Entry("/Game/Created/Thing") != nullptr);
    CHECK(ReadCreatedAssetLevel(set, report.id) == CreatedAssetLevel);
    const AssetId first = report.id;

    // 같은 이름은 복제 이름 규칙의 다음 이름이다.
    REQUIRE(session.CreateAsset("/Game/Created/Thing", type, init, report));
    CHECK(report.path.View() == "/Game/Created/Thing1" && report.id != first);
    const auto* top = session.History().PeekUndo();
    REQUIRE(top != nullptr && top->steps.Size() == 1);
    CHECK(top->steps[0].kind == editor::AssetOperationKind::Create &&
          top->steps[0].after.View() == "/Game/Created/Thing1");

    // Exact는 쓰는 경로를 거부하고 기록하지 않는다.
    CHECK(
        session
            .CreateAsset("/Game/Created/Thing", type, init, report, editor::AssetNameChoice::Exact)
            .Error() == ErrorCode::AlreadyExists);
    CHECK(report.diagnostic.code == AssetDiagnosticCode::DuplicatePath);
    CHECK(calls == 2 && session.History().PeekUndo() == top);

    // init 실패는 그 오류이고 아무것도 남지 않는다.
    const usize openCount = set.Count();
    const auto broken = editor::AssetCreateInitializer::CreateLambda(
        [](const editor::AssetCreateInitArgs&) noexcept {
            return Result<void>::Failure(ErrorCode::CorruptData);
        });
    CHECK(session.CreateAsset("/Game/Created/Broken", type, broken, report).Error() ==
          ErrorCode::CorruptData);
    CHECK(set.Count() == openCount && scene.Entry("/Game/Created/Broken") == nullptr);
    CHECK(!FileExists(scene.ContentPath("Created/Broken.rasset").View()));
    CHECK(session.History().PeekUndo() == top);

    // 빈 init은 타입 기본값이다.
    REQUIRE(
        session.CreateAsset("/Game/Created/Plain", type, editor::AssetCreateInitializer{}, report));
    CHECK(ReadCreatedAssetLevel(set, report.id) == 0);

    CHECK(session.CreateAsset("/Game/Created/None", TypeId{}, init, report).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(session.CreateAsset("/Engine/Created/Thing", type, init, report).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(calls == 2);
}

namespace {

// 만들기가 부른 hook의 기록이다(시험 하나가 한 번에 쓴다).
struct CreateHookCalls {
    int32 rebuildLevel = -1;
    int32 normalizeLevel = -1;
    bool isNew = false;
    bool failNormalize = false;
};

CreateHookCalls createHookCalls;

// 대표 객체의 level을 added만큼 올리고 전의 값을 준다. 쓰지 못하면 -1이다.
int32 RaiseCreatedLevel(const AssetTypeHookContext& context, int32 added) noexcept {
    auto borrowed = context.registry.ResolveForWrite<EditableAsset>(context.access, context.object);
    auto value =
        borrowed ? borrowed.Value().Get() : Result<EditableAsset*>::Failure(borrowed.Error());
    if (!value) {
        return -1;
    }

    const int32 before = value.Value()->level;
    value.Value()->level += added;
    return before;
}

Result<void> RebuildCreated(const AssetTypeHookContext& context, Span<const StringView>,
                            AssetSourceRebuildSink& sink) noexcept {
    // 다시 여는 것은 세지 않는다.
    if (sink.Cause() != AssetSourceRebuildCause::New) {
        return Result<void>::Success();
    }

    createHookCalls.isNew = true;
    createHookCalls.rebuildLevel = RaiseCreatedLevel(context, 10);
    return Result<void>::Success();
}

Result<void> NormalizeCreated(const AssetTypeHookContext& context,
                              Span<const StringView>) noexcept {
    createHookCalls.normalizeLevel = RaiseCreatedLevel(context, 100);
    return createHookCalls.failNormalize ? Result<void>::Failure(ErrorCode::CorruptData)
                                         : Result<void>::Success();
}

} // namespace

// 만들기는 init 다음에 원본 재구성(까닭 New)과 정규화를 차례로 부르고 그 값을 저장한다. hook이
// 실패하면 그 오류이고 새 에셋은 남지 않는다.
TEST(EditorAssetSession_CreateAssetRunsTypeHooks) {
    createHookCalls = CreateHookCalls{};
    AssetEnv env;
    REQUIRE(env.Ready());
    SessionScene scene(env, "session-create-hooks", "session-create-hooks-engine");
    REQUIRE(scene.Prepare(env, nullptr));
    AssetTypeHooks hooks;
    hooks.rebuildSource = &RebuildCreated;
    hooks.normalizeSettings = &NormalizeCreated;
    const TypeId type = GeneratedType<EditableAsset>::Id();
    auto registration = scene.hooks.Register(type, hooks);
    REQUIRE(registration);
    REQUIRE(scene.Open(env));
    EditorAssetSession& session = scene.session;
    AssetOperationReport report(env.allocator);
    const auto init = editor::AssetCreateInitializer::CreateLambda(
        [](const editor::AssetCreateInitArgs& args) noexcept {
            return args.packages.WriteSaveFields(args.asset, &WriteCreatedAssetLevel, nullptr);
        });
    REQUIRE(session.CreateAsset("/Game/Created/Hooked", type, init, report));
    CHECK(createHookCalls.isNew && createHookCalls.rebuildLevel == CreatedAssetLevel);
    CHECK(createHookCalls.normalizeLevel == CreatedAssetLevel + 10);
    CHECK(ReadCreatedAssetLevel(session.Packages(), report.id) == CreatedAssetLevel + 110);

    createHookCalls.failNormalize = true;
    const usize openCount = session.Packages().Count();
    CHECK(session.CreateAsset("/Game/Created/Refused", type, init, report).Error() ==
          ErrorCode::CorruptData);
    CHECK(session.Packages().Count() == openCount);
    CHECK(scene.Entry("/Game/Created/Refused") == nullptr);
    CHECK(!FileExists(scene.ContentPath("Created/Refused.rasset").View()));
}

// 숫자로만 된 이름은 복제 이름 규칙이 `_2`를 붙인다. 사용자가 고른 경로(Exact)는 그대로 쓴다.
TEST(EditorAssetSession_CreateAssetExactNumericName) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SessionScene scene(env, "session-exact-name", "session-exact-name-engine");
    REQUIRE(scene.Prepare(env, nullptr));
    REQUIRE(scene.Open(env));
    EditorAssetSession& session = scene.session;
    AssetOperationReport report(env.allocator);
    const TypeId type = GeneratedType<EditableAsset>::Id();
    const editor::AssetCreateInitializer empty;
    REQUIRE(session.CreateAsset("/Game/2024", type, empty, report));
    CHECK(report.path.View() == "/Game/2024_2");
    REQUIRE(session.CreateAsset("/Game/2024", type, empty, report, editor::AssetNameChoice::Exact));
    CHECK(report.path.View() == "/Game/2024");
    CHECK((&session.Types() == &env.types && &session.Names() == &env.names));
}

// CreateAssetFrom(Docs/Design/Terrain 8.10.4절): 사본은 원본의 값에서 시작하고, init이 고치고,
// 저장·닫힘이고, 기록은 Create 단계 하나다. 닫혀 있던 원본은 닫힌 채다. init이 실패하면 사본이 남지
// 않는다.
TEST(EditorAssetSession_CreateAssetFrom) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SessionScene scene(env, "session-create-from", "session-create-from-engine");
    REQUIRE(scene.Prepare(env, nullptr));
    REQUIRE(scene.Open(env));
    EditorAssetSession& session = scene.session;
    EditorPackageSet& set = session.Packages();
    AssetOperationReport report(env.allocator);
    const auto fill = editor::AssetCreateInitializer::CreateLambda(
        [](const editor::AssetCreateInitArgs& args) noexcept {
            return args.packages.WriteSaveFields(args.asset, &WriteCreatedAssetLevel, nullptr);
        });
    REQUIRE(session.CreateAsset("/Game/Created/Source", GeneratedType<EditableAsset>::Id(), fill,
                                report));
    const AssetId source = report.id;

    // 원본의 값이 그대로 보인 뒤에 init이 고친다.
    int32 copiedLevel = 0;
    bool isDirty = false;
    const auto raise = editor::AssetCreateInitializer::CreateLambda(
        [&](const editor::AssetCreateInitArgs& args) noexcept -> Result<void> {
            const EditorPackageInfo* info = args.packages.Find(args.asset);
            isDirty = info != nullptr && info->dirty;
            ObjectRegistry& registry = args.packages.Registry();
            auto borrowed =
                registry.ResolveForWrite<EditableAsset>(registry.OwnerAccess(), args.object);
            auto value = borrowed ? borrowed.Value().Get()
                                  : Result<EditableAsset*>::Failure(borrowed.Error());
            if (!value) {
                return Result<void>::Failure(value.Error());
            }

            copiedLevel = value.Value()->level;
            value.Value()->level = copiedLevel + 1;
            return Result<void>::Success();
        });
    const usize openCount = set.Count();
    REQUIRE(session.CreateAssetFrom("/Game/Created/Source", "/Game/Other/Copy", raise, report));
    CHECK(report.path.View() == "/Game/Other/Copy" && report.id != source);
    CHECK(isDirty && copiedLevel == CreatedAssetLevel && report.recorded);
    CHECK(set.Count() == openCount);
    CHECK(ReadCreatedAssetLevel(set, report.id) == CreatedAssetLevel + 1);
    CHECK(ReadCreatedAssetLevel(set, source) == CreatedAssetLevel);
    const auto* top = session.History().PeekUndo();
    REQUIRE(top != nullptr && top->steps.Size() == 1);
    CHECK(top->steps[0].kind == editor::AssetOperationKind::Create &&
          top->steps[0].after.View() == "/Game/Other/Copy");

    // 이름이 있으면 복제 이름 규칙의 다음 이름이다. 빈 init은 사본 그대로다.
    REQUIRE(session.CreateAssetFrom("/Game/Created/Source", "/Game/Other/Copy",
                                    editor::AssetCreateInitializer{}, report));
    CHECK(report.path.View() == "/Game/Other/Copy1");
    CHECK(ReadCreatedAssetLevel(set, report.id) == CreatedAssetLevel);

    // Exact는 경로 그대로 만들고, 쓰는 경로를 거부한다. 숫자뿐인 이름도 바꾸지 않는다.
    REQUIRE(session.CreateAssetFrom("/Game/Created/Source", "/Game/Other/2024",
                                    editor::AssetCreateInitializer{}, report,
                                    editor::AssetNameChoice::Exact));
    CHECK(report.path.View() == "/Game/Other/2024");
    CHECK(session
              .CreateAssetFrom("/Game/Created/Source", "/Game/Other/2024",
                               editor::AssetCreateInitializer{}, report,
                               editor::AssetNameChoice::Exact)
              .Error() == ErrorCode::AlreadyExists);
    CHECK(report.diagnostic.code == AssetDiagnosticCode::DuplicatePath);

    // init 실패는 그 오류이고 사본과 기록이 남지 않는다.
    top = session.History().PeekUndo();
    const auto broken = editor::AssetCreateInitializer::CreateLambda(
        [](const editor::AssetCreateInitArgs&) noexcept {
            return Result<void>::Failure(ErrorCode::CorruptData);
        });
    CHECK(session.CreateAssetFrom("/Game/Created/Source", "/Game/Other/Broken", broken, report)
              .Error() == ErrorCode::CorruptData);
    CHECK(set.Count() == openCount && scene.Entry("/Game/Other/Broken") == nullptr);
    CHECK(!FileExists(scene.ContentPath("Other/Broken.rasset").View()));
    CHECK(session.History().PeekUndo() == top && report.id.IsNull());

    CHECK(session.CreateAssetFrom("/Game/Created/Missing", "/Game/Other/A", fill, report).Error() ==
          ErrorCode::NotFound);
    CHECK(
        session.CreateAssetFrom("/Game/Created/Source", "/Engine/Other/A", fill, report).Error() ==
        ErrorCode::InvalidArgument);

    // 되돌리기 한 번에 사본이 없어진다.
    REQUIRE(session.Undo(report));
    CHECK(scene.Entry("/Game/Other/Copy1") == nullptr &&
          scene.Entry("/Game/Other/Copy") != nullptr);
}

} // namespace editor_asset_session_tests_file

#endif
