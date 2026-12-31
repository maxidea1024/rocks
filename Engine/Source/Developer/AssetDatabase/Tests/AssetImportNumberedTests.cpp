#include "../Private/AssetImportInspect.h"
#include "../Private/AssetImportRoles.h"
#include "AssetImportSequenceTestSupport.h"

#include <AssetDatabase/AssetImportFile.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <TestSupport/NFailAllocator.h>

// 번호 붙은 원본 시험이다(Docs/Design/AssetSystem 7.1절 28 A2m 1·2·4항): 이름 규칙마다의 목록,
// 역할과 번호, 임포터 고르기, 재임포트에서 늘고 준 파일, 원본 수 상한, 역할 순서의 비교 횟수, 등록
// 규칙.
using namespace rocks;
namespace asset_import_numbered_tests_file {

using namespace rocks::import_sequence_test;
using asset_database_detail::FindNumberedFiles;
using asset_database_detail::ImportRoleOrder;
using asset_database_detail::OrderImportRoles;

namespace {

constexpr usize MaxCaseFiles = 6;

// 폴더의 파일 이름들과 주 원본, 기대하는 이름(번호 순 — 첫 번호는 firstNumber)이다.
struct NameCase {
    StringView files[MaxCaseFiles];
    StringView main;
    int32 number;
    StringView expected[MaxCaseFiles];
    int32 firstNumber;
};

constexpr NameCase NameCases[] = {
    // 0으로 채운 번호와 채우지 않은 번호(9 → 10), 두 방식이 이어지는 구간.
    {{"a_0002.x", "a_0001.x", "a_0003.x"}, "a_0001.x", 1, {"a_0001.x", "a_0002.x", "a_0003.x"}, 1},
    {{"a9.x", "a10.x", "a11.x"}, "a10.x", 10, {"a9.x", "a10.x", "a11.x"}, 9},
    {{"a_08.x", "a_09.x", "a_10.x", "a_100.x"}, "a_10.x", 10, {"a_08.x", "a_09.x", "a_10.x"}, 8},
    // 주 원본 앞과 뒤의 빈틈.
    {{"a1.x", "a3.x", "a4.x", "a5.x", "a7.x"}, "a4.x", 4, {"a3.x", "a4.x", "a5.x"}, 3},
    {{"a1.x", "a3.x"}, "a1.x", 1, {"a1.x"}, 1},
    // 줄기가 다르거나 대소문자만 다른 것, 확장자가 다른 것은 다른 시퀀스다. 확장자의 대소문자는
    // 보지
    // 않는다.
    {{"a1.x", "b2.x", "A2.x", "a2.y", "a2"}, "a1.x", 1, {"a1.x"}, 1},
    {{"a1.x", "a2.X", "a3.x"}, "a1.x", 1, {"a1.x", "a2.X", "a3.x"}, 1},
    // 숫자뿐인 이름, 번호 0, 점이 든 줄기.
    {{"0.x", "1.x", "02.x"}, "1.x", 1, {"0.x", "1.x", "02.x"}, 0},
    {{"v1.5.x", "v1.6.x", "v2.6.x"}, "v1.5.x", 5, {"v1.5.x", "v1.6.x"}, 5},
    // 번호가 없으면 하나뿐이다(이름 가운데의 숫자는 번호가 아니다).
    {{"a.x", "a1.x"}, "a.x", 0, {"a.x"}, 0},
    {{"a1b.x", "a2b.x"}, "a1b.x", 0, {"a1b.x"}, 0},
    // 아홉 자리까지만 번호다(앞의 0은 세지 않는다).
    {{"a999999998.x", "a999999999.x", "a1000000000.x"},
     "a999999999.x",
     999999999,
     {"a999999998.x", "a999999999.x"},
     999999998},
    {{"a1000000000.x", "a1000000001.x"}, "a1000000000.x", 0, {"a1000000000.x"}, 0},
    {{"a00000000000001.x", "a00000000000002.x"},
     "a00000000000001.x",
     1,
     {"a00000000000001.x", "a00000000000002.x"},
     1},
    // 같은 번호: 주 원본은 남고, 다른 번호는 주 원본과 자릿수가 같은 것, 없으면 이름 byte 순
    // 첫째다.
    {{"a1.x", "a01.x", "a02.x", "a2.x"}, "a1.x", 1, {"a1.x", "a2.x"}, 1},
    {{"a1.x", "a01.x", "a02.x", "a2.x"}, "a01.x", 1, {"a01.x", "a02.x"}, 1},
    {{"a1.x", "a002.x", "a02.x"}, "a1.x", 1, {"a1.x", "a002.x"}, 1},
};

} // namespace

TEST(AssetImportNumbered_Names) {
    AssetEnv env;
    REQUIRE(env.Ready());
    for (const NameCase& one : NameCases) {
        MemoryFileSystem files(env.allocator, "C:/Work");
        REQUIRE(files.AddDirectory("Seq"));
        // 같은 이름 꼴의 폴더는 파일이 아니다.
        REQUIRE(files.AddDirectory("Seq/a_0004.x") && files.AddDirectory("Seq/a12.x"));
        for (StringView name : one.files) {
            StringBuilder<64> path(env.allocator);
            REQUIRE(path.TryAppendFormat("Seq/{}", name));
            REQUIRE(name.IsEmpty() || files.AddFile(path.View(), Bytes("1")));
        }

        StringBuilder<64> main(env.allocator);
        REQUIRE(main.TryAppendFormat("C:/Work/Seq/{}", one.main));
        Array<AssetImportNumberedFile> found(env.allocator);
        auto number = FindNumberedFiles(files, main.View(), found);
        REQUIRE(number);
        CHECK(number.Value() == one.number);
        usize count = 0;
        for (StringView name : one.expected) {
            count += name.IsEmpty() ? 0 : 1;
        }

        CHECK(found.Size() == count);
        for (usize index = 0; index < found.Size() && index < count; ++index) {
            CHECK(found[index].number == one.firstNumber + static_cast<int32>(index));
            CHECK(found[index].path.View().EndsWith(one.expected[index],
                                                    StringComparison::CaseSensitive));
            CHECK(found[index].path.View().ByteCount() ==
                  main.View().ByteCount() - one.main.ByteCount() + one.expected[index].ByteCount());
        }
    }
}

// 폴더를 읽지 못하면 실패다(주 원본 하나로 줄이지 않는다). 다르게 적은 대소문자의 주 원본은 폴더에
// 적힌 이름으로 맞추고, 폴더에 없는 주 원본은 하나뿐이다. 번호 없는 이름은 폴더를 읽지 않는다.
TEST(AssetImportNumbered_Folder) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MemoryFileSystem files(env.allocator, "C:/Work");
    REQUIRE(files.AddDirectory("Seq") && files.AddFile("Seq/Smoke_1.x", Bytes("1")) &&
            files.AddFile("Seq/Smoke_2.x", Bytes("1")) &&
            files.AddDirectory("Broken", false, MemoryFault::Enumerate));
    Array<AssetImportNumberedFile> found(env.allocator);
    auto number = FindNumberedFiles(files, "C:/Work/Seq/smoke_1.X", found);
    REQUIRE(number && found.Size() == 2);
    CHECK(number.Value() == 1 && found[0].path.View() == "C:/Work/Seq/smoke_1.X" &&
          found[1].path.View().EndsWith("Smoke_2.x", StringComparison::CaseSensitive));

