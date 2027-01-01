#include <ShaderWorker/ShaderWorker.h>

#include <Core/Build/BuildInfo.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <DeterministicMath/DeterministicMath.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <Platform/ProcessEntry.h>
#include <ShaderCompilerCommon/ShaderFormatBackend.h>
#include <ShaderCompilerCommon/ShaderWorkerProtocol.h>
#include <ShaderFormatD3D/D3DShaderFormat.h>
#include <ShaderFormatMetal/MetalShaderFormat.h>
#include <ShaderFormatOpenGL/OpenGLShaderFormat.h>
#include <ShaderFormatVulkan/VulkanShaderFormat.h>
#include <ShaderToolLoader/MetalToolchain.h>
#include <ShaderToolLoader/ShaderToolLoader.h>
#include <stdio.h>
#include <string.h>

// 셰이더 컴파일 워커 본체(Docs/Design/ShaderSystem 11절, 11.1절 SC4–SC7)다. 규칙은 공개 헤더
// 주석을 따른다.
namespace rocks::shader {

namespace shader_worker_detail {

constexpr StringView WorkDirectoryOption("--work-dir");
constexpr StringView ParentOption("--parent-pid");
constexpr StringView WorkerOption("--worker");
constexpr StringView KeepInputOption("--keep-input");
constexpr StringView TestHooksOption("--test-hooks");
// u32 10진 자릿수 상한이다.
constexpr usize MaxDecimalDigits = 10;
// "done "·"held "·"child "·"start "·"fail " 뒤 숫자를 붙인 줄의 버퍼다.
constexpr usize ControlReplyBytes = 32;
// 처리기 임시 디렉터리 이름(<work-dir> 아래, SH1e E1)이다.
constexpr char ScratchDirectoryName[] = "Backend";
// worker.log 시간 줄의 버퍼다.
constexpr usize TimingLineBytes = 160;
// worker.log job 줄의 버퍼다(진입점·형식 이름을 담는다 — 넘으면 이름 끝을 자른다).
constexpr usize JobLineBytes = 512;
// ns → ms 변환이다.
constexpr uint64 NanosecondsPerMillisecond = 1000000;

bool ParseUnsigned(StringView text, uint64 limit, uint64& value) noexcept {
    if (text.IsEmpty() || text.ByteCount() > MaxDecimalDigits) {
        return false;
    }

    value = 0;
    for (const char digit : text) {
        if (digit < '0' || digit > '9') {
            return false;
        }

        value = value * 10 + static_cast<uint64>(digit - '0');
    }

    return value <= limit;
}

int32 Exit(ShaderWorkerExit code) noexcept {
    return static_cast<int32>(code);
}

// 표준 입력·출력 통로다. 출력은 줄마다 비운다(관리자가 줄 단위로 읽는다).
class StandardControl final : public ShaderWorkerControl {
public:
    bool ReadLine(char* buffer, usize capacity, usize& bytes) noexcept override {
        bytes = 0;
        if (capacity == 0 || fgets(buffer, static_cast<int>(capacity), stdin) == nullptr) {
            return false;
        }

        bytes = strlen(buffer);
        const bool complete = bytes > 0 && buffer[bytes - 1] == '\n';
        while (bytes > 0 && (buffer[bytes - 1] == '\n' || buffer[bytes - 1] == '\r')) {
            buffer[--bytes] = '\0';
        }

        // 너무 긴 줄의 나머지는 버린다.
        if (!complete) {
            int value = 0;
            while ((value = fgetc(stdin)) != EOF && value != '\n') {
            }
        }

        return true;
    }

    bool WriteLine(StringView text) noexcept override {
        return fwrite(text.Data(), 1, text.ByteCount(), stdout) == text.ByteCount() &&
               fputc('\n', stdout) != EOF && fflush(stdout) == 0;
    }
};

// 워커 한 실행의 상태다.
class Session final {
public:
    Session(const ShaderWorkerArguments& arguments, ShaderWorkerControl& control,
            Allocator& allocator) noexcept
        : arguments_(arguments), control_(control), allocator_(allocator), children_(allocator),
          formats_(allocator) {
    }

