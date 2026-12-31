#include "BenchAllocator.h"
#include "BenchTypes.h"
#include "BenchWorld.h"
#include "InstanceScene.h"

#include <Compression/Compression.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelBody.h>
#include <Launch/EntryPoint.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Platform/Clock.h>
#include <World/Actor.generated.h>
#include <World/LevelSaveChecks.h>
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
//
// 인스턴스 메시 장면(Docs/Design/PackedStructArray.ko.md 8절)은 --instances로 재며, 저장 형식 둘을
// 같은 실행에서 견준다(InstanceScene.h).
//
// 사용: LevelBench [--actors N]... [--instances N[xC]]... (N = 인스턴스 합, C = 컴포넌트 수, 기본
// 1)
//   LevelBench --instances 60000 --instances 1000000x100
namespace {

using namespace rocks;
using namespace rocks::level_bench;

int Measure(ModuleLoader& modules, uint32 actors) noexcept {
    BenchAllocator memory;
    int status = 0;
    {
        BenchTypes benchTypes(memory, modules);
        if (!benchTypes.Open("LevelAssets")) {
            return 2;
        }

        TypeRegistry& types = benchTypes.Registry();
        UniquePtr<World> source =
            MakeWorld(memory, types, "LevelBenchSource", 1, WorldKind::Editor);
        UniquePtr<World> target = MakeWorld(memory, types, "LevelBenchTarget", 2, WorldKind::Game);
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
        // 레벨의 WorldSettings가 Actor 하나로 함께 편입된다.
        if (!adopted || adopted.Value().actors != actors + 1) {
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

// 최대 측정 크기 수다(인자를 이보다 많이 주면 앞의 것만 쓴다).
constexpr usize MaxSizes = 8;

// text 앞의 십진수를 읽고 그 다음 글자로 옮긴다. 숫자가 없으면 0이다.
uint32 ReadNumber(const char*& text) noexcept {
    uint32 value = 0;
    for (; *text >= '0' && *text <= '9'; ++text) {
        value = value * 10 + static_cast<uint32>(*text - '0');
    }

    return value;
}

// 실행 본문이다(Launch 공통 실행 계층이 크래시 수집·명령줄 캡처 뒤 부른다).
int RunMain(launch::ApplicationContext& context) noexcept {
    const Span<const StringView> arguments = context.Arguments();
    uint32 sizes[MaxSizes];
    usize sizeCount = 0;
    InstanceScene scenes[MaxSizes];
    usize sceneCount = 0;
    // Launch 인자의 Data()는 NUL로 끝난다.
    for (usize index = 0; index + 1 < arguments.Size(); ++index) {
        const char* value = arguments[index + 1].Data();
        if (arguments[index] == "--actors" && sizeCount < MaxSizes) {
            sizes[sizeCount++] = ReadNumber(value);
        } else if (arguments[index] == "--instances" && sceneCount < MaxSizes) {
            InstanceScene& scene = scenes[sceneCount++];
            scene.instances = ReadNumber(value);
            if (*value == 'x') {
                ++value;
                scene.components = ReadNumber(value);
            }
        }
    }

    if (sizeCount == 0 && sceneCount == 0) {
        sizes[sizeCount++] = 10000;
        sizes[sizeCount++] = 100000;
    }

    for (usize index = 0; index < sizeCount; ++index) {
        if (const int status = Measure(context.Modules(), sizes[index]); status != 0) {
            printf("LevelBench failed with status %d\n", status);
            return status;
        }
    }

    for (usize index = 0; index < sceneCount; ++index) {
        if (const int status = MeasureInstanceScene(context.Modules(), scenes[index]);
            status != 0) {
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
