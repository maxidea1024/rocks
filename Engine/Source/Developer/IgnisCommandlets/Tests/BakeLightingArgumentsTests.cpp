// bake-lighting의 인자를 읽는 시험이다(Docs/Design/Ignis 12.2·14.16.5절).
#include "../Private/BakeLightingArguments.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

namespace rocks::bake_lighting_arguments_tests_file {

namespace {

using namespace rocks::commandlet_host;

struct Parsed {
    explicit Parsed(Span<const StringView> args) noexcept : arguments(allocator) {
        auto parsed = ParseBakeLightingArguments(args, arguments, problem);
        CHECK(parsed);
        isValid = parsed && parsed.Value();
    }

    SystemAllocator allocator;
    BakeLightingArguments arguments;
    StringView problem;
    bool isValid = false;
};

} // namespace

TEST(BakeLightingArguments_ReadsEveryOption) {
    const StringView args[] = {"--level=/Game/Maps/A,/Game/Maps/B",
                               "--only-levels=/Game/Maps/B",
                               "--quality=Production",
                               "--backend=Cpu",
                               "--seed=18446744073709551615",
                               "--no-denoise",
                               "--if-stale",
                               "--keep-intermediate",
                               "--threads=3",
                               "--memory-budget-mib=2048",
                               "--project=Project",
                               "--wait=5",
                               "--progress=jsonl"};
    const Parsed parsed{Span<const StringView>(args)};
    REQUIRE(parsed.isValid);
    const BakeLightingArguments& read = parsed.arguments;
    REQUIRE(read.levels.Size() == 2);
    CHECK((read.levels[0] == "/Game/Maps/A" && read.levels[1] == "/Game/Maps/B"));
    REQUIRE(read.onlyLevels.Size() == 1);
    CHECK(read.onlyLevels[0] == "/Game/Maps/B");
    CHECK((read.overrides.quality.HasValue() &&
           read.overrides.quality.Value() == LightBakeQuality::Production));
    CHECK((read.overrides.backend.HasValue() &&
           read.overrides.backend.Value() == LightBakeBackend::Cpu));
    CHECK((read.overrides.seed.HasValue() &&
           read.overrides.seed.Value() == NumericLimits<uint64>::Max()));
    CHECK((read.overrides.cpuMemoryBudgetMiB.HasValue() &&
           read.overrides.cpuMemoryBudgetMiB.Value() == 2048));
    CHECK((read.overrides.disableDenoise && read.isOnlyIfStale && read.isKeepingIntermediate));
    CHECK((read.threads == 3 && read.project == "Project" && read.wait == "5"));
    CHECK(read.outputDirectory.IsEmpty());
    CHECK(read.progress.mode == CommandProgressMode::Jsonl);

    // 주지 않은 것은 설정을 바꾸지 않는다.
    const StringView level[] = {"--level=/Game/Maps/A"};
    const Parsed defaults{Span<const StringView>(level)};
    REQUIRE(defaults.isValid);
    CHECK((!defaults.arguments.overrides.quality.HasValue() &&
           !defaults.arguments.overrides.backend.HasValue() &&
           !defaults.arguments.overrides.seed.HasValue() &&
           !defaults.arguments.overrides.cpuMemoryBudgetMiB.HasValue() &&
           !defaults.arguments.overrides.disableDenoise));
    CHECK((!defaults.arguments.isOnlyIfStale && defaults.arguments.threads == 0));

    const StringView help[] = {"--help"};
    const Parsed helped{Span<const StringView>(help)};
    CHECK((helped.isValid && helped.arguments.isHelp));
}

TEST(BakeLightingArguments_RefusesMistakes) {
    // 하나만 덧붙여 틀리게 만든다. 까닭은 그 인자다.
    for (const StringView wrong :
         {StringView("--level=/Game/Maps/B"), StringView("--only-levels="),
          StringView("--only-levels=/Game/Maps/A,/Game/Maps/A"), StringView("--quality=Best"),
          StringView("--quality=high"), StringView("--backend="), StringView("--seed=-1"),
          StringView("--threads=0"), StringView("--threads=two"),
          StringView("--memory-budget-mib=0"), StringView("--project="), StringView("--wait="),
          StringView("--wait=soon"), StringView("--out-only="), StringView("--if-stale=1"),
          StringView("--unknown"), StringView("--help"), StringView("extra"),
          StringView("--progress=loud")}) {
        const StringView args[] = {"--level=/Game/Maps/A", wrong};
        const Parsed parsed{Span<const StringView>(args)};
        CHECK((!parsed.isValid && parsed.problem == wrong));
    }

    // 같은 것을 두 번 주면 어느 쪽인지 알 수 없다.
    for (const StringView twice :
         {StringView("--quality=High"), StringView("--backend=Cpu"), StringView("--seed=1"),
          StringView("--threads=1"), StringView("--memory-budget-mib=1"),
          StringView("--no-denoise"), StringView("--if-stale"), StringView("--keep-intermediate"),
          StringView("--project=P"), StringView("--wait=1"), StringView("--out-only=F")}) {
        const StringView args[] = {"--level=/Game/Maps/A", twice, twice};
        const Parsed parsed{Span<const StringView>(args)};
        CHECK((!parsed.isValid && parsed.problem == twice));
    }

    for (const StringView levels :
         {StringView("--level="), StringView("--level=,/Game/Maps/A"),
          StringView("--level=/Game/Maps/A,"), StringView("--level=/Game/Maps/A,/Game/Maps/A")}) {
        const Parsed parsed{Span<const StringView>(&levels, 1)};
        CHECK((!parsed.isValid && parsed.problem == levels));
    }

    CHECK(!Parsed{Span<const StringView>()}.isValid);
    const StringView elsewhere[] = {"--level=/Game/Maps/A", "--only-levels=/Game/Maps/B"};
    CHECK(!Parsed{Span<const StringView>(elsewhere)}.isValid);
    const StringView both[] = {"--level=/Game/Maps/A", "--if-stale", "--out-only=Folder"};
    CHECK(!Parsed{Span<const StringView>(both)}.isValid);
}

} // namespace rocks::bake_lighting_arguments_tests_file