    ~Session() noexcept {
        // 띄운 자식(시험 hook)을 정리한다(Process::Close가 자손까지 끝낸다 — 11절 6항).
        children_.Clear();
        (void)log_.Close();
    }

    int32 Run() noexcept {
        OpenLog();
        Log("ShaderCompileWorker started");
        char line[MaxShaderWorkerControlLineBytes];
        usize bytes = 0;
        while (control_.ReadLine(line, sizeof(line), bytes)) {
            uint64 sequence = 0;
            if (!ParseUnsigned(StringView(line, bytes), NumericLimits<uint32>::Max(), sequence)) {
                Log("invalid control line");
                return Announce(Exit(ShaderWorkerExit::GeneralFailure));
            }

            bool endOfInput = false;
            const int32 code = Batch(static_cast<uint32>(sequence), endOfInput);
            if (code != Exit(ShaderWorkerExit::Success)) {
                return Announce(code);
            }

            if (endOfInput) {
                return code;
            }

            if (idleCrash_) {
                CrashNow();
            }
        }

        Log("input closed");
        return Exit(ShaderWorkerExit::Success);
    }

private:
    // 뜻한 종료라고 알린다(`fail <code>`, 16.8절 SSD114). 이 줄이 없으면 채널은 충돌로 본다: 외부
    // 컴파일러의 abort()도 우리 종료 코드와 같은 값으로 끝날 수 있다. 쓰지 못해도 끝낸다.
    int32 Announce(int32 code) noexcept {
        (void)Reply("fail", static_cast<uint64>(code));
        return code;
    }

    // 시험용 충돌이다(접근 위반).
    void CrashNow() noexcept {
        Log("test hook: crash");
        volatile int32* volatile target = crashTarget_;
        *target = 1;
    }

    // --test-hooks 워커가 원문의 표지를 본다.
    bool HasMarker(const ShaderWorkerJob& job, const char* marker) const noexcept {
        return arguments_.testHooks && job.kind == ShaderWorkerJobKind::Compile &&
               job.source.View().Contains(StringView(marker), StringComparison::CaseSensitive);
    }

    bool AnyMarker(const ShaderWorkerRequest& request, const char* marker) const noexcept {
        for (const ShaderWorkerJob& job : request.jobs) {
            if (HasMarker(job, marker)) {
                return true;
            }
        }

        return false;
    }

    // 작업 디렉터리에 흔적을 남긴다. 이미 있으면 false다(한 번만 죽는 시험).
    bool LeaveTrace(const char* name) noexcept {
        char path[MaxShaderWorkerPathBytes];
        bool exists = false;
        platform::File file;
        return Path(name, path) &&
               platform::PhysicalFileSystem().FileExists(path, strlen(path), exists) && !exists &&
               file.Open(path, platform::FileOpenMode::CreateAlways) && file.Close();
    }

    // job을 시작한 뒤 죽는 시험이다.
    void CrashForTest(const ShaderWorkerRequest& request, const ShaderWorkerJob& job) noexcept {
        if (HasMarker(job, worker_test_marker::Abort)) {
            platform::ExitProcessWithoutTeardown(
                static_cast<int>(ShaderWorkerExit::BadFormatVersion));
        }

        if (HasMarker(job, worker_test_marker::Crash) ||
            (request.jobs.Size() > 1 && HasMarker(job, worker_test_marker::CrashInBatch))) {
            CrashNow();
        }
    }

    void OpenLog() noexcept {
        char path[MaxShaderWorkerPathBytes];
        if (Path("worker.log", path)) {
            (void)log_.Open(path, platform::FileOpenMode::CreateAlways);
        }
    }

    // 줄마다 단조 시계 ms를 앞에 붙인다(같은 기기의 관리자 로그와 시간 축을 맞춘다 — 16.4절).
    void Log(const char* message) noexcept {
        if (log_.IsOpen()) {
            char stamp[TimingLineBytes];
            const int written =
                snprintf(stamp, sizeof(stamp), "[%llu] ",
                         static_cast<unsigned long long>(platform::MonotonicNanoseconds() /
                                                         NanosecondsPerMillisecond));
            if (written > 0 && static_cast<usize>(written) < sizeof(stamp)) {
                (void)log_.WriteAll(stamp, static_cast<usize>(written));
            }

            (void)log_.WriteAll(message, strlen(message));
            (void)log_.WriteAll("\n", 1);
        }
    }

