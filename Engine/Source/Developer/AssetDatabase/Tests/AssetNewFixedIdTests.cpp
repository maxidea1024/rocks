#include "AssetImportSceneTestSupport.h"

#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/PackageFormat.h>
#include <AssetRuntime/PackageReader.h>
#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>

// id 지정 asset-new 시험이다(Docs/Design/AssetSystem 7.1절 27 A2l): 지정 id로 만들기(파일 헤더·
// 색인·다시 만든 색인), 지정하지 않으면 새 id, 거부(색인 항목·열린 패키지·색인 진단 asset —
// 읽지 못하는 옛 판 파일), 판정 순서(경로 점유 — 별칭·색인·열린 새 패키지·디스크 파일 — 가
// 먼저, 타입보다 id가 먼저), 대입 진단, 거부 뒤 파일·열린 패키지가 남지 않고 같은 id로 다시
// 만들 수 있다.
using namespace rocks;
namespace asset_new_fixed_id_tests_file {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using namespace rocks::import_test;
using namespace rocks::import_scene_test;
using reflection_text::TextDiagnostics;

namespace {

// 시험에서 고른 지정 id다(MakeSources의 id와 겹치지 않는다).
constexpr uint64 NewFixedValue = 0xA2F1;
constexpr uint64 NewFreshValue = 0xA2F2;
// 저장하지 않은 열린 패키지의 id다.
constexpr uint64 NewPendingValue = 0xA2F3;

// 패키지를 한 판 낮춘 옛 판 파일로 만든다(헤더 판·CRC만 — 색인은 판 검사 전에 assetId를 읽어
// 진단 asset에 적는다).
Array<uint8> NewFixedIdOldVersion(Allocator& allocator, Span<const uint8> package) noexcept {
    Array<uint8> old(allocator);
    CHECK(old.TryAppend(package));
    if (old.Size() >= PackageHeaderBytes) {
        StoreLittleEndian<uint16>(old.Data() + 4, static_cast<uint16>(PackageFormatVersion - 1));
        FixHeaderCrc(old);
    }

    return old;
}

// `/Game/OldHero` 별칭이 HeroId를 가리킨다.
bool PutNewFixedIdAlias(AssetEnv& env, ImportScene& scene) noexcept {
    StringBuilder<256> json(env.allocator);
    return json.TryAppend("{\"version\": 1, \"aliases\": [{\"path\": \"/Game/OldHero\", "
                          "\"asset\": \"") &&
           json.TryAppendFormat("{}", FixedId(HeroId)) &&
           json.TryAppend("\", \"created\": \"2026-11-22T00:00:00Z\", \"days\": 90}]}") &&
           scene.files.AddFile("Config/AssetAliases.json", Bytes(json.View()));
}

} // namespace

TEST(AssetService_NewFixedId) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    ImportScene scene(env, sources, "new-fixed-id");
    REQUIRE(scene.ready);
    const Array<uint8> oldVillain = NewFixedIdOldVersion(env.allocator, sources.villain.View());
    REQUIRE(scene.files.AddFile("Content/Hero.rasset", sources.hero.View()) &&
            scene.files.AddFile("Content/Villain.rasset", oldVillain.View()));
    REQUIRE(PutNewFixedIdAlias(env, scene));
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    const AssetId hero = FixedId(HeroId);
    const AssetId villain = FixedId(VillainId);
    const AssetId fixed = FixedId(NewFixedValue);
    const AssetId fresh = FixedId(NewFreshValue);
    const AssetId pending = FixedId(NewPendingValue);
    // 옛 판 Villain은 색인 항목이 아니고 진단 asset이다.
    bool villainDiagnosed = false;
    for (const AssetIndexDiagnostic& diagnostic : service.Index().Diagnostics()) {
        villainDiagnosed =
            villainDiagnosed || (diagnostic.code == AssetDiagnosticCode::UnsupportedVersion &&
                                 diagnostic.asset == villain);
    }

    REQUIRE(villainDiagnosed && !service.Index().FindById(villain));
    TextDiagnostics diagnostics(env.allocator);
    Assignments assignments(env.allocator);
    assignments.Add("value=5");

    // 지정 id로 만든다: 반환 id·파일 헤더·색인 경로, 다시 만든 색인과 같다.
    {
        AssetDiagnostic failure;
        auto made = service.New(scene.lock, "TestAsset", "/Game/Fixed", fixed,
                                assignments.list.View(), diagnostics, nullptr, &failure);
        REQUIRE(made);
        CHECK(made.Value() == fixed && diagnostics.Count() == 0);
        auto file = ReadFile(env, scene, "Content/Fixed.rasset");
        REQUIRE(file);
        CHECK(file.Value().header.assetId == fixed);
        auto entry = service.Index().FindById(fixed);
        REQUIRE(entry);
        CHECK(entry.Value()->path.View() == "/Game/Fixed");
        CHECK(Matches(env, scene, service.Index()));
    }