    number = FindNumberedFiles(files, "C:/Work/Seq/Smoke_3.x", found);
    REQUIRE(number && found.Size() == 1);
    CHECK(number.Value() == 3 && found[0].number == 3);
    // 같은 번호의 다른 파일이 있어도 없는 주 원본을 바꾸지 않는다.
    number = FindNumberedFiles(files, "C:/Work/Seq/Smoke_01.x", found);
    REQUIRE(number && found.Size() == 1);
    CHECK(number.Value() == 1 && found[0].path.View() == "C:/Work/Seq/Smoke_01.x");

    auto refused = FindNumberedFiles(files, "C:/Work/Broken/a1.x", found);
    CHECK(!refused && refused.Error() != ErrorCode::None && found.IsEmpty());
    CHECK(FindNumberedFiles(files, "C:/Work/Gone/a1.x", found).Error() == ErrorCode::NotFound);
    CHECK(FindNumberedFiles(files, "C:/Work/Broken/a.x", found) && found.Size() == 1);

    test::NFailAllocator failing(env.allocator);
    bool finished = false;
    for (uint32 attempt = 1; attempt < 200 && !finished; ++attempt) {
        Array<AssetImportNumberedFile> partial(failing);
        failing.FailOnAttempt(attempt);
        auto tried = FindNumberedFiles(files, "C:/Work/Seq/Smoke_1.x", partial);
        failing.DisableFailure();
        finished = static_cast<bool>(tried);
        CHECK(finished ? partial.Size() == 2 : tried.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(finished);
}

// 번호가 있는 역할은 자릿수와 상관없이 아홉 자리다. 역할의 byte 순이 번호 순이다.
TEST(AssetImportNumbered_Roles) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetImportInspection inspection(env.allocator);
    AssetImportNumberedFile file(env.allocator);
    REQUIRE(file.path.TryAssign("C:/a.x"));
    const int32 numbers[] = {0, 12, 999999999};
    const StringView roles[] = {"frame:000000000", "frame:000000012", "frame:999999999"};
    for (usize index = 0; index < 3; ++index) {
        file.number = numbers[index];
        REQUIRE(inspection.AddNumberedFile("frame:", file));
        CHECK(inspection.sources[index].role.View() == roles[index] &&
              inspection.sources[index].number == numbers[index] &&
              inspection.sources[index].required &&
              inspection.sources[index].path.View() == "C:/a.x");
    }

    REQUIRE(inspection.AddSource("other", "C:/b.x", false));
    CHECK(inspection.sources[3].number == NoImportSourceNumber);
}

// 새 임포트는 번호 붙은 파일이 여럿이면 시퀀스 임포터로 간다. FindImporter가 같은 답이다. 이름으로
// 고르면 그대로고, 원본은 번호 순으로 온다(주 원본이 가운데 번호여도 처음이다).
TEST(AssetImportNumbered_ChoosesImporter) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SequenceScene scene(env, sources, "numbered-choose");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.base.layout, scene.base.Config(env));
    REQUIRE(service.Initialize());

    REQUIRE(scene.Put("Smoke_9.tframe", 1) && scene.Put("Smoke_10.tframe", 20) &&
            scene.Put("Smoke_11.tframe", 300) && scene.Put("Smoke_13.tframe", 4000) &&
            scene.Put("Alone.tframe", 7));
    const String middle = scene.Path("Smoke_10.tframe");
    const String alone = scene.Path("Alone.tframe");
    CHECK(service.FindImporter(middle.View()) == &scene.sequence && scene.single.lastCanChoose);
    CHECK(service.FindImporter(alone.View()) == &scene.single);

    REQUIRE(scene.Import(service, "/Game/Smoke", "Smoke_10.tframe"));
    CHECK(scene.sequence.calls == 1 && scene.single.calls == 0 && scene.single.lastCanChoose);
    CHECK(scene.single.lastFiles == 3 && scene.single.lastMainNumber == 10 &&
          scene.single.lastInspectBytes == 0);
    REQUIRE(scene.sequence.lastSources == 3);
    CHECK(scene.sequence.numbers[0] == 10 && scene.sequence.numbers[1] == 9 &&
          scene.sequence.numbers[2] == 11);
    CHECK(scene.Value(service) == 321);
    auto record = scene.Record("Content/Smoke.rasset");
    REQUIRE(record && record.Value().sources.Size() == 3);
    CHECK(record.Value().importerId == scene.sequence.Info().id);
    CHECK(record.Value().sources[0].role.View() == DefaultImportSourceRole &&
          record.Value().sources[1].role.View() == "frame:000000009" &&
          record.Value().sources[2].role.View() == "frame:000000011" &&
          record.Value().sources[2].relativePath.View() == "SourceArt/Seq/Smoke_11.tframe");

    // 이름으로 고른 임포터는 시퀀스여도 그 파일 하나만 가져온다.
    REQUIRE(scene.Import(service, "/Game/One", "Smoke_10.tframe", SingleImporterName));
    CHECK(!scene.single.lastCanChoose && scene.single.calls == 1 && scene.single.lastSources == 1 &&
          scene.single.numbers[0] == 10 && scene.Value(service) == 20);
    REQUIRE(scene.Reimport(service, "/Game/One"));
    CHECK(!scene.single.lastCanChoose && scene.single.calls == 2 && scene.Value(service) == 20);

    // 번호 없는 파일은 하나고 번호는 0이다.
    REQUIRE(scene.Import(service, "/Game/Alone", "Alone.tframe"));
    CHECK(scene.single.calls == 3 && scene.single.numbers[0] == 0 && scene.Value(service) == 7);

    // 하나씩 읽는 임포터의 원본은 통째로 읽어 주지 않는다.
    AssetImportFile file(env.allocator);
    AssetDiagnostic failure;
    CHECK(service.ReadImportFile(alone.View(), file, &failure).Error() == ErrorCode::Unsupported &&
          failure.code == AssetDiagnosticCode::UnsupportedSourceFormat);
    CHECK(Matches(env, scene.base, service.Index()));
}