    // worker.log에 "<what> in <ms> ms" 한 줄을 남긴다. 시작 비용·첫 컴파일 비용을 구간별로 재는
    // 진단이다(Docs/Design/ShaderSystem 16.4절 시작 비용).
    void LogElapsed(const char* what, uint64 startNanoseconds) noexcept {
        char text[TimingLineBytes];
        const uint64 elapsed = platform::MonotonicNanoseconds() - startNanoseconds;
        const int written =
            snprintf(text, sizeof(text), "%s in %llu ms", what,
                     static_cast<unsigned long long>(elapsed / NanosecondsPerMillisecond));
        if (written > 0 && static_cast<usize>(written) < sizeof(text)) {
            Log(text);
        }
    }

    // job 하나의 시간과 이름 한 줄이다(ShaderSystem 16.7절 SSD111 — 오래 걸린 셰이더를 찾는다).
    void LogJob(const ShaderWorkerJob& job, uint64 elapsedNanoseconds) noexcept {
        char text[JobLineBytes];
        const StringView entry = job.entry.View();
        const StringView format = job.formatId.View();
        // 길면 snprintf가 끝을 잘라 준다(진단 줄이라 잘려도 남긴다).
        const int written = snprintf(
            text, sizeof(text), "job compiled in %llu ms: %.*s %.*s",
            static_cast<unsigned long long>(elapsedNanoseconds / NanosecondsPerMillisecond),
            static_cast<int>(entry.ByteCount()), entry.Data(), static_cast<int>(format.ByteCount()),
            format.Data());
        if (written > 0) {
            Log(text);
        }
    }

    // <work-dir>/<name>이다.
    bool Path(const char* name, char (&out)[MaxShaderWorkerPathBytes]) const noexcept {
        const StringView directory = arguments_.workDirectory;
        const int written =
            snprintf(out, sizeof(out), "%.*s/%s", static_cast<int>(directory.ByteCount()),
                     directory.Data(), name);
        return written > 0 && static_cast<usize>(written) < sizeof(out);
    }

    bool Reply(const char* verb, uint64 value) noexcept {
        char text[ControlReplyBytes];
        const int written =
            snprintf(text, sizeof(text), "%s %llu", verb, static_cast<unsigned long long>(value));
        return written > 0 && control_.WriteLine(StringView(text, static_cast<usize>(written)));
    }

    bool ReplyPair(const char* verb, uint64 first, uint64 second) noexcept {
        char text[ControlReplyBytes];
        const int written = snprintf(text, sizeof(text), "%s %llu %llu", verb,
                                     static_cast<unsigned long long>(first),
                                     static_cast<unsigned long long>(second));
        return written > 0 && control_.WriteLine(StringView(text, static_cast<usize>(written)));
    }

    static bool ReadFile(const char* path, Array<uint8>& bytes) noexcept {
        platform::File file;
        uint64 size = 0;
        if (!file.Open(path, platform::FileOpenMode::ReadExisting) || !file.Size(size) ||
            size > MaxShaderWorkerFileBytes || !bytes.TryResize(static_cast<usize>(size))) {
            return false;
        }

        const platform::FileTransfer read = file.ReadExact(bytes.Data(), bytes.Size());
        return static_cast<bool>(file.Close()) && static_cast<bool>(read.status);
    }

