#include "../../../Runtime/AssetRuntime/Tests/AssetFixtureValues.h"
#include "AssetDatabaseTestSupport.h"
#include "AssetIndexCompare.h"
#include "EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetService.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/DuplicatedTextId.h>
#include <AssetRuntime/PackageReader.h>
#include <Core/Time/DateTime.h>
#include <TestSupport/NFailAllocator.h>

// 제자리 문구 id 재발급 집합 연산·서비스 시험이다(Docs/Design/Localization/07-TranslationFiles/
// 07.03-TextSync.ko.md "LZ5c3e2b1 구현 규칙" e2b1c — text-fix-ids `--apply`): 닫힌 패키지를 열어
// 고른 id만 DeriveDuplicatedTextId(자기 id, 옛 id)로 바꿔 같은 경로에 쓰고, 교체 직전에 이번에 연
// 패키지를 닫는다(다시 열면 새 id, AssetId·다른 문구·클래스 문구 그대로, 색인은 디스크와 같다,
// 호출 전에 열려 있던 패키지는 열린 채). 열린 패키지 Busy, 고른 id가 없음 NotFound, 경로의 id가
// expected와 다름 WrongContext, 같은 id 파일 둘 DuplicateAssetId, 목록·잠금 InvalidArgument,
// 읽기 전용·hook·IO·할당 실패는 파일·색인을 바꾸지 않고 이번에 연 패키지를 닫는다. `/Engine`
// 패키지도 엔진 쓰기 잠금 아래에서 고친다.
using namespace rocks;
namespace asset_text_reissue_tests_file {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;

namespace {

constexpr StringView TextyFile = "Content/Texty.rasset";
constexpr StringView TextyPath = "/Game/Texty";
constexpr StringView SideFile = "Content/Side.rasset";
constexpr StringView NewerFile = "Content/Newer.rasset";
constexpr StringView NewerPath = "/Game/Newer";
constexpr StringView TwinFile = "Content/TextyTwin.rasset";
constexpr StringView EngineTextyFile = "Engine/Content/EngineTexty.rasset";
constexpr StringView EngineTextyPath = "/Engine/EngineTexty";
constexpr uint64 TextyId = 0xf50;
constexpr uint64 OtherTextyId = 0xf51;
constexpr uint64 SideId = 0xf52;
constexpr uint64 NewerId = 0xf53;
constexpr uint64 EngineTextyId = 0xf54;
constexpr TextId TitleId{0xf50, 1};
constexpr TextId LineId{0xf50, 2};
constexpr uint64 TitleRevision = 4;
constexpr uint64 LineRevision = 5;

PackageReadOptions ReissueReadOptions() noexcept {
    PackageReadOptions options;
    options.expectedKind = PackageKind::Editor;
    options.engineVersion = TestEngineVersion;
    return options;
}

int64 ReissueStartTicks() noexcept {
    auto parsed = TryParseIso8601("2026-12-18T00:00:00Z");
    CHECK(parsed);
    return parsed ? parsed.Value().Ticks() : 0;
}

// hook이 재발급을 거부한다(진단 None — 파일 그대로).
Result<void> RefuseReissue(const AssetTypeHookContext&, Span<const Guid>,
                           AssetDuplicateSink&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

// 재발급 장면이다(루트는 디스크 임시 디렉터리 — 잠금, 엔진 디렉터리는 그 아래 `Engine`, 파일은
// 메모리 파일 시스템): Content에 Texty(DuplicableAsset — title·titleCopy는 TitleId, lines는
// LineId)·Side(같은 꼴, 호출 전에 열어 두는 무관한 패키지)·Newer(모르는 커스텀 버전 — 읽기 전용),
// 엔진 Content에 EngineTexty.
struct ReissueScene {
    ReissueScene(AssetEnv& env, const char* tag) noexcept
        : root(tag), engineRoot(env.allocator), layout(env.allocator),
          files(env.allocator, Initialized(layout, root, engineRoot)),
          hooks(env.allocator, env.types), clock(ReissueStartTicks()) {
        PackageWriteOptions newer = EditorOptions();
        newer.customVersions = UnknownCustomVersions;
        ready = root.made && !layout.Root().IsEmpty() && files.Ready() &&
                files.AddDirectory("Content") && files.AddDirectory("Config") &&
                files.AddDirectory("Engine") && files.AddDirectory("Engine/Content") &&
                files.AddDirectory("Engine/Config") &&
                PutTexty(env, TextyFile, TextyId, EditorOptions()) &&
                PutTexty(env, SideFile, SideId, EditorOptions()) &&
                PutTexty(env, NewerFile, NewerId, newer) &&
                PutTexty(env, EngineTextyFile, EngineTextyId, EditorOptions()) &&
                static_cast<bool>(lock.Acquire(layout, 0));
    }

    static StringView Initialized(ProjectLayout& layout, const TempProject& project,
                                  String& engine) noexcept {
        if (!engine.TryAssign(project.Root()) || !engine.TryAppend("/Engine") ||
            !layout.Initialize(project.Root(), engine.View())) {
            return project.Root();
        }

        return layout.Root();
    }

    bool PutTexty(AssetEnv& env, StringView file, uint64 id,
                  const PackageWriteOptions& options) noexcept {
        RootRef<Package> package;
        const ObjectHandle asset =
            MakeAsset<asset_fixture::DuplicableAsset>(*env.source, id, package);
        auto* value =
            asset.IsNull() ? nullptr : Pointer<asset_fixture::DuplicableAsset>(*env.source, asset);
        if (value == nullptr) {
            return false;
        }

        auto title = Text::Localized(TitleId, TitleRevision, "Title");
        auto titleCopy = Text::Localized(TitleId, TitleRevision, "Title");
        auto line = Text::Localized(LineId, LineRevision, "Line");
        if (!title || !titleCopy || !line) {
            return false;
        }

        value->title = Move(title.Value());
        value->titleCopy = Move(titleCopy.Value());
        if (!value->lines.TryPushBack(Move(line.Value()))) {
            return false;
        }

        const Array<uint8> bytes = Write(env.allocator, *env.source, package.Handle(), options);
        return !bytes.IsEmpty() && files.AddFile(file, bytes.View());
    }

    AssetServiceConfig Config(AssetEnv& env) noexcept {
        AssetServiceConfig config;
        config.packages.types = &env.types;
        config.packages.files = &files;
        config.packages.hooks = &hooks;
        config.packages.read.engineVersion = TestEngineVersion;
        config.packages.registryContext = ContextId{0x52454953ull, 1};
        config.packages.registryOptions.names = &env.names;
        config.packages.engineWriteWaitMilliseconds = 0;
        config.clock = &clock;
        return config;
    }

    bool Put(StringView relative, Span<const uint8> bytes) noexcept {
        files.Remove(relative);
        return files.AddFile(relative, bytes);
    }

    // file byte의 사본이다(바뀌지 않았는지 대조).
    Array<uint8> Snapshot(AssetEnv& env, StringView file) const noexcept {
        Array<uint8> copy(env.allocator);
        CHECK(copy.TryAppend(files.Bytes(file)));
        return copy;
    }

    bool Is(StringView file, Span<const uint8> before) const noexcept {
        const Span<const uint8> now = files.Bytes(file);
        if (now.Size() != before.Size()) {
            return false;
        }

        for (usize index = 0; index < now.Size(); ++index) {
            if (now[index] != before[index]) {
                return false;
            }
        }

        return true;
    }

    // 색인이 새로 찾은 것과 같다.
    bool Matches(AssetEnv& env, const AssetIndex& index) noexcept {
        AssetIndex fresh(env.allocator, layout);
        return fresh.Rebuild(files, ReissueReadOptions()) && SameIndex(fresh, index);
    }

    // 임시 파일("*.tmp")이 남지 않았다.
    bool NoTemp() const noexcept {
        for (usize index = 0; index < files.NodeCount(); ++index) {
            if (files.NodeName(index).EndsWith(".tmp", StringComparison::CaseSensitive)) {
                return false;
            }
        }

        return true;
    }

    TempProject root;
    String engineRoot;
    ProjectLayout layout;
    MemoryFileSystem files;
    AssetTypeHookTable hooks;
    ManualAssetClock clock;
    AssetDatabaseLock lock;
    bool ready = false;
};

TextId ReissuedIdOf(const Text& text) noexcept {
    TextPersistentView view;
    return text.TryGetPersistentForm(view) && view.form == TextPersistentForm::Localized ? view.id
                                                                                         : TextId{};
}

// id 패키지를 열고 대표 에셋을 준다(실패하면 null).
const asset_fixture::DuplicableAsset* OpenTexty(AssetService& service, AssetId id) noexcept {
    EditorPackageSet& set = service.Packages();
    auto package = set.Open(id);
    if (!package) {
        return nullptr;
    }

    auto representative = set.Registry().FindChild(set.Access(), package.Value(), "");
    return representative
               ? Pointer<asset_fixture::DuplicableAsset>(set.Registry(), representative.Value())
               : nullptr;
}

// 클래스 기본값 배열(classLines)을 어떻게 볼지다. DuplicableAsset 생성자는 기본값 할당이 실패하면
// 알릴 길이 없어 빈 배열로 둔다(fixture 관례 — TestAssets.h). 할당 실패 sweep에서 그 실패를 삼킨
// 인스턴스를 다시 저장하면 빈 배열이 그대로 남는다(재발급과 무관한 fixture 한계).
enum class ClassLines : uint8 {
    Default,
    MayBeEmptiedByFixture,
};

// id 패키지를 열어 고른 TitleId 자리만 새 id이고 나머지 문구가 그대로인지 조건마다 보고 닫는다.
void CheckReissuedOnlyTitle(AssetService& service, AssetId id, ClassLines classLines) noexcept {
    const asset_fixture::DuplicableAsset* texty = OpenTexty(service, id);
    REQUIRE(texty != nullptr);
    const TextId fresh = DeriveDuplicatedTextId(id, TitleId);
    CHECK(ReissuedIdOf(texty->title) == fresh);
    CHECK(ReissuedIdOf(texty->titleCopy) == fresh);
    TextPersistentView view;
    CHECK(texty->title.TryGetPersistentForm(view) && view.source == StringView("Title") &&
          view.sourceRevision == TitleRevision);
    CHECK(texty->lines.Size() == 1 && ReissuedIdOf(texty->lines[0]) == LineId);
    CHECK(ReissuedIdOf(texty->classTitle) == asset_fixture::DuplicableClassTitleId);
    if (classLines == ClassLines::Default || !texty->classLines.IsEmpty()) {
        CHECK(texty->classLines.Size() == 1 &&
              ReissuedIdOf(texty->classLines[0]) == asset_fixture::DuplicableClassLineId);
    }

    CHECK(service.Packages().Close(id));
}

} // namespace

// 닫힌 패키지: 고른 id(title·titleCopy가 나눠 씀)만 같은 새 id이고 원문·revision·AssetId·다른
// 문구·클래스 문구는 그대로다. 쓴 뒤 패키지는 닫혀 있고(호출 전에 연 Side는 열린 채) 색인은
// 디스크와 같다. 같은 id를 다시 고르면 이제 없으므로 NotFound이고 파일·색인 그대로, 임시 파일이
// 남지 않는다.
TEST(AssetTextReissue_ReissuesChosenIdsInPlace) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ReissueScene scene(env, "text-reissue");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    REQUIRE(OpenTexty(service, FixedId(SideId)) != nullptr);
    const Array<uint8> side = scene.Snapshot(env, SideFile);