// 재임포트는 지금 폴더의 구간이다: 늘고 준 파일이 원본과 기록에 반영된다. 주 원본이 지워지면
// MissingSource이고 에셋은 그대로다. 폴더를 읽지 못하면 InvalidSource다.
TEST(AssetImportNumbered_ReimportFollowsFolder) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SequenceScene scene(env, sources, "numbered-reimport");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.base.layout, scene.base.Config(env));
    REQUIRE(service.Initialize());
    REQUIRE(scene.Put("F_01.tframe", 1) && scene.Put("F_02.tframe", 20));
    REQUIRE(scene.Import(service, "/Game/F", "F_01.tframe"));
    CHECK(scene.Value(service) == 21);

    REQUIRE(scene.Put("F_03.tframe", 300) && scene.Put("F_00.tframe", 4000));
    REQUIRE(scene.Reimport(service, "/Game/F"));
    CHECK(scene.sequence.lastSources == 4 && !scene.sequence.lastCanChoose &&
          scene.Value(service) == 4321);

    scene.Remove("F_02.tframe");
    REQUIRE(scene.Reimport(service, "/Game/F"));
    CHECK(scene.sequence.lastSources == 2 && scene.Value(service) == 4001 &&
          scene.warnings.IsEmpty());
    auto record = scene.Record("Content/F.rasset");
    REQUIRE(record && record.Value().sources.Size() == 2);
    CHECK(record.Value().sources[1].role.View() == "frame:000000000");

    // 자릿수가 바뀐 파일도 같은 번호의 역할이다.
    scene.Remove("F_00.tframe");
    REQUIRE(scene.Put("F_0.tframe", 50000));
    REQUIRE(scene.Reimport(service, "/Game/F"));
    record = scene.Record("Content/F.rasset");
    REQUIRE(record && record.Value().sources.Size() == 2);
    CHECK(record.Value().sources[1].role.View() == "frame:000000000" &&
          record.Value().sources[1].relativePath.View() == "SourceArt/Seq/F_0.tframe" &&
          scene.Value(service) == 50001);

    const uint32 calls = scene.sequence.calls;
    scene.Remove("F_01.tframe");
    CHECK(scene.Failed(scene.Reimport(service, "/Game/F"), AssetDiagnosticCode::MissingSource,
                       ErrorCode::NotFound));
    CHECK(scene.sequence.calls == calls && scene.Value(service) == 50001);

    REQUIRE(scene.base.files.AddDirectory("SourceArt/Broken", false, MemoryFault::Enumerate) &&
            scene.base.PutSource("SourceArt/Broken/G_1.tframe", "value=1"));
    const String broken = scene.base.Absolute(env.allocator, "SourceArt/Broken/G_1.tframe");
    const AssetImportSourceInput inputs[] = {{DefaultImportSourceRole, broken.View()}};
    scene.failure = {};
    auto refused = service.Import(scene.base.lock, "/Game/G", inputs, {}, {}, scene.diagnostics,
                                  scene.result, nullptr, &scene.failure);
    CHECK(!refused && scene.failure.code == AssetDiagnosticCode::InvalidSource &&
          scene.failure.error == refused.Error());
    // 폴더를 읽지 못한 FindImporter는 확장자 기본 임포터다.
    CHECK(service.FindImporter(broken.View()) == &scene.single);
    CHECK(Matches(env, scene.base, service.Index()));
}