    // 출력을 임시 이름에 다 쓴 뒤 no-replace 이동으로 놓는다(관리자가 덜 쓴 출력을 읽지 않는다).
    bool SaveOutput(uint32 sequence, Span<const uint8> bytes) noexcept {
        char name[ControlReplyBytes];
        char temporary[MaxShaderWorkerPathBytes];
        char final[MaxShaderWorkerPathBytes];
        snprintf(name, sizeof(name), "output.%u.tmp", sequence);
        if (!Path(name, temporary)) {
            return false;
        }

        snprintf(name, sizeof(name), "output.%u", sequence);
        if (!Path(name, final)) {
            return false;
        }

        platform::File file;
        if (!file.Open(temporary, platform::FileOpenMode::CreateAlways)) {
            return false;
        }

        const platform::FileTransfer written = file.WriteAll(bytes.Data(), bytes.Size());
        if (!file.Close() || !written.status) {
            return false;
        }

        return static_cast<bool>(platform::PhysicalFileSystem().Move(temporary, strlen(temporary),
                                                                     final, strlen(final), false));
    }

    int32 Batch(uint32 sequence, bool& endOfInput) noexcept {
        char name[ControlReplyBytes];
        char input[MaxShaderWorkerPathBytes];
        snprintf(name, sizeof(name), "input.%u", sequence);
        Array<uint8> bytes(allocator_);
        if (!Path(name, input) || !ReadFile(input, bytes)) {
            Log("cannot read input file");
            return Exit(ShaderWorkerExit::BadInputFile);
        }

        if (!arguments_.keepInput && !platform::PhysicalFileSystem().Delete(input, strlen(input))) {
            Log("cannot delete input file");
            return Exit(ShaderWorkerExit::CannotDeleteInput);
        }

        const Result<uint32> version =
            ReadShaderWorkerMessageVersion(bytes.View(), ShaderWorkerInputMagic);
        if (!version) {
            Log("input file has no message prefix");
            return Exit(ShaderWorkerExit::BadInputFile);
        }

        if (version.Value() != ShaderWorkerMessageVersion) {
            Log("message version mismatch");
            return Exit(ShaderWorkerExit::BadMessageVersion);
        }

        const uint64 decodeStart = platform::MonotonicNanoseconds();
        ShaderWorkerRequest request(allocator_);
        if (const Result<void> decoded = DecodeShaderWorkerRequest(bytes.View(), request);
            !decoded) {
            Log("cannot decode input file");
            return Exit(decoded.Error() == ErrorCode::OutOfMemory ? ShaderWorkerExit::OutOfMemory
                                                                  : ShaderWorkerExit::BadInputFile);
        }

        if (const int32 checked = CheckHeader(request);
            checked != Exit(ShaderWorkerExit::Success)) {
            return checked;
        }

        LogElapsed("request decoded and checked", decodeStart);

        ShaderWorkerResponse response(allocator_);
        if (request.kind == ShaderWorkerRequestKind::ToolQuery) {
            QueryTools(response);
        } else {
            if (AnyMarker(request, worker_test_marker::CrashBeforeJobs)) {
                CrashNow();
            }

            for (const ShaderWorkerJob& job : request.jobs) {
                auto result = response.jobs.TryEmplaceBack(allocator_);
                if (!result) {
                    return Exit(ShaderWorkerExit::OutOfMemory);
                }

                if (job.kind != ShaderWorkerJobKind::Compile) {
                    if (!Hook(sequence, job, *result.Value(), endOfInput)) {
                        return Exit(ShaderWorkerExit::GeneralFailure);
                    }

                    if (endOfInput) {
                        // Hold 중 입력이 닫혔다(부모 종료) — 출력 없이 끝낸다.
                        return Exit(ShaderWorkerExit::Success);
                    }

                    continue;
                }

                // 도구는 처음 쓸 때 연다. job 시간에 도구 적재가 섞이지 않도록 먼저 연다(실패는
                // CompileJob이 같은 상태로 보고한다).
                if (!toolsTried_) {
                    String ignored(allocator_);
                    (void)Tools(ignored);
                }

                // 워커가 죽으면 채널은 시작했는데 끝나지 않은 job을 의심한다(16.8절 SSD114).
                if (!ReplyPair("start", sequence, response.jobs.Size() - 1)) {
                    return Exit(ShaderWorkerExit::GeneralFailure);
                }

                CrashForTest(request, job);
                if (HasMarker(job, worker_test_marker::Hang)) {
                    if (!Hold(sequence, endOfInput)) {
                        return Exit(ShaderWorkerExit::GeneralFailure);
                    }

                    if (endOfInput) {
                        return Exit(ShaderWorkerExit::Success);
                    }
                }

                const uint64 jobStart = platform::MonotonicNanoseconds();
                CompileJob(job, *result.Value());
                result.Value()->compileNanoseconds = platform::MonotonicNanoseconds() - jobStart;
                LogJob(job, result.Value()->compileNanoseconds);
                // job 하나가 끝날 때마다 진행 줄을 쓴다(SC4 — 결과는 출력 파일로만 받는다).
                if (!ReplyPair("job", sequence, response.jobs.Size() - 1)) {
                    return Exit(ShaderWorkerExit::GeneralFailure);
                }
            }
        }

        if (AnyMarker(request, worker_test_marker::CrashAfterJobsOnce) &&
            LeaveTrace("test-late-crash")) {
            CrashNow();
        }

        idleCrash_ = AnyMarker(request, worker_test_marker::CrashAfterBatchOnce) &&
                     LeaveTrace("test-idle-crash");
        Array<uint8> output(allocator_);
        if (const Result<void> encoded = EncodeShaderWorkerResponse(response, output); !encoded) {
            Log("cannot encode output");
            return Exit(encoded.Error() == ErrorCode::OutOfMemory
                            ? ShaderWorkerExit::OutOfMemory
                            : ShaderWorkerExit::CannotSaveOutput);
        }

        if (!SaveOutput(sequence, output.View())) {
            Log("cannot save output file");
            return Exit(ShaderWorkerExit::CannotSaveOutput);
        }

        return Reply("done", sequence) ? Exit(ShaderWorkerExit::Success)
                                       : Exit(ShaderWorkerExit::GeneralFailure);
    }