    const Guid chosen[] = {TitleId};
    Array<EditorWarning> warnings(env.allocator);
    AssetDiagnostic failure;
    REQUIRE(service.ReissueTextIds(scene.lock, TextyPath, FixedId(TextyId),
                                   Span<const Guid>(chosen), &warnings, &failure));
    CHECK(service.Packages().Find(FixedId(TextyId)) == nullptr);
    CHECK(service.Packages().Count() == 1 && service.Packages().Find(FixedId(SideId)) != nullptr);
    CHECK(scene.Is(SideFile, side.View()) && scene.NoTemp());
    auto read = ReadPackage(env.allocator, scene.files.Bytes(TextyFile), ReissueReadOptions());
    REQUIRE(read);
    CHECK(read.Value().header.assetId == FixedId(TextyId));
    CHECK(scene.Matches(env, service.Index()));
    CheckReissuedOnlyTitle(service, FixedId(TextyId), ClassLines::Default);

    const Array<uint8> before = scene.Snapshot(env, TextyFile);
    AssetDiagnostic missing;
    auto again = service.ReissueTextIds(scene.lock, TextyPath, FixedId(TextyId),
                                        Span<const Guid>(chosen), nullptr, &missing);
    REQUIRE(!again);
    CHECK(again.Error() == ErrorCode::NotFound);
    CHECK(missing.asset == FixedId(TextyId));
    CHECK(scene.Is(TextyFile, before.View()) && scene.NoTemp() &&
          scene.Matches(env, service.Index()));
    CHECK(service.Packages().Find(FixedId(TextyId)) == nullptr &&
          service.Packages().Find(FixedId(SideId)) != nullptr);
}

// 거부(파일 그대로): 열린 패키지 Busy(메모리 값이 옛 id다), 경로의 id가 expected와 다름
// WrongContext(asset = 찾은 id, related = expected), 없는 경로 NotFound, 빈·정렬 안 된·null 목록과
// 이 프로젝트의 잠금이 아님 InvalidArgument. 같은 id 파일 둘이면 열기가 DuplicateAssetId /
// AlreadyExists로 거부한다(어느 파일도 쓰지 않고 연 패키지가 없다).
TEST(AssetTextReissue_RejectsWithoutWriting) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ReissueScene scene(env, "text-reissue-reject");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    const Array<uint8> before = scene.Snapshot(env, TextyFile);
    const Guid chosen[] = {TitleId};
    const auto rejects = [&](StringView path, AssetId expected, Span<const Guid> ids,
                             const AssetDatabaseLock& lock, ErrorCode error) noexcept {
        AssetDiagnostic failure;
        auto result = service.ReissueTextIds(lock, path, expected, ids, nullptr, &failure);
        return !result && result.Error() == error && failure.error == error &&
               scene.Is(TextyFile, before.View());
    };

