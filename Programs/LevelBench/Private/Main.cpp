#include <Compression/Compression.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelBody.h>
#include <Launch/EntryPoint.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Object/ConstructionContext.h>
#include <Object/ModuleTypeRegistrations.h>
#include <Object/TypeRegistry.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/Memory.h>
#include <World/Actor.generated.h>
#include <World/LevelSaveChecks.h>
#include <World/World.h>
#include <stdio.h>

// 레벨 본문 규모 측정 도구다(Docs/Design/LevelPackage 2.6절 LevelGraphLimits 확정 — LP2). Actor
// 수 N인 Level 하나를 만들어 단계마다 시간과 byte를 잰다:
// - encode editor·cooked: EncodeLevelBody(Editor·Cooked)와 본문 byte
// - begin·validate·adopt: 다른 World로 BeginLevelBody(Editor)·ValidateWorldBody·AdoptLevelBody
// - check editorSave·cook: ValidateLevelForSave(EditorSave — 두 구성으로 훑는다·Cook)(저장·쿠킹 전
// 검증
//   비용 — LP3e)
// - zstd: Cooked 본문의 기본 Zstd 압축 크기·시간(sidecar 무압축 비용 — LP4)
// - peak: 해석·편입 동안 늘어난 살아 있는 할당 byte의 최대(이미 쥔 본문 byte 위로 — 할당자 집계)
// 할당자는 해제가 O(1)이고 살아 있는 byte와 그 최대를 센다.
//
// 사용: LevelBench [--actors N]...
namespace {

using namespace rocks;

class BenchAllocator final : public Allocator {
public:
    Result<void*> Allocate(usize bytes, usize alignment, uint32) noexcept override {
        if (bytes == 0) {
            return Result<void*>::Success(nullptr);
        }

        // 앞자리에 크기와 앞자리 폭을 둔다.
        const usize header = 2 * sizeof(usize);
        const usize prefix = alignment > header ? alignment : header;
        void* base = platform::AlignedAllocate(bytes + prefix, prefix);
        if (base == nullptr) {
            return Result<void*>::Failure(ErrorCode::OutOfMemory);
        }

        uint8* user = static_cast<uint8*>(base) + prefix;
        reinterpret_cast<usize*>(user)[-1] = prefix;
        reinterpret_cast<usize*>(user)[-2] = bytes;
        ++allocations_;
        live_ += bytes;
        peak_ = live_ > peak_ ? live_ : peak_;
        return Result<void*>::Success(user);
    }

    Result<void> Deallocate(void* address) noexcept override {
        if (address == nullptr) {
            return Result<void>::Success();
        }

        uint8* user = static_cast<uint8*>(address);
        const usize prefix = reinterpret_cast<usize*>(user)[-1];
        live_ -= reinterpret_cast<usize*>(user)[-2];
        --allocations_;
        platform::AlignedFree(user - prefix);
        return Result<void>::Success();
    }

    uint64 Allocations() const noexcept {
        return allocations_;
    }

    uint64 Live() const noexcept {
        return live_;
    }

    // 최대 값을 지금 살아 있는 byte로 되돌린다(구간 측정의 시작).
    void ResetPeak() noexcept {
        peak_ = live_;
    }

