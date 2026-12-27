#include "ScriptLevelPackageScene.h"

#include <Projects/ProjectPluginSet.h>

// Sparks 클래스 Actor 레벨의 저장·쿠킹·로드 끝단 시험이다.
// 설계: Docs/Design/LevelPackage/03-SaveLoad.ko.md 3.7절 LP8b2, Docs/Design/ScriptRuntime/
// 38-EI6f3b.ko.md 32.129절 c-D6. 저작 host에 묶인 편집 World에서 저장한 Marker 레벨을 asset-cook과
// 같은 재료(ScriptCookScripts — TypeRegistry binder·클래스 키)로 쿠킹하고, 게임 host가 묶은 게임
// World의 LevelLoader가 읽는다. 재료 없음·목록 없음·링크 거부면 Sparks 레벨만 모르는
// 형(NotFound)으로, 등록은 있고 binder가 없으면 WrongContext로 쿠킹에 실패하고 Sparks 없는 레벨은
// 성공한다. session 없는 게임 World는 Marker를 건너뛴다(LP9). cookKey는 Marker 모듈이 바뀔 때만
// 바뀐다.
using namespace rocks;
using namespace rocks::test::script_level_package;
using rocks::test::script_world::Logs;

namespace script_level_package_tests_file {

namespace {

// 사전 원천이 없는 엔진 폴더와 없는 프로그램 목록이다(시험 프로젝트 폴더 아래 — 만들지 않는다).
constexpr StringView NoEngineName = "/no-engine";
constexpr StringView MissingProgramName = "/missing/Program.sparkprogram.json";
// 경로 글자 처음 크기다.
constexpr usize PathBytes = 256;
// 링크 거부 원인 기록의 글이다.
constexpr StringView LinkRefusedText = "could not be linked for cooking";

// 형·프로그램·장면 한 벌이다(Sparks 레벨은 아직 비었다).
struct Bench {
    explicit Bench(const char* tag) noexcept
        : program(types, tag, MarkerV1, MarkerManifest, OtherV1), scene(types, tag),
          cook(types.env), noEngine(types.env.allocator), missingProgram(types.env.allocator) {
        ready = types.prepared && program.written && scene.Start() && cook.ready &&
                noEngine.TryAppend(scene.root.Root()).IsOk() &&
                noEngine.TryAppend(NoEngineName).IsOk() &&
                missingProgram.TryAppend(scene.root.Root()).IsOk() &&
                missingProgram.TryAppend(MissingProgramName).IsOk();
    }

    Allocator& Alloc() noexcept {
        return types.env.allocator;
    }

    // 저작 host로 Marker를 두고 Sparks 레벨을 저장한다(host는 돌아오기 전에 닫는다).
    bool Author() noexcept {
        SparksAuthor author(scene, program.ListPath());
        if (!author.Open() || !author.SaveMarker()) {
            return false;
        }

        markerEntity = author.markerEntity;
        return true;
    }

    // scripts를 listPath 프로그램으로 세운다(장면 TypeRegistry에 binder를 건다).
    Result<void> StartScripts(ScriptCookScripts& scripts, StringView listPath) noexcept {
        return scripts.Start(listPath, noEngine.View(), StringView(), ProjectPluginSet(),
                             scene.project.index, types.env.types, nullptr);
    }

    // scripts의 키 공급으로 id 레벨을 쿠킹한다.
    Result<void> CookWith(const ScriptCookScripts& scripts, uint64 id, CookedLevel& out) noexcept {
        cook.processor.SetScriptClassCookSource(scripts.KeySource());
        auto cooked = scene.Cook(cook.processor, id, out);
        cook.processor.SetScriptClassCookSource(nullptr);
        return cooked;
    }