    // 열린 패키지는 쓰지 않는다(열린 채 남는다).
    REQUIRE(OpenTexty(service, FixedId(TextyId)) != nullptr);
    CHECK(rejects(TextyPath, FixedId(TextyId), Span<const Guid>(chosen), scene.lock,
                  ErrorCode::Busy));
    CHECK(service.Packages().Find(FixedId(TextyId)) != nullptr);
    REQUIRE(service.Packages().Close(FixedId(TextyId)));

    {
        AssetDiagnostic failure;
        auto wrong = service.ReissueTextIds(scene.lock, TextyPath, FixedId(OtherTextyId),
                                            Span<const Guid>(chosen), nullptr, &failure);
        REQUIRE(!wrong);
        CHECK(wrong.Error() == ErrorCode::WrongContext);
        CHECK(failure.asset == FixedId(TextyId) && failure.related == FixedId(OtherTextyId));
        CHECK(scene.Is(TextyFile, before.View()));
    }

    CHECK(rejects("/Game/Nope", FixedId(TextyId), Span<const Guid>(chosen), scene.lock,
                  ErrorCode::NotFound));
    CHECK(rejects(TextyPath, FixedId(TextyId), Span<const Guid>(), scene.lock,
                  ErrorCode::InvalidArgument));
    Guid unsorted[] = {TitleId, LineId};
    if (GuidLess(unsorted[0], unsorted[1])) {
        const Guid held = unsorted[0];
        unsorted[0] = unsorted[1];
        unsorted[1] = held;
    }

