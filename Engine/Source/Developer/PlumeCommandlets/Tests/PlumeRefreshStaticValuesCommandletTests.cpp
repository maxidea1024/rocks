#include <AssetCommandlets/AssetCommandletSupport.h>
#include <Base/InitializerList.h>
#include <Core/Commandlet/Commandlet.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <PlumeCommandlets/PlumeRefreshStaticValuesCommandlet.h>
#include <TestSupport/Test.h>

// plume-refresh-static-values 인수 시험이다(Docs/Design/Plume/10-Renderers/
// 10.19-Pu6dMaterialContract.ko.md 10.19.4.4절): 사용법 위반(시스템 없음·빈 인수·--apply 둘·같은
// 옵션 둘·모르는 옵션)은 2와 표준 오류의 사용법, 도움말은 0과 표준 출력의 사용법이다. 칸 맞추기는
// PlumeRendererCookOut_RefreshStaticValues가 본다.
namespace rocks::plume_refresh_static_values_commandlet_tests_file {

namespace {

using namespace rocks::commandlet_host;

struct RefreshRun {
    explicit RefreshRun(Allocator& allocator) noexcept : out(allocator), error(allocator) {
        context.allocator = &allocator;
    }

    static Result<void> Write(void* state, CommandletStream stream, StringView text) noexcept {
        RefreshRun& run = *static_cast<RefreshRun*>(state);
        return (stream == CommandletStream::Output ? run.out : run.error).TryAppend(text);
    }

    int32 Call(std::initializer_list<StringView> args) noexcept {
        out.Clear();
        error.Clear();
        CommandletOutput output{&RefreshRun::Write, this};
        auto ran = RunPlumeRefreshStaticValuesCommand(
            &context, Span<const StringView>(args.begin(), args.size()), output);
        return ran ? ran.Value() : -1;
    }

    AssetCommandContext context;
    String out;
    String error;
};

bool StartsWithUsage(const String& text) noexcept {
    return text.View().StartsWith("usage: plume-refresh-static-values",
                                  StringComparison::CaseSensitive);
}

} // namespace

TEST(PlumeRefreshStaticValuesCommand_Usage) {
    SystemAllocator allocator;
    RefreshRun run(allocator);
    CHECK(run.Call({}) == 2);
    CHECK(StartsWithUsage(run.error));
    CHECK(run.out.IsEmpty());
    CHECK(run.Call({"--apply"}) == 2);
    CHECK(run.Call({""}) == 2);
    CHECK(run.Call({"/Game/FX/Sparks", "--apply", "--apply"}) == 2);
    CHECK(run.Call({"/Game/FX/Sparks", "--project=a", "--project=b"}) == 2);
    CHECK(run.Call({"/Game/FX/Sparks", "--wait=1", "--wait=2"}) == 2);
    CHECK(run.Call({"/Game/FX/Sparks", "--force"}) == 2);
    CHECK(StartsWithUsage(run.error));

    CHECK(run.Call({"--help"}) == 0);
    CHECK(StartsWithUsage(run.out));
    CHECK(run.error.IsEmpty());
}

} // namespace rocks::plume_refresh_static_values_commandlet_tests_file
