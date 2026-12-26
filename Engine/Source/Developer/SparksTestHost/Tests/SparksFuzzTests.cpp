#include "SparksFuzzSupport.h"

#include <Core/Text/Path.h>
#include <Platform/File.h>
#include <Projects/EngineDirectory.h>
#include <SparksTestHost/Conformance.h>
#include <TestSupport/Test.h>

// 외부 bytecode의 fuzz Gate다(Docs/Design/SparksRelease.ko.md 7.8절, SparksLanguage 12.8절).
// conformance의 `.run` 사례를 컴파일한 모듈을 바꿔 같은 `.run`으로 돌린다. verifier가 거부하거나,
// 정상 반환·fault로 끝나야 한다. assert·잘못된 메모리 접근은 시험 실행 파일을 죽이고, 누수는
// 실패로 남는다.

using namespace rocks;
using namespace rocks::sparks;
namespace sparks_fuzz_tests_file {

using namespace rocks::test::sparks_fuzz;

namespace {

struct CorpusFuzz {
    const FuzzOptions* options;
    BytecodeMutator* mutator;
};

bool BeginRound(void* context, StringView name, uint32 round) noexcept {
    CorpusFuzz& fuzz = *static_cast<CorpusFuzz*>(context);
    if (!fuzz.options->Runs(name, round)) {
        return false;
    }

    fuzz.mutator->Begin(name, round);
    return true;
}

bool MutateFile(void* context, Span<const uint8> file, Array<uint8>& out) noexcept {
    return static_cast<CorpusFuzz*>(context)->mutator->Mutate(file, out);
}

} // namespace

// 기본 회수는 몇 초 안에 끝나는 수다. 길게 돌릴 때는 환경 변수 `ROCKS_SPARKS_FUZZ`에 사례마다의
// 회수를 적고, `ROCKS_SPARKS_FUZZ_SEED`로 다른 변조를 고른다(FuzzOptions).
TEST(SparksFuzz_MutatedBytecodeNeverBreaksTheHost) {
    FuzzAllocator allocator;
    {
        FuzzOptions options(allocator);
        REQUIRE(options.Read(allocator, 4));
        constexpr usize PathCapacity = 4096;
        char engine[PathCapacity];
        auto found = FindEngineDirectory(Span<char>(engine, PathCapacity));
        REQUIRE(found);
        auto corpus = Path::Combine(allocator, StringView(engine, found.Value()),
                                    "Source/Developer/SparksTestHost/Conformance");
        REQUIRE(corpus);
        auto schema = Path::Combine(allocator, StringView(engine, found.Value()),
                                    "Source/Developer/SparksTestHost/Schema");
        REQUIRE(schema);
        BytecodeMutator mutator(allocator, options.seed);
        CorpusFuzz fuzz{&options, &mutator};
        conformance::CaseMutation mutation;
        mutation.mutate = &MutateFile;
        mutation.begin = &BeginRound;
        mutation.context = &fuzz;
        mutation.rounds = options.rounds;
        conformance::Report report(allocator);
        REQUIRE(conformance::RunCorpus(allocator, platform::PhysicalFileSystem(),
                                       corpus.Value().View(), schema.Value().View(), report,
                                       &mutation));
        for (const String& failure : report.Failures()) {
            printf("%.*s\n", static_cast<int>(failure.View().ByteCount()), failure.View().Data());
        }

        CHECK(report.Failures().IsEmpty());
        // 변조가 모두 verifier에서 끝나면 VM을 시험하지 못한다.
        if (!options.IsSingle()) {
            CHECK(mutator.Files() > 0);
            CHECK(mutator.Accepted() * 10 > mutator.Files());
        }

        printf("fuzz: %llu files, %llu accepted\n",
               static_cast<unsigned long long>(mutator.Files()),
               static_cast<unsigned long long>(mutator.Accepted()));
    }
    CHECK(allocator.refused == 0);
    CHECK(allocator.system.Stats().liveAllocations == 0);
}

} // namespace sparks_fuzz_tests_file