    PackageTypes types;
    PackageProgram program;
    PackageScene scene;
    PackageCook cook;
    StringBuilder<PathBytes> noEngine;
    StringBuilder<PathBytes> missingProgram;
    Guid markerEntity{};
    bool ready = false;
};

// listPath 프로그램으로 쿠킹 재료를 세워 두 레벨의 cookKey digest를 담는다.
bool KeysWith(Bench& bench, StringView listPath, ContentHash& sparks, ContentHash& plain) noexcept {
    ScriptCookScripts scripts(bench.Alloc());
    if (!bench.StartScripts(scripts, listPath) || scripts.KeySource() == nullptr) {
        return FailWith("keys", "cook scripts");
    }

    bench.cook.processor.SetScriptClassCookSource(scripts.KeySource());
    auto sparksKey = bench.scene.DerivedKey(bench.cook.processor, SparksLevelId);
    auto plainKey = bench.scene.DerivedKey(bench.cook.processor, PlainLevelId);
    bench.cook.processor.SetScriptClassCookSource(nullptr);
    if (!sparksKey || !plainKey) {
        return FailWith("keys", "derive");
    }

    sparks = sparksKey.Value();
    plain = plainKey.Value();
    return true;
}

} // namespace

// 저작(Score 11·Gain 13·Seeded 17) → 재료로 쿠킹 → 게임 host가 묶은 게임 World 로드: Marker는 Score
// 11·Gain 13이고 Transient Seeded는 초기값 7이다. 건너뛴 객체·실패 Actor·Warning·Error가 없다.
TEST(ScriptLevelPackage_SaveCookLoad) {
    Logs logs;
    Bench bench("save-cook-load");
    REQUIRE(bench.ready);
    REQUIRE(bench.Author());
    CookedLevel cooked(bench.Alloc());
    {
        ScriptCookScripts scripts(bench.Alloc());
        REQUIRE(bench.StartScripts(scripts, bench.program.ListPath()));
        REQUIRE(scripts.Host() != nullptr);
        REQUIRE(bench.CookWith(scripts, SparksLevelId, cooked));
    }

    // 시험 프로필은 본문을 sidecar에 둔다 — 게임 로드가 streamed IO로 본문을 읽는 길까지 본다.
    CHECK(!cooked.sidecar.Bytes().IsEmpty());
    OpenedHost game(bench.Alloc(), bench.program.ListPath());
    REQUIRE(game.ready);
    {
        GameLoad load(bench.types.env);
        REQUIRE(load.Start(cooked, &game.host));
        LoadRecord record;
        REQUIRE(load.Load(record));
        REQUIRE(record.error == ErrorCode::None);
        CHECK(record.level.SkippedObjects() == 0);
        CHECK(record.level.FailedActors() == 0);
        CHECK(
            MarkerIs(*load.world, bench.markerEntity, AuthoredScore, AuthoredGain, SeededInitial));
    }

    CHECK(LogCountsAre(logs, 0, 0));
}

// Sparks 레벨 쿠킹 실패 셋 — 등록은 있고 binder 없음(저작 host가 편집 World에 묶인 채)
// WrongContext, 재료 없음(클래스 미등록) NotFound, 목록 없는 재료(binder는 있으나 host 없음 —
// 묶지 않은 성공) NotFound. 진단 오류는 그 코드다. 각 경우 Sparks 없는 레벨은 같은 처리기(목록 없는
// 경우는 같은 재료)로 쿠킹된다. 기록은 경우마다 따로 센다.
TEST(ScriptLevelPackage_CookFailsWithoutScripts) {
    Logs logs;
    Bench bench("cook-fails");
    REQUIRE(bench.ready);
    {
        SparksAuthor author(bench.scene, bench.program.ListPath());
        REQUIRE(author.Open());
        REQUIRE(author.SaveMarker());
        CookedLevel unbound(bench.Alloc());
        CHECK(bench.scene.Cook(bench.cook.processor, SparksLevelId, unbound).Error() ==
              ErrorCode::WrongContext);
        CHECK(unbound.failure.error == ErrorCode::WrongContext);
        CookedLevel plain(bench.Alloc());
        CHECK(bench.scene.Cook(bench.cook.processor, PlainLevelId, plain));
    }

    // Warning: Sparks 객체 거절 하나(WrongContext).
    CHECK(LogCountsAre(logs, 1, 0));
    {
        CookedLevel unknown(bench.Alloc());
        CHECK(bench.scene.Cook(bench.cook.processor, SparksLevelId, unknown).Error() ==
              ErrorCode::NotFound);
        CHECK(unknown.failure.error == ErrorCode::NotFound);
        CookedLevel plain(bench.Alloc());
        CHECK(bench.scene.Cook(bench.cook.processor, PlainLevelId, plain));
    }

    // Error: 모르는 노드 형 하나.
    CHECK(LogCountsAre(logs, 2, 1));
    {
        ScriptCookScripts scripts(bench.Alloc());
        REQUIRE(bench.StartScripts(scripts, bench.missingProgram.View()));
        CHECK(scripts.Host() == nullptr);
        CHECK(scripts.KeySource() == nullptr);
        REQUIRE(scripts.Binder() != nullptr);
        CHECK(scripts.Binder()->Host() == nullptr);
        CHECK(logs.Contains("could not be opened for cooking"));
        CookedLevel missing(bench.Alloc());
        CHECK(bench.CookWith(scripts, SparksLevelId, missing).Error() == ErrorCode::NotFound);
        CHECK(missing.failure.error == ErrorCode::NotFound);
        CookedLevel plain(bench.Alloc());
        CHECK(bench.CookWith(scripts, PlainLevelId, plain));
    }

    // Warning: 목록 없음 하나. Error: 쿠킹 재료 열기 실패 하나, 모르는 노드 형 하나.
    CHECK(LogCountsAre(logs, 5, 3));
}

// 링크가 거부되는 프로그램(Marker와 액션 리터럴 클래스가 한 모듈 — 쿠킹에는 액션 사전 원천이 없다)
// 으로 세운 재료: Sparks 레벨만 NotFound로 실패하고 Sparks 없는 레벨은 성공한다. 링크 거부 원인
// Error는 재료가 한 번 남긴다(그 재료로 레벨을 여럿 쿠킹해도 늘지 않는다 — 쿠킹마다 느는 기록은
// 모르는 노드 형 Error 하나다).
TEST(ScriptCookScripts_LinkFailureFailsOnlySparksLevels) {
    Logs logs;
    Bench bench("link-failure");
    REQUIRE(bench.ready);
    REQUIRE(bench.Author());
    PackageProgram refused(bench.types, "link-refused", MarkerRefused, RefusedManifest, OtherV1);
    REQUIRE(refused.written);
    {
        ScriptCookScripts scripts(bench.Alloc());
        REQUIRE(bench.StartScripts(scripts, refused.ListPath()));
        CHECK(scripts.Host() == nullptr);
        CHECK(scripts.KeySource() == nullptr);
        CHECK(CountLogs(logs, LinkRefusedText) == 1);
        CHECK(LogCountsAre(logs, 1, 1));
        for (uint32 round = 1; round <= 2; ++round) {
            CookedLevel sparks(bench.Alloc());
            CHECK(bench.CookWith(scripts, SparksLevelId, sparks).Error() == ErrorCode::NotFound);
            CHECK(sparks.failure.error == ErrorCode::NotFound);
            CookedLevel plain(bench.Alloc());
            CHECK(bench.CookWith(scripts, PlainLevelId, plain));
            CHECK(!plain.sink.Bytes().IsEmpty());
            CHECK(LogCountsAre(logs, 1 + round, 1 + round));
        }

        CHECK(CountLogs(logs, LinkRefusedText) == 1);
    }

    CHECK(LogCountsAre(logs, 3, 3));
}

// 쿠킹한 Sparks 레벨을 session 없는 게임 World(클래스 미등록)가 읽으면 성공이고 Marker를 건너뛴다
// (LP9 — 건너뛴 객체는 Marker와 그 기본 뿌리 component 둘, Warning).
TEST(ScriptLevelPackage_LoadWithoutProgramSkips) {
    Logs logs;
    Bench bench("load-without-program");
    REQUIRE(bench.ready);
    REQUIRE(bench.Author());
    CookedLevel cooked(bench.Alloc());
    {
        ScriptCookScripts scripts(bench.Alloc());
        REQUIRE(bench.StartScripts(scripts, bench.program.ListPath()));
        REQUIRE(bench.CookWith(scripts, SparksLevelId, cooked));
    }

    {
        GameLoad load(bench.types.env);
        REQUIRE(load.Start(cooked, nullptr));
        LoadRecord record;
        REQUIRE(load.Load(record));
        REQUIRE(record.error == ErrorCode::None);
        CHECK(record.level.SkippedObjects() == 2);
        CHECK(record.level.FailedActors() == 0);
        CHECK(load.world->FindActorByEntityId(bench.markerEntity).IsNull());
    }

    // Warning: 모르는 노드 형 하나와 건너뛴 객체 요약 하나.
    CHECK(LogCountsAre(logs, 2, 0));
}

// cookKey: (Marker v1, Other v1) 프로그램 키 K1은 다른 폴더의 같은 프로그램·Other만 바꾼 프로그램과
// 같고, Marker 모듈만 바꾼 프로그램·키 공급 없음과 다르다. Sparks 없는 레벨 키는 모든 경우에 키
// 공급 없을 때와 같다.
TEST(ScriptLevelPackage_ClassModuleEntersCookKey) {
    Logs logs;
    Bench bench("class-key");
    REQUIRE(bench.ready);
    REQUIRE(bench.Author());
    PackageProgram same(bench.types, "class-key-same", MarkerV1, MarkerManifest, OtherV1);
    PackageProgram otherChanged(bench.types, "class-key-other", MarkerV1, MarkerManifest, OtherV2);
    PackageProgram markerChanged(bench.types, "class-key-marker", MarkerV2, MarkerManifest,
                                 OtherV1);
    REQUIRE(same.written && otherChanged.written && markerChanged.written);

    auto sparksBare = bench.scene.DerivedKey(bench.cook.processor, SparksLevelId);
    auto plainBare = bench.scene.DerivedKey(bench.cook.processor, PlainLevelId);
    REQUIRE(sparksBare && plainBare);

    ContentHash first{};
    ContentHash firstPlain{};
    REQUIRE(KeysWith(bench, bench.program.ListPath(), first, firstPlain));
    ContentHash again{};
    ContentHash againPlain{};
    REQUIRE(KeysWith(bench, same.ListPath(), again, againPlain));
    ContentHash other{};
    ContentHash otherPlain{};
    REQUIRE(KeysWith(bench, otherChanged.ListPath(), other, otherPlain));
    ContentHash marker{};
    ContentHash markerPlain{};
    REQUIRE(KeysWith(bench, markerChanged.ListPath(), marker, markerPlain));

    CHECK(again == first);
    CHECK(other == first);
    CHECK(!(marker == first));
    CHECK(!(sparksBare.Value() == first));
    CHECK(firstPlain == plainBare.Value());
    CHECK(againPlain == plainBare.Value());
    CHECK(otherPlain == plainBare.Value());
    CHECK(markerPlain == plainBare.Value());
    CHECK(LogCountsAre(logs, 0, 0));
}

} // namespace script_level_package_tests_file