// 미리 보기가 같은 역할을 두 번 답하거나 임포터의 원본 상한을 넘으면 거부한다. 상한은 맡을 임포터의
// 것이다.
TEST(AssetImportNumbered_Refusals) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SequenceScene scene(env, sources, "numbered-refuse");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.base.layout, scene.base.Config(env));
    REQUIRE(service.Initialize());
    constexpr usize Count = DefaultImporterSources + 1;
    for (usize index = 0; index < Count; ++index) {
        StringBuilder<32> name(env.allocator);
        REQUIRE(name.TryAppendFormat("L{}.tframe", index) &&
                scene.Put(name.View(), static_cast<int32>(index)));
    }

    const usize packages = PackageFiles(scene.base);
    CHECK(scene.Failed(scene.Import(service, "/Game/L", "L0.tframe"),
                       AssetDiagnosticCode::InvalidSource, ErrorCode::CapacityExceeded));
    CHECK(scene.sequence.calls == 0 && PackageFiles(scene.base) == packages);

    // 하나 줄이면 상한 그대로 받는다(합 = 0 + … + 255).
    scene.Remove("L256.tframe");
    REQUIRE(scene.Import(service, "/Game/L", "L0.tframe"));
    CHECK(scene.sequence.lastSources == DefaultImporterSources && scene.Value(service) == 32640);
    for (usize index = 0; index < DefaultImporterSources; ++index) {
        CHECK(scene.sequence.numbers[index] == static_cast<int32>(index));
    }

    scene.single.duplicateRoles = true;
    CHECK(scene.Failed(scene.Import(service, "/Game/Twice", "L0.tframe"),
                       AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument));
    CHECK(Matches(env, scene.base, service.Index()));
}