    uint64 Peak() const noexcept {
        return peak_;
    }

private:
    // 측정은 한 스레드다(World·본문 해석 모두 이 스레드 — worker 없음).
    uint64 allocations_ = 0;
    uint64 live_ = 0;
    uint64 peak_ = 0;
};

constexpr double FrameSeconds = 1.0 / 60.0;
constexpr double BytesPerMebibyte = 1024.0 * 1024.0;

double Milliseconds(uint64 nanoseconds) noexcept {
    return static_cast<double>(nanoseconds) * 1e-6;
}

double Mebibytes(uint64 bytes) noexcept {
    return static_cast<double>(bytes) / BytesPerMebibyte;
}

UniquePtr<World> MakeWorld(Allocator& memory, TypeRegistry& types, StringView name,
                           uint32 salt) noexcept {
    WorldDesc desc;
    desc.name = name;
    desc.context = {0x4c564c424e43ull, salt};
    desc.timeStep = {FrameSeconds, 0.25, 8};
    auto created = UniquePtr<World>::TryMake(memory, memory, types, desc);
    return created ? Move(created.Value()) : UniquePtr<World>();
}

int Measure(ModuleLoader& modules, uint32 actors) noexcept {
    BenchAllocator memory;
    int status = 0;
    {
        // LevelAssets(World 포함 의존 폐포)의 리플렉션 타입은 모듈 로더가 등록한다(ModuleLoader
        // 3.11절). 등록기는 레지스트리보다 먼저 뗀다.
        if (!modules.Load("LevelAssets").IsOk()) {
            return 2;
        }

        TypeRegistry types(memory);
        ModuleTypeRegistrations registrations(types, memory);
        if (!modules.AttachTypeRegistrar(registrations).IsOk()) {
            return 2;
        }

        struct DetachTypes {
            ModuleLoader& loader;
            ModuleTypeRegistrations& registrations;

            ~DetachTypes() noexcept {
                loader.DetachTypeRegistrar(registrations);
            }
        } detach{modules, registrations};

        UniquePtr<World> source = MakeWorld(memory, types, "LevelBenchSource", 1);
        UniquePtr<World> target = MakeWorld(memory, types, "LevelBenchTarget", 2);
        if (source.Get() == nullptr || target.Get() == nullptr || !source->Initialize() ||
            !target->Initialize()) {
            return 3;
        }

        auto level = source->CreateLevel("Bench");
        if (!level) {
            return 4;
        }

        SpawnParams params;
        params.level = level.Value();
        for (uint32 index = 0; index < actors; ++index) {
            if (!source->SpawnActor<Actor>(params)) {
                return 5;
            }
        }

        LevelBodyEncodeResult editor(memory);
        LevelBodyEncodeResult cooked(memory);
        uint64 started = platform::MonotonicNanoseconds();
        if (auto encoded = EncodeLevelBody(memory, source->Objects(), types, source->Access(),
                                           level.Value(), LevelSaveConfig::Editor, editor);
            !encoded) {
            printf("encode failed: %s\n", ErrorCodeName(encoded.Error()));
            return 6;
        }

        const uint64 editorEncode = platform::MonotonicNanoseconds() - started;
        started = platform::MonotonicNanoseconds();
        if (!EncodeLevelBody(memory, source->Objects(), types, source->Access(), level.Value(),
                             LevelSaveConfig::Cooked, cooked)) {
            return 7;
        }

        const uint64 cookedEncode = platform::MonotonicNanoseconds() - started;
        uint64 checks[2] = {};
        const LevelCheckPoint points[2] = {LevelCheckPoint::EditorSave, LevelCheckPoint::Cook};
        for (usize index = 0; index < 2; ++index) {
            Array<LevelDiagnostic> found(memory);
            started = platform::MonotonicNanoseconds();
            if (auto checked = ValidateLevelForSave(source->Objects(), types, source->Access(),
                                                    level.Value(), points[index], found);
                !checked) {
                printf("save check failed: %s\n", ErrorCodeName(checked.Error()));
                return 7;
            }

            checks[index] = platform::MonotonicNanoseconds() - started;
        }

        // 원본 World는 해석 측정 전에 닫는다(최대 할당 byte가 해석·편입만 담게).
        if (!source->Shutdown()) {
            return 8;
        }

        source.Reset();
        // sidecar 무압축 비용(02 2.6절·LP4): Cooked 본문의 기본 Zstd 압축 크기와 압축·해제 시간.
        const usize cookedBytes = cooked.bytes.Size();
        usize zstdBytes = 0;
        uint64 zstdCompress = 0;
        uint64 zstdDecompress = 0;
        {
            auto settings = CompressionSettings::TryDefault(CompressionFormat::Zstd);
            if (!settings) {
                return 14;
            }

            Array<uint8> packed(memory);
            started = platform::MonotonicNanoseconds();
            if (!TryCompressAppend(settings.Value(), cooked.bytes.View(), packed)) {
                return 15;
            }

            zstdCompress = platform::MonotonicNanoseconds() - started;
            zstdBytes = packed.Size();
            Array<uint8> restored(memory);
            started = platform::MonotonicNanoseconds();
            if (!TryDecompressAppend(CompressionFormat::Zstd, packed.View(), cookedBytes,
                                     restored) ||
                restored.Size() != cookedBytes) {
                return 16;
            }

            zstdDecompress = platform::MonotonicNanoseconds() - started;
        }

        cooked.bytes.Clear();
        memory.ResetPeak();
        const uint64 before = memory.Live();
        WorldBodyLoadOptions options;
        options.configuration = ClassDefaultsConfiguration::Editor;
        started = platform::MonotonicNanoseconds();
        auto stage = BeginLevelBody(
            memory, target->Objects(), types, target->Access(), editor.bytes.View(),
            WorldBodyTables{editor.description.types.View(), editor.description.subobjects.View()},
            options);
        if (!stage) {
            return 9;
        }

        const uint64 begin = platform::MonotonicNanoseconds() - started;
        started = platform::MonotonicNanoseconds();
        if (!ValidateWorldBody(*stage.Value())) {
            return 10;
        }

        const uint64 validate = platform::MonotonicNanoseconds() - started;
        started = platform::MonotonicNanoseconds();
        auto adopted = AdoptLevelBody(memory, *target, *stage.Value());
        if (!adopted || adopted.Value().actors != actors) {
            return 11;
        }

        const uint64 adopt = platform::MonotonicNanoseconds() - started;
        const uint64 peak = memory.Peak() - before;
        stage.Value().Reset();
        printf("actors=%u objects=%u types=%zu editorBytes=%.2fMiB cookedBytes=%.2fMiB "
               "encodeEditor=%.1fms encodeCooked=%.1fms begin=%.1fms validate=%.1fms "
               "adopt=%.1fms peak=%.1fMiB\n",
               actors, editor.description.objectCount, editor.description.types.Size(),
               Mebibytes(editor.bytes.Size()), Mebibytes(cookedBytes), Milliseconds(editorEncode),
               Milliseconds(cookedEncode), Milliseconds(begin), Milliseconds(validate),
               Milliseconds(adopt), Mebibytes(peak));
        printf("  check: editorSave=%.1fms cook=%.1fms\n", Milliseconds(checks[0]),
               Milliseconds(checks[1]));
        printf("  zstd(cooked body): %.2fMiB (%.1f%%) compress=%.1fms decompress=%.1fms\n",
               Mebibytes(zstdBytes),
               cookedBytes != 0
                   ? 100.0 * static_cast<double>(zstdBytes) / static_cast<double>(cookedBytes)
                   : 0.0,
               Milliseconds(zstdCompress), Milliseconds(zstdDecompress));
        fflush(stdout);
        if (!target->Shutdown()) {
            return 12;
        }

        target.Reset();
    }

    return memory.Allocations() == 0 ? status : 13;
}

// 최대 측정 크기 수다(--actors를 이보다 많이 주면 앞의 것만 쓴다).
constexpr uint32 MaxSizes = 8;

// 실행 본문이다(Launch 공통 실행 계층이 크래시 수집·명령줄 캡처 뒤 부른다).
int RunMain(launch::ApplicationContext& context) noexcept {
    const Span<const StringView> arguments = context.Arguments();
    uint32 sizes[MaxSizes];
    uint32 count = 0;
    // Launch 인자의 Data()는 NUL로 끝난다.
    for (usize index = 0; index + 1 < arguments.Size() && count < MaxSizes; ++index) {
        const char* text = arguments[index].Data();
        if (text[0] == '-' && text[1] == '-' && text[2] == 'a') {
            uint32 value = 0;
            for (const char* digit = arguments[index + 1].Data(); *digit >= '0' && *digit <= '9';
                 ++digit) {
                value = value * 10 + static_cast<uint32>(*digit - '0');
            }

            sizes[count++] = value;
        }
    }

    if (count == 0) {
        sizes[count++] = 10000;
        sizes[count++] = 100000;
    }

    for (uint32 index = 0; index < count; ++index) {
        if (const int status = Measure(context.Modules(), sizes[index]); status != 0) {
            printf("LevelBench failed with status %d\n", status);
            return status;
        }
    }

    return 0;
}

// 무인 측정 도구다. 실패가 대화상자에서 멈추지 않게 OS·CRT 오류 대화상자를 끈다.
const launch::ApplicationDescription& Describe() noexcept {
    static constexpr launch::ApplicationDescription Description{
        .name = "LevelBench",
        .kind = launch::ApplicationKind::Tool,
        .settings = {.suppressSystemErrorDialogs = true},
        .run = &RunMain};
    return Description;
}

} // namespace

ROCKS_IMPLEMENT_APPLICATION(Describe)