    // 머리 대조와 형식 정의 읽기다(SC5·SC6).
    int32 CheckHeader(const ShaderWorkerRequest& request) noexcept {
        const ShaderWorkerHeader& header = request.header;
        if (!(header.toolchain == build::ToolchainFingerprint()) ||
            header.mathVersion != deterministic::Version) {
            Log("toolchain fingerprint or deterministic math version mismatch");
            return Exit(ShaderWorkerExit::BadToolchain);
        }

        if (!(header.toolTable == ShaderToolTableHash())) {
            Log("tool table mismatch");
            return Exit(ShaderWorkerExit::BadToolTable);
        }

        formats_.Clear();

        for (const ShaderWorkerFormat& format : request.formats) {
            ShaderFormatDefinition definition;
            if (!ParseShaderFormatDefinition(format.bytes.View(), format.id.View(), definition) ||
                !formats_.TryPushBack(definition)) {
                Log("invalid format definition in input");
                return Exit(ShaderWorkerExit::BadInputFile);
            }
        }

        for (const ShaderWorkerProcessorVersion& processor : header.processors) {
            const ShaderFormatDefinition* definition = FindFormat(StringView(processor.formatId));
            if (definition == nullptr || definition->moduleVersion != processor.version) {
                Log("processor version table does not match the format definitions");
                return Exit(ShaderWorkerExit::BadInputFile);
            }

            ShaderFormatBackend* backend = Backend(definition->module);
            if (backend != nullptr && backend->ProcessorVersion() != processor.version) {
                Log("shader format processor version mismatch");
                return Exit(ShaderWorkerExit::BadFormatVersion);
            }
        }

        return Exit(ShaderWorkerExit::Success);
    }

    const ShaderFormatDefinition* FindFormat(StringView id) const noexcept {
        for (usize index = 0; index < formats_.Size(); ++index) {
            if (formats_[index].Id() == id) {
                return &formats_[index];
            }
        }

        return nullptr;
    }

    ShaderFormatBackend* Backend(ShaderFormatModule module) noexcept {
        switch (module) {
        case ShaderFormatModule::D3D:
            return &d3d_;
        case ShaderFormatModule::Vulkan:
            return &vulkan_;
        case ShaderFormatModule::Metal:
            return &metal_;
        case ShaderFormatModule::OpenGL:
            return &opengl_;
        }

        return nullptr;
    }