// 원본이 기록 상한만큼 많아도 역할 순서의 비교는 n log n이다. 위반 판정은 원본 하나일 때와 같다.
TEST(AssetImportNumbered_OrderScales) {
    AssetEnv env;
    REQUIRE(env.Ready());
    static char texts[MaxImportSources][16];
    static StringView roles[MaxImportSources];
    AssetImporterInfo info = FrameInfo(true);
    info.maxSources = MaxImportSources;
    // 번호를 뒤섞는다(8192와 서로소인 걸음 — 겹치지 않는다). 주 원본은 끝에 둔다.
    constexpr usize Step = 4099;
    for (usize index = 0; index + 1 < MaxImportSources; ++index) {
        FixedStringBuilder text{Span<char>(texts[index])};
        REQUIRE(text.TryAppendFormat("frame:{:09}", index * Step % MaxImportSources));
        roles[index] = text.View();
    }

    roles[MaxImportSources - 1] = DefaultImportSourceRole;
    usize reads = 0;
    const auto roleAt = [&](usize at) noexcept {
        ++reads;
        return roles[at];
    };
    Array<usize> order(env.allocator);
    usize bad = 0;
    auto ordered = OrderImportRoles(env.allocator, info, MaxImportSources, roleAt, order, bad);
    REQUIRE(ordered && ordered.Value() && order.Size() == MaxImportSources);
    CHECK(order[0] == MaxImportSources - 1);
    bool ascending = true;
    for (usize index = 2; index < order.Size(); ++index) {
        ascending =
            ascending && StringView::CompareBytes(roles[order[index - 1]], roles[order[index]]) < 0;
    }

    CHECK(ascending);
    // 8192 · log2(8192) = 106496. 정렬이 원소마다 비교 둘(읽기 넷)이고 나머지는 원소 수에 비례한다.
    constexpr usize Log2Count = 13;
    CHECK(reads < MaxImportSources * (Log2Count * 4 + 8));

    // 겹친 역할은 뒤의 번호, 넘친 수는 상한, 모르는 접두는 그 번호다.
    const StringView before = roles[5000];
    roles[5000] = roles[70];
    ordered = OrderImportRoles(env.allocator, info, MaxImportSources, roleAt, order, bad);
    CHECK(ordered && !ordered.Value() && bad == 5000);
    roles[5000] = "other:1";
    ordered = OrderImportRoles(env.allocator, info, MaxImportSources, roleAt, order, bad);
    CHECK(ordered && !ordered.Value() && bad == 5000);
    roles[5000] = DefaultImportSourceRole;
    ordered = OrderImportRoles(env.allocator, info, MaxImportSources, roleAt, order, bad);
    CHECK(ordered && !ordered.Value() && bad == MaxImportSources - 1);
    roles[5000] = before;
    ordered = OrderImportRoles(env.allocator, info, MaxImportSources - 1, roleAt, order, bad);
    CHECK(ordered && !ordered.Value() && bad == MaxImportSources - 1);
    info.maxSources = 10;
    ordered = OrderImportRoles(env.allocator, info, 11, roleAt, order, bad);
    CHECK(ordered && !ordered.Value() && bad == 10);

    ImportRoleOrder lookup(env.allocator);
    const StringView repeated[] = {"b", "a", "b", "c"};
    const auto repeatedAt = [&](usize at) noexcept { return repeated[at]; };
    REQUIRE(lookup.Build(4, repeatedAt));
    CHECK(lookup.FindLast("b", repeatedAt) == 2 && lookup.FindLast("a", repeatedAt) == 1 &&
          lookup.FindLast("c", repeatedAt) == 3 && lookup.FindLast("d", repeatedAt) == IndexNone &&
          lookup.FindLast("", repeatedAt) == IndexNone);
}