    CHECK(rejects(TextyPath, FixedId(TextyId), Span<const Guid>(unsorted), scene.lock,
                  ErrorCode::InvalidArgument));
    const Guid withNull[] = {Guid{}};
    CHECK(rejects(TextyPath, FixedId(TextyId), Span<const Guid>(withNull), scene.lock,
                  ErrorCode::InvalidArgument));
    AssetDatabaseLock other;
    CHECK(rejects(TextyPath, FixedId(TextyId), Span<const Guid>(chosen), other,
                  ErrorCode::InvalidArgument));
    CHECK(service.Packages().Find(FixedId(TextyId)) == nullptr);

    // 같은 id 파일 둘(Texty를 다른 경로로 복사): 경로로 찾아도 열기가 거부한다.
    REQUIRE(scene.files.AddFile(TwinFile, before.View()));
    AssetService twins(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(twins.Initialize());
    AssetDiagnostic failure;
    auto duplicated = twins.ReissueTextIds(scene.lock, TextyPath, FixedId(TextyId),
                                           Span<const Guid>(chosen), nullptr, &failure);
    REQUIRE(!duplicated);
    CHECK(duplicated.Error() == ErrorCode::AlreadyExists &&
          failure.code == AssetDiagnosticCode::DuplicateAssetId);
    CHECK(scene.Is(TextyFile, before.View()) && scene.Is(TwinFile, before.View()) &&
          scene.NoTemp() && twins.Packages().Count() == 0);
}

// 열기 뒤 실패(파일·색인 그대로, 임시 파일 없음, 이번에 연 패키지는 닫히고 호출 전에 연 Side는
// 열린 채): 읽기 전용 NewerVersion / Unsupported, hook 거부(Unsupported — 진단 None), 경고 자리
// 할당 실패 OutOfMemory, 임시 파일 만들기·쓰기·flush·close·교체 IO 실패. 실패 뒤 같은 호출은
// 성공한다(남은 상태가 없다).
TEST(AssetTextReissue_FailuresKeepFile) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ReissueScene scene(env, "text-reissue-failures");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    REQUIRE(OpenTexty(service, FixedId(SideId)) != nullptr);
    const Array<uint8> texty = scene.Snapshot(env, TextyFile);
    const Array<uint8> newer = scene.Snapshot(env, NewerFile);
    const Guid chosen[] = {TitleId};
    auto unchanged = [&]() noexcept {
        return scene.Is(TextyFile, texty.View()) && scene.Is(NewerFile, newer.View()) &&
               scene.NoTemp() && scene.Matches(env, service.Index()) &&
               service.Packages().Count() == 1 &&
               service.Packages().Find(FixedId(SideId)) != nullptr;
    };

