#include "SweepMain.h"

#include <Core/CompanionProgram.h>
#include <Core/FileRead.h>
#include <Core/Text/Path.h>
#include <Launch/EntryPoint.h>
#include <NetBotTool/NetBotArguments.h>
#include <NetBotTool/NetSweep.h>
#include <NetBotTool/NetSweepMachine.h>
#include <Platform/Path.h>
#include <Platform/Process.h>
#include <Platform/StandardStream.h>

namespace {

using namespace rocks;
using namespace rocks::net;

constexpr int ExitNotClean = 1;
constexpr int ExitUsage = 2;
constexpr uint64 MaxPlanBytes = 1ull << 20;
constexpr usize MaxPathBytes = 4'096;

void WriteLine(platform::StandardStream stream, StringView line) noexcept {
    StringBuilder<> text(NetAllocator());
    if (text.TryAppendFormat("{}\n", line)) {
        (void)platform::WriteStandardStream(stream, text.View().Data(), text.ByteCount());
    }
}

template <class... Args>
void Complain(StringView format, const Args&... args) noexcept {
    StringBuilder<> text(NetAllocator());
    (void)text.TryAppend("NetBot: ");
    (void)text.TryAppendFormat(format, args...);
    WriteLine(platform::StandardStream::Error, text.View());
}

class Machine final : public NetSweepMachine {
public:
    bool IsStopRequested() noexcept override {
        return launch::IsTerminationRequested();
    }

    void Say(StringView line) noexcept override {
        WriteLine(platform::StandardStream::Output, line);
    }
};

// 측정 파일을 읽는다. 틀린 곳을 적고 거짓이다.
bool ReadPlan(StringView path, NetSweepPlan& plan) noexcept {
    Array<uint8> bytes(NetAllocator());
    bool existed = false;
    auto read = ReadWholeFile(platform::PhysicalFileSystem(), path, MaxPlanBytes, bytes, existed);
    if (!read || !existed) {
        Complain("{} could not be read: {}", path,
                 ErrorCodeName(read ? ErrorCode::NotFound : read.Error()));
        return false;
    }

    StringBuilder<> why(NetAllocator());
    const StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    if (!TryReadNetSweepPlan(text, plan, why)) {
        Complain("{}, {}", path, why.View());
        return false;
    }

    return true;
}

// 이름뿐이면 함께 빌드한 프로그램을, 아니면 그 경로를 program에 담는다.
bool FindServer(const NetSweepPlan& plan, char (&buffer)[MaxPathBytes],
                StringView& program) noexcept {
    program = plan.program.View();
    if (program.Contains("/") || program.Contains("\\")) {
        return true;
    }

    if (!FindCompanionProgram(program, buffer, sizeof(buffer))) {
        Complain("{} was not built next to this program", program);
        return false;
    }

    program = StringView(buffer);
    return true;
}

// 서버는 자기 작업 폴더를 바꾸기도 하므로 온전한 경로를 준다.
Result<String> MakeOutputPath(StringView path) noexcept {
    char buffer[MaxPathBytes];
    usize bytes = 0;
    if (!platform::GetStandardDirectory(platform::StandardDirectory::Working, buffer,
                                        sizeof(buffer), bytes)) {
        return Result<String>::Failure(ErrorCode::NotFound);
    }

    return Path::MakeAbsolute(NetAllocator(), StringView(buffer, bytes), path);
}

} // namespace

int RunSweepMain(Span<const StringView> arguments) noexcept {
    StringView rejected;
    auto parsed = ParseNetSweepArguments(arguments, rejected);
    if (!parsed) {
        Complain("{} is missing, wrong or given twice", rejected);
        WriteLine(platform::StandardStream::Error, NetBotUsage());
        return ExitUsage;
    }

    NetSweepPlan plan;
    char serverPath[MaxPathBytes];
    char botPath[MaxPathBytes];
    StringView server;
    if (!ReadPlan(parsed.Value().planPath, plan) || !FindServer(plan, serverPath, server)) {
        return ExitUsage;
    }

    usize botBytes = 0;
    if (!platform::GetExecutablePath(botPath, sizeof(botPath), botBytes)) {
        Complain("the path of this program could not be read");
        return ExitNotClean;
    }

    auto output = MakeOutputPath(parsed.Value().outputPath);
    if (!output) {
        Complain("{} is not a folder: {}", parsed.Value().outputPath,
                 ErrorCodeName(output.Error()));
        return ExitUsage;
    }

    const NetSweepDesc desc{.plan = &plan,
                            .output = output.Value().View(),
                            .commit = parsed.Value().commit,
                            .serverProgram = server,
                            .botProgram = StringView(botPath, botBytes)};
    Machine machine;
    NetSweepRecord record;
    if (auto swept = RunNetSweep(desc, machine, record); !swept) {
        if (swept.Error() == ErrorCode::AlreadyExists) {
            Complain("{} is not empty", desc.output);
            return ExitUsage;
        }

        Complain("the sweep could not go on: {}", ErrorCodeName(swept.Error()));
        return ExitNotClean;
    }

    if (!record.ended.IsEmpty()) {
        Complain("the sweep ended early: {}", record.ended.View());
    }

    return record.IsClean() ? 0 : ExitNotClean;
}
