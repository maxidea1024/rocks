#include "CookProjectTestSupport.h"

#include <AssetCooker/CookPassScope.h>
#include <AssetCooker/CookProcessor.h>
#include <Core/Containers/Array.h>

// 쿠킹 pass 시험이다(Docs/Design/Terrain 14.6.1절 "쿠킹 pass"): 처리기마다 한 번, 역순으로 끝내기,
// 실패하면 앞의 것만 끝내기, CookProject가 키 계산부터 쿠킹까지 덮는 것.
using namespace rocks;

namespace cook_pass_scope_tests_file {

using namespace rocks::editor_set_test;
using namespace rocks::cook_project_test;

namespace {

// 처리기가 불린 순서를 적는 일의 종류다.
enum class PassEvent : uint8 {
    Begin,
    End,
    Key,
    Cook
};

struct PassRecord {
    uint32 processor = 0;
    PassEvent event = PassEvent::Begin;

    bool operator==(const PassRecord&) const noexcept = default;
};

// 불린 순서를 log에 적는 처리기다.
class PassProcessor final : public CookProcessor {
public:
    PassProcessor(Array<PassRecord>& records, uint32 number) noexcept : log(&records), id(number) {
    }

    NuggetProcessorId Identity() const noexcept override {
        return DefaultCookProcessorId;
    }

    Result<void> BeginPass() const noexcept override {
        if (failBegin) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        Add(PassEvent::Begin);
        return Result<void>::Success();
    }

    void EndPass() const noexcept override {
        Add(PassEvent::End);
    }

    void WriteSettingsKey(NuggetKeyWriter&, const AssetIndexEntry&) const noexcept override {
        Add(PassEvent::Key);
    }

    Result<void> Cook(CookContext& context) const noexcept override {
        Add(PassEvent::Cook);
        return CookProcessor::Cook(context);
    }

    void Add(PassEvent event) const noexcept {
        CHECK(log->TryPushBack(PassRecord{id, event}));
    }

    Array<PassRecord>* log;
    uint32 id;
    bool failBegin = false;
};

bool SameRecords(const Array<PassRecord>& log, Span<const PassRecord> expected) noexcept {
    if (log.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < log.Size(); ++index) {
        if (!(log[index] == expected[index])) {
            return false;
        }
    }

    return true;
}

} // namespace

// 등록 순서로 시작하고 기본 처리기가 마지막이다. 두 타입에 등록한 처리기는 한 번이고 역순으로
// 끝난다. 시작한 pass를 다시 시작하면 InvalidArgument다.
TEST(CookPassScope_BeginsEachProcessorOnce) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Array<PassRecord> log(env.allocator);
    PassProcessor shared(log, 1);
    PassProcessor other(log, 2);
    PassProcessor fallback(log, 3);
    CookProcessorTable table(env.allocator, env.types, fallback);
    REQUIRE(table.Register(IdOf<TestAsset>(), shared));
    REQUIRE(table.Register(IdOf<BaseGameAsset>(), other));
    REQUIRE(table.Register(IdOf<DerivedGameAsset>(), shared));
    CHECK(table.ProcessorCount() == 4);
    {
        CookPassScope pass(table);
        CHECK(log.IsEmpty());
        REQUIRE(pass.Begin());
        const PassRecord begun[] = {
            {1, PassEvent::Begin}, {2, PassEvent::Begin}, {3, PassEvent::Begin}};
        CHECK(SameRecords(log, begun));
        CHECK(pass.Begin().Error() == ErrorCode::InvalidArgument);
        CHECK(SameRecords(log, begun));
    }

    const PassRecord all[] = {{1, PassEvent::Begin}, {2, PassEvent::Begin}, {3, PassEvent::Begin},
                              {3, PassEvent::End},   {2, PassEvent::End},   {1, PassEvent::End}};
    CHECK(SameRecords(log, all));
}

// 하나가 실패하면 앞의 것만 끝내고 그 오류를 돌려준다. 다시 시작할 수 있다.
TEST(CookPassScope_UnwindsAfterFailure) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Array<PassRecord> log(env.allocator);
    PassProcessor first(log, 1);
    PassProcessor failing(log, 2);
    PassProcessor fallback(log, 3);
    failing.failBegin = true;
    CookProcessorTable table(env.allocator, env.types, fallback);
    REQUIRE(table.Register(IdOf<TestAsset>(), first));
    REQUIRE(table.Register(IdOf<BaseGameAsset>(), failing));
    {
        CookPassScope pass(table);
        CHECK(pass.Begin().Error() == ErrorCode::OutOfMemory);
        const PassRecord unwound[] = {{1, PassEvent::Begin}, {1, PassEvent::End}};
        CHECK(SameRecords(log, unwound));
        failing.failBegin = false;
        log.Clear();
        CHECK(pass.Begin().IsOk());
        CHECK(log.Size() == 3);
    }

    CHECK(log.Size() == 6);
}

// CookProject는 키 계산과 쿠킹을 모두 pass 안에서 한다. pass를 시작하지 못하면 게시하지 않는다.
TEST(CookPassScope_ProjectCookRunsInsideOnePass) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ProjectScene scene(env, "cook-pass-project");
    REQUIRE(scene.ready);
    Array<PassRecord> log(env.allocator);
    PassProcessor processor(log, 1);
    CookProcessorTable table(env.allocator, env.types, processor);
    CookProjectRequest request = scene.Request();
    request.processors = &table;

    processor.failBegin = true;
    CookProjectResult failed(env.allocator);
    CHECK(CookProject(env.allocator, request, failed).Error() == ErrorCode::OutOfMemory);
    CHECK(!failed.published);
    CHECK(log.IsEmpty());

    processor.failBegin = false;
    CookProjectResult result(env.allocator);
    REQUIRE(CookProject(env.allocator, request, result));
    CHECK(result.published && result.cooked == 8);
    REQUIRE(log.Size() > 2);
    CHECK((log[0] == PassRecord{1, PassEvent::Begin}));
    CHECK((log[log.Size() - 1] == PassRecord{1, PassEvent::End}));
    uint32 keys = 0;
    uint32 cooks = 0;
    for (const PassRecord& record : log.View().Slice(1, log.Size() - 2)) {
        CHECK(record.event == PassEvent::Key || record.event == PassEvent::Cook);
        keys += record.event == PassEvent::Key ? 1u : 0u;
        cooks += record.event == PassEvent::Cook ? 1u : 0u;
    }

    CHECK(keys >= 8);
    CHECK(cooks == 8);
}

} // namespace cook_pass_scope_tests_file