    {
        AssetDiagnostic failure;
        auto readOnly = service.ReissueTextIds(scene.lock, NewerPath, FixedId(NewerId),
                                               Span<const Guid>(chosen), nullptr, &failure);
        CHECK(!readOnly && readOnly.Error() == ErrorCode::Unsupported &&
              failure.code == AssetDiagnosticCode::NewerVersion &&
              failure.asset == FixedId(NewerId) && unchanged());
    }

    {
        AssetTypeHooks refuse;
        refuse.reissueTexts = &RefuseReissue;
        auto registration = scene.hooks.Register(IdOf<asset_fixture::DuplicableAsset>(), refuse);
        REQUIRE(registration);
        AssetDiagnostic failure;
        auto refused = service.ReissueTextIds(scene.lock, TextyPath, FixedId(TextyId),
                                              Span<const Guid>(chosen), nullptr, &failure);
        CHECK(!refused && refused.Error() == ErrorCode::Unsupported &&
              failure.code == AssetDiagnosticCode::None && failure.asset == FixedId(TextyId) &&
              unchanged());
    }

    {
        test::NFailAllocator warningAllocator(env.allocator);
        Array<EditorWarning> failingWarnings(warningAllocator);
        warningAllocator.FailOnAttempt(1);
        auto noRoom = service.ReissueTextIds(scene.lock, TextyPath, FixedId(TextyId),
                                             Span<const Guid>(chosen), &failingWarnings, nullptr);
        warningAllocator.DisableFailure();
        CHECK(!noRoom && noRoom.Error() == ErrorCode::OutOfMemory && unchanged());
    }

    auto ioFails = [&](auto inject, auto clear) noexcept {
        inject();
        AssetDiagnostic failure;
        auto reissued = service.ReissueTextIds(scene.lock, TextyPath, FixedId(TextyId),
                                               Span<const Guid>(chosen), nullptr, &failure);
        clear();
        return !reissued && failure.code == AssetDiagnosticCode::None &&
               failure.asset == FixedId(TextyId) && unchanged();
    };
    CHECK(ioFails([&]() noexcept { scene.files.faults.create = MemoryError; },
                  [&]() noexcept { scene.files.faults.create = {}; }));
    CHECK(
        ioFails([&]() noexcept { scene.files.faults.failWriteCall = scene.files.WriteCalls() + 1; },
                [&]() noexcept { scene.files.faults.failWriteCall = 0; }));
    CHECK(ioFails([&]() noexcept { scene.files.faults.flush = MemoryError; },
                  [&]() noexcept { scene.files.faults.flush = {}; }));
    CHECK(ioFails([&]() noexcept { scene.files.faults.close = MemoryError; },
                  [&]() noexcept { scene.files.faults.close = {}; }));
    CHECK(ioFails([&]() noexcept { scene.files.faults.replace = MemoryBusy; },
                  [&]() noexcept { scene.files.faults.replace = {}; }));

    REQUIRE(service.ReissueTextIds(scene.lock, TextyPath, FixedId(TextyId),
                                   Span<const Guid>(chosen), nullptr, nullptr));
    CHECK(scene.Matches(env, service.Index()) && scene.NoTemp());
    CheckReissuedOnlyTitle(service, FixedId(TextyId), ClassLines::Default);
}