    // Metal 도구(system 도구)를 처음 쓸 때 찾는다(워커 수명 동안 고정 — 도구 조회와 컴파일이 같은
    // 경로를 쓴다, SH1e E7).
    const MetalToolchain& Metal() noexcept {
        if (!metalTried_) {
            metalTried_ = true;
            // Xcode(MetalToolchain)가 없는 Mac 개발 환경은 MSL 소스를 내고 장치가 컴파일한다.
            LocateMetalToolchainOrSourceFallback(metalToolchain_);
        }

        return metalToolchain_;
    }

    // 처리기 임시 디렉터리(<work-dir>/Backend)를 처음 쓸 때 만든다(SH1e E1). 실패하면 빈 값이다.
    StringView Scratch() noexcept {
        if (!scratchTried_) {
            scratchTried_ = true;
            if (Path(ScratchDirectoryName, scratch_) &&
                platform::MakeDirectoryTree(platform::PhysicalFileSystem(), scratch_,
                                            strlen(scratch_))) {
                scratchReady_ = true;
            }
        }

        return scratchReady_ ? StringView(scratch_) : StringView();
    }

    // 도구를 처음 쓸 때 연다(워커 수명 동안 연 채로 둔다).
    const ShaderToolSet* Tools(String& failure) noexcept {
        if (!toolsTried_) {
            toolsTried_ = true;
            char root[MaxShaderToolPathBytes];
            usize rootBytes = 0;
            if (!GetShaderToolStoreRoot(root, sizeof(root), rootBytes)) {
                toolStatus_.code = ShaderToolLoadCode::UnsupportedHost;
            } else {
                const uint64 openStart = platform::MonotonicNanoseconds();
                toolStatus_ = tools_.Open(root, rootBytes);
                LogElapsed("shader tools verified and loaded", openStart);
            }
        }

        if (tools_.IsOpen()) {
            return &tools_;
        }

        (void)failure.TryAppend(toolStatus_.tool != nullptr ? StringView(toolStatus_.tool)
                                                            : StringView("shader tools"));
        (void)failure.TryAppend(" ");
        (void)failure.TryAppend(ShaderToolLoadCodeName(toolStatus_.code));
        (void)failure.TryAppend(": ");
        (void)failure.TryAppend(ShaderToolLoadMessage(toolStatus_.code));
        return nullptr;
    }

    void CompileJob(const ShaderWorkerJob& job, ShaderWorkerJobResult& result) noexcept {
        const ShaderFormatDefinition* format = FindFormat(job.formatId.View());
        if (format == nullptr) {
            FailShaderJob(result, ShaderWorkerJobStatus::ToolError,
                          "the job's format definition is missing from the request",
                          job.formatId.View());
            return;
        }

        ShaderFormatBackend* backend = Backend(format->module);
        if (backend == nullptr) {
            FailShaderJob(result, ShaderWorkerJobStatus::UnsupportedCapability,
                          "this shader compile worker has no processor for the format",
                          format->Id());
            return;
        }

        String failure(allocator_);
        const ShaderToolSet* tools = Tools(failure);
        if (tools == nullptr) {
            FailShaderJob(result, ShaderWorkerJobStatus::ToolError,
                          "shader tools are not available", failure.View());
            return;
        }

        ShaderBackendContext context;
        context.tools = tools;
        if (format->module == ShaderFormatModule::Metal) {
            context.metal = &Metal();
            context.scratchDirectory = Scratch();
        }

        backend->Compile(*format, job, context, result);
    }

