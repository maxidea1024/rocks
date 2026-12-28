#include <Core/Result.h>
#include <Launch/EntryPoint.h>
#include <Platform/File.h>
#include <Platform/StandardStream.h>
#include <SparksTools/DebugAdapter.h>
#include <SparksTools/LanguageServer.h>

// 편집기를 돕는 Sparks 프로그램이다(Docs/Design/SparksTools/06-LanguageServer.ko.md 10.1절 — LC8e).
// 첫 인자가 `dap`이면 디버그 어댑터(Docs/Design/SparksDebugger.ko.md 6절), 아니면 언어 서버다. 일은
// SparksTools가 하고 이 프로그램은 표준 입력·출력·오류(SE-B7)를 잇는다.
namespace {

using namespace rocks;

// 표준 스트림 채널이다.
class StandardChannel final : public sparks::tools::MessageChannel {
public:
    Result<usize> Read(Span<char> buffer) noexcept override {
        const platform::FileTransfer read =
            platform::ReadStandardInput(buffer.Data(), buffer.Size());
        if (read.status.code == platform::FileCode::EndOfFile) {
            return Result<usize>::Success(0);
        }

        return read.status ? Result<usize>::Success(read.bytes)
                           : Result<usize>::Failure(ErrorCode::DependencyFailed);
    }

    Result<void> Write(StringView bytes) noexcept override {
        const platform::FileTransfer written = platform::WriteStandardStream(
            platform::StandardStream::Output, bytes.Data(), bytes.ByteCount());
        return written.status ? Result<void>::Success()
                              : Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    void Log(StringView line) noexcept override {
        static_cast<void>(platform::WriteStandardStream(platform::StandardStream::Error,
                                                        line.Data(), line.ByteCount()));
    }
};

// 실행 본문이다(Launch 공통 실행 계층이 크래시 수집·명령줄 캡처 뒤 부른다).
int RunMain(launch::ApplicationContext& context) noexcept {
    StandardChannel channel;
    const Span<const StringView> arguments = context.Arguments();
    if (!arguments.IsEmpty() && arguments[0] == "dap") {
        return sparks::tools::RunDebugAdapter(context.DefaultAllocator(),
                                              platform::PhysicalFileSystem(),
                                              arguments.Slice(1, arguments.Size() - 1), channel);
    }

    return sparks::tools::RunLanguageServer(context.DefaultAllocator(),
                                            platform::PhysicalFileSystem(), arguments, channel);
}

const launch::ApplicationDescription& Describe() noexcept {
    static constexpr launch::ApplicationDescription Description{
        .name = "SparksLsp", .kind = launch::ApplicationKind::Tool, .run = &RunMain};
    return Description;
}

} // namespace

ROCKS_IMPLEMENT_APPLICATION(Describe)