    // 지정하지 않으면(기존 New·0 id) 새 id다.
    {
        auto made = service.New(scene.lock, "TestAsset", "/Game/Free", {}, diagnostics);
        REQUIRE(made);
        CHECK(!made.Value().IsNull() && made.Value() != fixed && made.Value() != hero);
        auto zero = service.New(scene.lock, "TestAsset", "/Game/Zero", AssetId{}, {}, diagnostics,
                                nullptr, nullptr);
        REQUIRE(zero);
        CHECK(!zero.Value().IsNull() && zero.Value() != made.Value() && zero.Value() != fixed);
    }

    // 거부: 아무것도 만들지 않는다(파일·열린 패키지·색인 항목 수가 그대로).
    auto pendingPath = ParseLogicalPath(env.allocator, "/Game/Pending");
    REQUIRE(pendingPath);
    REQUIRE(service.Packages().Create(pendingPath.Value(), IdOf<TestAsset>(), pending));
    REQUIRE(scene.files.AddFile("Content/Stray.rasset", Bytes("junk")));
    const usize files = PackageFiles(scene);
    const usize open = service.Packages().Count();
    const usize indexed = service.Index().Count();
    const auto rejected = [&](StringView type, StringView path, AssetId id,
                              AssetDiagnosticCode code, AssetId related) noexcept {
        AssetDiagnostic failure;
        auto made = service.New(scene.lock, type, path, id, {}, diagnostics, nullptr, &failure);
        return !made && made.Error() == ErrorCode::AlreadyExists && failure.code == code &&
               failure.related == related && PackageFiles(scene) == files &&
               service.Packages().Count() == open && service.Index().Count() == indexed;
    };
    constexpr auto Taken = AssetDiagnosticCode::DuplicateAssetId;
    constexpr auto PathTaken = AssetDiagnosticCode::DuplicatePath;
    // 색인 항목(디스크에서 읽은 것·방금 만든 것), 열린 패키지, 색인 진단 asset.
    CHECK(rejected("TestAsset", "/Game/Other", hero, Taken, hero));
    CHECK(rejected("TestAsset", "/Game/Other", fixed, Taken, fixed));
    CHECK(rejected("TestAsset", "/Game/Other", pending, Taken, pending));
    CHECK(rejected("TestAsset", "/Game/Other", villain, Taken, villain));
    // id는 타입보다 먼저 본다(모르는 타입이어도 점유가 먼저 — 명령은 서비스 전에 타입 이름을 본다).
    CHECK(rejected("Nope", "/Game/Other", hero, Taken, hero));
    // 경로 점유는 id보다 먼저다(지정 id 임포트와 같은 순서): 별칭(자기 별칭 경로·다른 에셋의 별칭
    // 경로 — related = 별칭 대상), 색인 항목(같은 New를 두 번 — 같은 경로·같은 id), 저장하지 않은
    // 열린 새 패키지, 색인 밖 디스크 파일. 지정하지 않아도 같다.
    CHECK(rejected("TestAsset", "/Game/OldHero", fresh, PathTaken, hero));
    CHECK(rejected("TestAsset", "/Game/OldHero", fixed, PathTaken, hero));
    for (const AssetId id : {fixed, fresh, AssetId{}}) {
        CHECK(rejected("TestAsset", "/Game/Fixed", id, PathTaken, {}));
        CHECK(rejected("TestAsset", "/Game/Hero", id, PathTaken, {}));
        CHECK(rejected("TestAsset", "/Game/Pending", id, PathTaken, {}));
        CHECK(rejected("TestAsset", "/Game/Stray", id, PathTaken, {}));
    }

    CHECK(rejected("TestAsset", "/Game/Pending", pending, PathTaken, {}));
    // 대입 진단(만들기 전 초기화 실패)도 아무것도 남기지 않는다.
    {
        Assignments wrong(env.allocator);
        wrong.Add("nope=1");
        TextDiagnostics refused(env.allocator);
        auto made = service.New(scene.lock, "TestAsset", "/Game/Other", fresh, wrong.list.View(),
                                refused, nullptr, nullptr);
        CHECK(!made && made.Error() == ErrorCode::InvalidArgument && refused.Count() == 1);
        CHECK(PackageFiles(scene) == files && service.Packages().Count() == open &&
              service.Packages().Find(fresh) == nullptr);
    }

    CHECK(!scene.files.Has("Content/Other.rasset") && service.Packages().Find(fresh) == nullptr &&
          !service.Index().FindById(fresh));

    // 거부 뒤 같은 id로 다시 만들 수 있다.
    REQUIRE(service.Packages().Close(pending));
    scene.files.Remove("Content/Stray.rasset");
    auto retried = service.New(scene.lock, "TestAsset", "/Game/Other", fresh, {}, diagnostics,
                               nullptr, nullptr);
    REQUIRE(retried);
    CHECK(retried.Value() == fresh && Matches(env, scene, service.Index()));
    auto other = ReadFile(env, scene, "Content/Other.rasset");
    REQUIRE(other);
    CHECK(other.Value().header.assetId == fresh);
}

} // namespace asset_new_fixed_id_tests_file