// 등록 규칙이다: 번호 찾기는 미리 보기와 함께만, 원본 수와 파일 크기 상한의 범위.
TEST(AssetImportNumbered_Registration) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetImporterTable table(env.allocator, env.types);
    const auto accepts = [&](const AssetImporterInfo& info) noexcept {
        FrameImporter importer(info);
        auto registered = table.Register(importer);
        CHECK(registered || registered.Error() == ErrorCode::InvalidArgument);
        return static_cast<bool>(registered);
    };
    AssetImporterInfo info = FrameInfo(true);
    CHECK(accepts(info));
    info.inspectsSource = false;
    CHECK(!accepts(info));
    info.findsNumberedFiles = false;
    CHECK(accepts(info));

    info = FrameInfo(true);
    info.maxSources = 0;
    CHECK(!accepts(info));
    info.maxSources = MaxImportSources;
    CHECK(accepts(info));
    info.maxSources = MaxImportSources + 1;
    CHECK(!accepts(info));

    info = FrameInfo(true);
    info.maxSourceBytes = 0;
    CHECK(!accepts(info));
    info.maxSourceBytes = MaxImportOnDemandSourceBytes;
    CHECK(accepts(info));
    info.maxSourceBytes = MaxImportOnDemandSourceBytes + 1;
    CHECK(!accepts(info));
    info.readsSourcesOnDemand = false;
    info.maxSourceBytes = MaxImportSourceBytes;
    CHECK(accepts(info));
    info.maxSourceBytes = MaxImportSourceBytes + 1;
    CHECK(!accepts(info));
}

} // namespace asset_import_numbered_tests_file