    // 저장소 도구마다 열어 확인하고 system 도구(Apple MetalToolchain) 지문을 채운다(11절 3항,
    // SH1e E7).
    void QueryTools(ShaderWorkerResponse& response) noexcept {
        char root[MaxShaderToolPathBytes];
        usize rootBytes = 0;
        const bool hasStore =
            static_cast<bool>(GetShaderToolStoreRoot(root, sizeof(root), rootBytes));
        for (const ShaderTool& tool : ShaderTools()) {
            if (tool.origin == ShaderToolOrigin::System) {
                auto system = response.systemTools.TryEmplaceBack(allocator_);
                if (system) {
                    (void)system.Value()->name.TryAssign(StringView(tool.name));
                    if (StringView(tool.name) == StringView(MetalToolName)) {
                        FillMetal(*system.Value());
                    }
                }

                continue;
            }

            auto check = response.tools.TryEmplaceBack(allocator_);
            if (!check) {
                return;
            }

            (void)check.Value()->name.TryAssign(StringView(tool.name));
            if (!hasStore) {
                check.Value()->state = ShaderWorkerToolState::UnsupportedHost;
                continue;
            }

            ShaderToolLibrary library;
            const ShaderToolLoadStatus opened = library.Open(tool, root, rootBytes);
            switch (opened.code) {
            case ShaderToolLoadCode::Success:
                check.Value()->state = ShaderWorkerToolState::Ready;
                break;
            case ShaderToolLoadCode::NotBootstrapped:
                check.Value()->state = ShaderWorkerToolState::NotBootstrapped;
                break;
            case ShaderToolLoadCode::DigestMismatch:
                check.Value()->state = ShaderWorkerToolState::DigestMismatch;
                break;
            case ShaderToolLoadCode::UnsupportedHost:
                check.Value()->state = ShaderWorkerToolState::UnsupportedHost;
                break;
            default:
                check.Value()->state = ShaderWorkerToolState::Failed;
                break;
            }

            (void)library.Close();
        }
    }

    void FillMetal(ShaderWorkerSystemTool& system) noexcept {
        static_assert(MetalToolExecutables == ShaderWorkerSystemToolExecutables,
                      "Metal fingerprint executables must match the worker message");
        const MetalToolchain& metal = Metal();
        if (!metal.found || !system.version.TryAssign(StringView(metal.version))) {
            return;
        }

        // Metal 도구 정체는 시스템 도구 파일의 SHA-256이다(Docs/Design/ContentHash.ko.md CH5 (5)).
        // 워커 메시지·job 키는 32 byte 불투명 칸으로 나른다.
        static_assert(Sha256Digest::Bytes == ContentHash::Bytes,
                      "tool identity cells are 32 bytes");
        for (usize index = 0; index < MetalToolExecutables; ++index) {
            platform::MemoryCopy(system.executables[index].bytes, metal.sha256[index].bytes,
                                 ContentHash::Bytes);
        }

        system.found = true;
    }

    // 시험 hook(SC7)이다. false는 제어 통로 실패다.
    bool Hook(uint32 sequence, const ShaderWorkerJob& job, ShaderWorkerJobResult& result,
              bool& endOfInput) noexcept {
        if (!arguments_.testHooks) {
            FailShaderJob(result, ShaderWorkerJobStatus::ToolError,
                          "test hook jobs need a worker started with --test-hooks");
            return true;
        }

        switch (job.kind) {
        case ShaderWorkerJobKind::Crash:
            CrashNow();
            return false;
        case ShaderWorkerJobKind::Assert:
            Log("test hook: assert");
            platform::Fatal("ShaderCompileWorker test hook assert");
        case ShaderWorkerJobKind::SpawnChild:
            if (!SpawnChild(job, result)) {
                return true;
            }

            return Hold(sequence, endOfInput);
        case ShaderWorkerJobKind::Hold:
            return Hold(sequence, endOfInput);
        case ShaderWorkerJobKind::Compile:
            break;
        }

        return true;
    }

    // `held <seq>`를 쓰고 다음 입력 줄(내용은 보지 않는다)까지 막힌다. EOF면 endOfInput이다.
    bool Hold(uint32 sequence, bool& endOfInput) noexcept {
        if (!Reply("held", sequence)) {
            return false;
        }

        char line[MaxShaderWorkerControlLineBytes];
        usize bytes = 0;
        endOfInput = !control_.ReadLine(line, sizeof(line), bytes);
        return true;
    }