// 할당 실패: 모든 할당 지점에서 OutOfMemory이고 파일·색인 그대로, 경고 없음, 이번에 연 패키지는
// 닫히고 먼저 연 Side는 열린 채다(교체 직전 닫기의 할당도 실패 지점이다). 할당 실패를 삼킨 성공
// (GC 테이블, fixture 생성자의 빈 기본값 — ClassLines)은 완전한 성공이어야 한다(다시 열면 고른
// 자리만 새 id이고 나머지 문구 그대로 — 생성자가 비운 클래스 기본값 배열만 예외).
TEST(AssetTextReissue_AllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ReissueScene scene(env, "text-reissue-oom");
    REQUIRE(scene.ready);
    const Array<uint8> original = scene.Snapshot(env, TextyFile);
    const Guid chosen[] = {TitleId};
    TaggedFailAllocator failing(env.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        AssetService service(failing, scene.layout, scene.Config(env));
        REQUIRE(service.Initialize());
        REQUIRE(OpenTexty(service, FixedId(SideId)) != nullptr);
        Array<EditorWarning> warnings(env.allocator);
        failing.FailOnAttempt(attempt);
        auto reissued = service.ReissueTextIds(scene.lock, TextyPath, FixedId(TextyId),
                                               Span<const Guid>(chosen), &warnings, nullptr);
        const bool failed = failing.Failed();
        const uint32 tag = failing.FailedTag();
        failing.DisableFailure();
        if (reissued) {
            CHECK(!scene.Is(TextyFile, original.View()));
            CHECK(scene.NoTemp());
            CHECK(scene.Matches(env, service.Index()));
            CHECK(service.Packages().Count() == 1);
            CHECK(service.Packages().Find(FixedId(SideId)) != nullptr);
            // GC 테이블 밖의 삼킨 실패는 fixture 생성자의 빈 기본값뿐이다(ClassLines).
            CheckReissuedOnlyTitle(service, FixedId(TextyId),
                                   failed && tag != GcReferenceTableTag
                                       ? ClassLines::MayBeEmptiedByFixture
                                       : ClassLines::Default);
            if (!failed) {
                break;
            }

            REQUIRE(scene.Put(TextyFile, original.View()));
            continue;
        }

        CHECK(failed && reissued.Error() == ErrorCode::OutOfMemory && warnings.IsEmpty());
        CHECK(scene.Is(TextyFile, original.View()) && scene.NoTemp() &&
              scene.Matches(env, service.Index()) &&
              service.Packages().Find(FixedId(TextyId)) == nullptr &&
              service.Packages().Count() == 1 &&
              service.Packages().Find(FixedId(SideId)) != nullptr);
        ++failures;
    }

    CHECK(failures > 0);
}

// `/Engine` 패키지(AssetId가 그대로라 FixDuplicateId와 달리 받는다): 다른 쪽이 엔진 쓰기 잠금을
// 쥐면 Busy(파일 그대로, 연 패키지 닫힘)이고, 풀리면 고친다(`/Game` Texty는 그대로).
TEST(AssetTextReissue_EngineMount) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ReissueScene scene(env, "text-reissue-engine");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    const Array<uint8> engineTexty = scene.Snapshot(env, EngineTextyFile);
    const Array<uint8> texty = scene.Snapshot(env, TextyFile);
    const Guid chosen[] = {TitleId};

    AssetDatabaseLock other;
    REQUIRE(other.AcquireEngine(scene.layout, 0));
    AssetDiagnostic failure;
    auto busy = service.ReissueTextIds(scene.lock, EngineTextyPath, FixedId(EngineTextyId),
                                       Span<const Guid>(chosen), nullptr, &failure);
    CHECK(!busy && busy.Error() == ErrorCode::Busy && failure.error == ErrorCode::Busy);
    CHECK(scene.Is(EngineTextyFile, engineTexty.View()) && scene.NoTemp() &&
          service.Packages().Count() == 0);
    other.Release();

    REQUIRE(service.ReissueTextIds(scene.lock, EngineTextyPath, FixedId(EngineTextyId),
                                   Span<const Guid>(chosen), nullptr, nullptr));
    CHECK(!scene.Is(EngineTextyFile, engineTexty.View()) && scene.Is(TextyFile, texty.View()) &&
          scene.NoTemp() && scene.Matches(env, service.Index()) && service.Packages().Count() == 0);
    CheckReissuedOnlyTitle(service, FixedId(EngineTextyId), ClassLines::Default);
}

} // namespace asset_text_reissue_tests_file
