#include "ShaderManagerTestSupport.h"

#include <Base/InitializerList.h>
#include <ShaderCompiler/DevelopmentShaderStatistics.h>
#include <TestSupport/Test.h>
#include <string.h>

// 셰이더 명령 수를 묻고 받는 표의 시험이다(Docs/Design/ShaderSystem 16.3절 SSD104).
using namespace rocks;

namespace shader_statistics_table_tests_file {

using namespace rocks::shader;
using namespace rocks::shader_manager_test;

namespace {

using RequestPtr = SharedPtr<const ShaderStatisticsRequest>;

// 물음 둘의 목록이다.
struct RequestPair {
    RequestPtr items[2];

    Span<const RequestPtr> View() const noexcept {
        return items;
    }
};

// 셰이더 집합 set, 형식 format, 셰이더 타입 해시 type인 칸 하나의 물음이다. 실패하면 null이다.
RequestPtr MakeRequest(uint8 set, StringView format = "D3D12_SM6", uint64 type = 1) noexcept {
    MaterialShaderBundle bundle;
    bundle.formatId = format;
    memset(bundle.shaderSetId.bytes, set, sizeof(bundle.shaderSetId.bytes));
    bundle.materialSource = "float4 MaterialColor();";
    auto copied = MakeDevelopmentMaterialBundle(TestAllocator(), bundle);
    auto request = SharedPtr<ShaderStatisticsRequest>::TryMake(TestAllocator(), TestAllocator());
    if (!copied || !request ||
        !request.Value()->slots.TryPushBack(MaterialShaderSlot{.types = {type}})) {
        return nullptr;
    }

    request.Value()->bundle = Move(copied.Value());
    return RequestPtr(Move(request.Value()));
}

// 명령 수가 instructions인 칸 하나의 답이다. 실패하면 null이다.
SharedPtr<const ShaderStatisticsAnswer> MakeAnswer(uint32 instructions) noexcept {
    auto answer = SharedPtr<ShaderStatisticsAnswer>::TryMake(TestAllocator(), TestAllocator());
    if (!answer) {
        return nullptr;
    }

    MaterialShaderSlotResult slot(TestAllocator());
    slot.status = MaterialShaderSlotStatus::Counted;
    slot.statistics.instructions = instructions;
    if (!answer.Value()->slots.TryPushBack(Move(slot))) {
        return nullptr;
    }

    return SharedPtr<const ShaderStatisticsAnswer>(Move(answer.Value()));
}

// 다음 물음에 답한다. 물음이 없으면 거짓이다.
bool AnswerNext(DevelopmentShaderStatisticsTable& table, uint32 instructions) noexcept {
    const Optional<ShaderStatisticsTicket> ticket = table.Next();
    return ticket && table.Complete(*ticket, MakeAnswer(instructions));
}

// request의 답에 적힌 명령 수다. 답이 없으면 0이다.
uint32 InstructionsOf(const DevelopmentShaderStatisticsTable& table,
                      const RequestPtr& request) noexcept {
    const auto answer = table.Find(*request);
    return answer ? answer->slots[0].statistics.instructions : 0;
}

} // namespace

// 앞 요청부터 답하고, 다시 올린 목록에서 같은 물음의 답은 남고 빠진 물음의 답은 사라진다.
TEST(ShaderStatisticsTable_KeepsAnswersOfTheSameRequest) {
    DevelopmentShaderStatisticsTable table(TestAllocator());
    const uint64 client = table.AddClient();
    REQUIRE(client != 0);
    const RequestPtr first = MakeRequest(1);
    const RequestPtr second = MakeRequest(2);
    REQUIRE(first && second);
    CHECK(!table.Next());
    const uint64 empty = table.Revision();
    REQUIRE(table.Submit(client, RequestPair{{first, second}}.View()));
    CHECK(table.Revision() > empty);
    CHECK(!table.Find(*first));

    REQUIRE(table.Next());
    CHECK(table.Next()->request == first);
    const uint64 asked = table.Revision();
    REQUIRE(AnswerNext(table, 11));
    CHECK(table.Revision() > asked);
    CHECK(InstructionsOf(table, first) == 11);
    CHECK(table.Next()->request == second);
    REQUIRE(AnswerNext(table, 22));
    CHECK(!table.Next());

    // 새로 번역한 같은 묶음은 다른 객체여도 같은 물음이다.
    const RequestPtr again = MakeRequest(1);
    const RequestPtr third = MakeRequest(3);
    REQUIRE(again && third);
    REQUIRE(table.Submit(client, RequestPair{{third, again}}.View()));
    CHECK(InstructionsOf(table, again) == 11);
    CHECK(!table.Find(*second));
    CHECK(table.Next()->request == third);
}

// 형식, 셰이더 집합, 칸 가운데 하나라도 다르면 다른 물음이다.
TEST(ShaderStatisticsTable_TellsRequestsApart) {
    const RequestPtr base = MakeRequest(1);
    const RequestPtr same = MakeRequest(1);
    const RequestPtr otherSet = MakeRequest(2);
    const RequestPtr otherFormat = MakeRequest(1, "VULKAN_SM5");
    const RequestPtr otherSlot = MakeRequest(1, "D3D12_SM6", 2);
    REQUIRE(base && same && otherSet && otherFormat && otherSlot);
    CHECK(base->IsSame(*same));
    CHECK(!base->IsSame(*otherSet));
    CHECK(!base->IsSame(*otherFormat));
    CHECK(!base->IsSame(*otherSlot));
}

// 창 둘이 같은 것을 물으면 답 하나를 함께 쓰고, 한 창을 닫아도 다른 창의 것은 남는다.
TEST(ShaderStatisticsTable_ClientsShareAnswers) {
    DevelopmentShaderStatisticsTable table(TestAllocator());
    const uint64 first = table.AddClient();
    const uint64 second = table.AddClient();
    REQUIRE(first != second);
    const RequestPtr shared = MakeRequest(1);
    const RequestPtr own = MakeRequest(2);
    REQUIRE(shared && own);
    REQUIRE(table.Submit(first, RequestPair{{shared, own}}.View()));
    REQUIRE(AnswerNext(table, 5));
    REQUIRE(table.Submit(second, Span<const RequestPtr>(&shared, 1)));
    table.RemoveClient(first);
    CHECK(InstructionsOf(table, shared) == 5);
    CHECK(!table.Next());
    table.RemoveClient(second);
    CHECK(!table.Find(*shared));
}

// 거둔 물음의 답과 원문이 바뀌기 전에 시작한 답은 버린다. 원문이 바뀌면 받은 답도 다시 묻는다.
TEST(ShaderStatisticsTable_DropsLateAnswers) {
    DevelopmentShaderStatisticsTable table(TestAllocator());
    const uint64 client = table.AddClient();
    const RequestPtr request = MakeRequest(1);
    REQUIRE(request);
    REQUIRE(table.Submit(client, Span<const RequestPtr>(&request, 1)));
    const Optional<ShaderStatisticsTicket> removed = table.Next();
    REQUIRE(removed);
    REQUIRE(table.Submit(client, {}));
    const uint64 withdrawn = table.Revision();
    REQUIRE(table.Complete(*removed, MakeAnswer(1)));
    CHECK(!table.Find(*request) && table.Revision() == withdrawn);

    REQUIRE(table.Submit(client, Span<const RequestPtr>(&request, 1)));
    const Optional<ShaderStatisticsTicket> stale = table.Next();
    REQUIRE(stale);
    table.Invalidate();
    REQUIRE(table.Complete(*stale, MakeAnswer(2)));
    CHECK(!table.Find(*request));
    REQUIRE(AnswerNext(table, 3));
    CHECK(InstructionsOf(table, request) == 3);
    const uint64 answered = table.Revision();
    table.Invalidate();
    CHECK(!table.Find(*request) && table.Revision() > answered);
    CHECK(table.Next()->request == request);
}

TEST(ShaderStatisticsTable_ReportsWhetherItIsServed) {
    DevelopmentShaderStatisticsTable table(TestAllocator());
    CHECK(!table.IsServed());
    const uint64 before = table.Revision();
    CHECK(!table.WaitForChange(before, 0));
    table.SetServed(true);
    CHECK(table.IsServed() && table.WaitForChange(before, 0));
    const uint64 served = table.Revision();
    table.SetServed(true);
    CHECK(table.Revision() == served);
    table.SetServed(false);
    CHECK(!table.IsServed() && table.Revision() > served);
}

// 잘못된 인자는 표를 바꾸지 않는다.
TEST(ShaderStatisticsTable_RejectsInvalidArguments) {
    DevelopmentShaderStatisticsTable table(TestAllocator());
    const uint64 client = table.AddClient();
    const RequestPtr request = MakeRequest(1);
    REQUIRE(request);
    REQUIRE(table.Submit(client, Span<const RequestPtr>(&request, 1)));
    const uint64 revision = table.Revision();
    const RequestPtr null;
    CHECK(table.Submit(client, Span<const RequestPtr>(&null, 1)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(table.Submit(0, {}).Error() == ErrorCode::InvalidArgument);
    CHECK(table.Complete(ShaderStatisticsTicket{}, MakeAnswer(1)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(table.Complete(*table.Next(), nullptr).Error() == ErrorCode::InvalidArgument);
    CHECK(table.Revision() == revision && table.Next());
}

} // namespace shader_statistics_table_tests_file