    bool SpawnChild(const ShaderWorkerJob& job, ShaderWorkerJobResult& result) noexcept {
        if (job.hookArguments.IsEmpty()) {
            FailShaderJob(result, ShaderWorkerJobStatus::ToolError,
                          "SpawnChild needs an executable");
            return false;
        }

        Array<platform::ProcessArgument> arguments(allocator_);
        for (usize index = 1; index < job.hookArguments.Size(); ++index) {
            const String& argument = job.hookArguments[index];
            if (!arguments.TryPushBack({argument.Data(), argument.ByteCount()})) {
                return false;
            }
        }

        platform::ProcessStartInfo info;
        info.executable = job.hookArguments[0].Data();
        info.executableBytes = job.hookArguments[0].ByteCount();
        info.arguments = arguments.Data();
        info.argumentCount = arguments.Size();
        info.input = platform::ProcessStreamMode::Null;
        info.output = platform::ProcessStreamMode::Null;
        info.error = platform::ProcessStreamMode::Null;
        auto child = children_.TryEmplaceBack();
        if (!child || !child.Value()->Start(info)) {
            FailShaderJob(result, ShaderWorkerJobStatus::ToolError, "cannot start the child probe");
            return false;
        }

        return Reply("child", child.Value()->Id());
    }

    const ShaderWorkerArguments& arguments_;
    ShaderWorkerControl& control_;
    Allocator& allocator_;
    platform::File log_;
    Array<platform::Process> children_;
    Array<ShaderFormatDefinition> formats_;
    ShaderToolSet tools_;
    ShaderToolLoadStatus toolStatus_;
    bool toolsTried_ = false;
    D3DShaderFormatBackend d3d_;
    VulkanShaderFormatBackend vulkan_;
    OpenGLShaderFormatBackend opengl_;
    MetalShaderFormatBackend metal_;
    MetalToolchain metalToolchain_;
    bool metalTried_ = false;
    char scratch_[MaxShaderWorkerPathBytes] = {};
    bool scratchTried_ = false;
    bool scratchReady_ = false;
    // Crash hook이 쓰는 주소(null)다.
    int32* crashTarget_ = nullptr;
    // 이 묶음을 알린 뒤 죽는다(시험 표지 CrashAfterBatchOnce).
    bool idleCrash_ = false;
};

} // namespace shader_worker_detail

ShaderWorkerControl& StandardShaderWorkerControl() noexcept {
    static shader_worker_detail::StandardControl control;
    return control;
}

bool ParseShaderWorkerArguments(Span<const StringView> arguments,
                                ShaderWorkerArguments& out) noexcept {
    using namespace shader_worker_detail;
    out = ShaderWorkerArguments{};
    bool hasDirectory = false;
    bool hasParent = false;
    bool hasWorker = false;
    for (usize index = 0; index < arguments.Size(); ++index) {
        const StringView argument = arguments[index];
        const bool hasValue = index + 1 < arguments.Size();
        uint64 number = 0;
        if (argument == WorkDirectoryOption && hasValue && !hasDirectory &&
            !arguments[index + 1].IsEmpty() &&
            arguments[index + 1].ByteCount() < MaxShaderWorkerPathBytes) {
            out.workDirectory = arguments[++index];
            hasDirectory = true;
        } else if (argument == ParentOption && hasValue && !hasParent &&
                   ParseUnsigned(arguments[index + 1], NumericLimits<uint32>::Max(), number)) {
            out.parentProcessId = static_cast<uint32>(number);
            hasParent = true;
            ++index;
        } else if (argument == WorkerOption && hasValue && !hasWorker &&
                   ParseUnsigned(arguments[index + 1], NumericLimits<uint32>::Max(), number)) {
            out.worker = static_cast<uint32>(number);
            hasWorker = true;
            ++index;
        } else if (argument == KeepInputOption && !out.keepInput) {
            out.keepInput = true;
        } else if (argument == TestHooksOption && !out.testHooks) {
            out.testHooks = true;
        } else {
            return false;
        }
    }

    return hasDirectory && hasParent && hasWorker;
}

int32 RunShaderWorker(const ShaderWorkerArguments& arguments, ShaderWorkerControl& control,
                      Allocator& allocator) noexcept {
    shader_worker_detail::Session session(arguments, control, allocator);
    return session.Run();
}

} // namespace rocks::shader
