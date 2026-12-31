#include "InstanceScene.h"

#include "BenchAllocator.h"
#include "BenchTypes.h"
#include "BenchWorld.h"

#include <Base/NumericLimits.h>
#include <Compression/Compression.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Transform.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelBody.h>
#include <Platform/Clock.h>
#include <World/Actor.generated.h>
#include <World/LevelSaveChecks.h>
#include <WorldBody/WorldBody.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <stdio.h>

namespace rocks::level_bench {

namespace {

constexpr uint32 InstanceSceneRounds = 5;
// 배치 범위(cm)와 난수 씨앗이다. 값이 뻔하면 압축이 실제보다 잘 되므로 모든 성분을 흩는다.
constexpr double SceneExtent = 100000.0;
constexpr uint64 SceneSeed = 0x5041354c;
constexpr double TwoPi = 6.283185307179586;

// 형식 하나의 구간별 최솟값이다.
struct FormSample {
    uint64 encode = NumericLimits<uint64>::Max();
    uint64 begin = NumericLimits<uint64>::Max();
    uint64 validate = NumericLimits<uint64>::Max();
    uint64 adopt = NumericLimits<uint64>::Max();
    uint64 compress = NumericLimits<uint64>::Max();
    uint64 decompress = NumericLimits<uint64>::Max();
    uint64 encodePeak = 0;
    uint64 loadPeak = 0;
    usize bytes = 0;
    usize zstdBytes = 0;
};

// 시작한 때부터 지난 시간을 최솟값에 반영한다.
void Keep(uint64& least, uint64 started) noexcept {
    const uint64 elapsed = platform::MonotonicNanoseconds() - started;
    least = elapsed < least ? elapsed : least;
}

// level에 컴포넌트와 인스턴스를 채운다.
Result<void> FillScene(Allocator& memory, World& world, ObjectHandle level,
                       const InstanceScene& scene) noexcept {
    RandomStream random(SceneSeed);
    uint32 placed = 0;
    for (uint32 index = 0; index < scene.components; ++index) {
        // 나머지는 앞 컴포넌트에 하나씩 더 준다.
        const uint32 count = scene.instances / scene.components +
                             (index < scene.instances % scene.components ? 1u : 0u);
        Array<Transform> transforms(memory);
        if (auto reserved = transforms.TryReserve(count); !reserved) {
            return reserved;
        }

        for (uint32 instance = 0; instance < count; ++instance) {
            const Quatd rotation =
                Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), random.NextDouble01() * TwoPi);
            const Vec3d location(random.NextDouble01() * SceneExtent,
                                 random.NextDouble01() * SceneExtent,
                                 random.NextDouble01() * SceneExtent);
            const double scale = 0.5 + random.NextDouble01();
            if (auto pushed = transforms.TryPushBack(
                    Transform(rotation, location, Vec3d(scale, scale, scale)));
                !pushed) {
                return pushed;
            }
        }

        SpawnParams params;
        params.level = level;
        auto actor = world.SpawnActor<Actor>(params);
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        auto component = world.AddComponent<InstancedStaticMeshComponent>(actor.Value());
        if (!component) {
            return Result<void>::Failure(component.Error());
        }

        if (auto added = world.With<InstancedStaticMeshComponent>(
                component.Value(),
                [&](InstancedStaticMeshComponent& mesh) noexcept {
                    return mesh.AddInstances(transforms.View());
                });
            !added) {
            return added;
        }

        placed += count;
    }

    return placed == scene.instances ? Result<void>::Success()
                                     : Result<void>::Failure(ErrorCode::InvalidArgument);
}

// 본문의 기본 Zstd 압축과 해제를 잰다.
Result<void> MeasureCompression(Allocator& memory, Span<const uint8> body,
                                FormSample& out) noexcept {
    auto settings = CompressionSettings::TryDefault(CompressionFormat::Zstd);
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    Array<uint8> compressed(memory);
    uint64 started = platform::MonotonicNanoseconds();
    if (auto done = TryCompressAppend(settings.Value(), body, compressed); !done) {
        return Result<void>::Failure(done.Error());
    }

    Keep(out.compress, started);
    out.zstdBytes = compressed.Size();
    Array<uint8> restored(memory);
    started = platform::MonotonicNanoseconds();
    if (auto done =
            TryDecompressAppend(CompressionFormat::Zstd, compressed.View(), body.Size(), restored);
        !done) {
        return Result<void>::Failure(done.Error());
    }

    Keep(out.decompress, started);
    return restored.Size() == body.Size() ? Result<void>::Success()
                                          : Result<void>::Failure(ErrorCode::CorruptData);
}

// 본문을 새 World로 읽어 편입하는 구간을 잰다.
Result<void> MeasureLoad(BenchAllocator& memory, TypeRegistry& types,
                         const WorldBodyEncodeResult& body, uint32 actors, uint32 salt,
                         FormSample& out) noexcept {
    UniquePtr<World> target =
        MakeWorld(memory, types, "InstanceBenchTarget", salt, WorldKind::Game);
    if (target.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto ready = target->Initialize(); !ready) {
        return ready;
    }

    memory.ResetPeak();
    const uint64 before = memory.Live();
    {
        WorldBodyLoadOptions options;
        options.configuration = ClassDefaultsConfiguration::Editor;
        uint64 started = platform::MonotonicNanoseconds();
        auto stage = BeginLevelBody(
            memory, target->Objects(), types, target->Access(), body.bytes.View(),
            WorldBodyTables{body.description.types.View(), body.description.subobjects.View()},
            options);
        if (!stage) {
            return Result<void>::Failure(stage.Error());
        }

        Keep(out.begin, started);
        started = platform::MonotonicNanoseconds();
        if (auto valid = ValidateWorldBody(*stage.Value()); !valid) {
            return valid;
        }

        Keep(out.validate, started);
        started = platform::MonotonicNanoseconds();
        auto adopted = AdoptLevelBody(memory, *target, *stage.Value());
        if (!adopted) {
            return Result<void>::Failure(adopted.Error());
        }

        Keep(out.adopt, started);
        // 레벨의 WorldSettings가 Actor 하나로 함께 편입된다.
        if (adopted.Value().actors != actors + 1) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }
    }

    out.loadPeak = memory.Peak() - before;
    return target->Shutdown();
}

// 한 형식으로 저장하고 읽는 구간을 InstanceSceneRounds번 잰다. 저장은 레벨 저장과 같은 한도·노드
// 정책의 EncodeWorldBody다(EncodeLevelBody의 entity 수집은 두 형식에 똑같이 들므로 뺀다). 형식이
// 레벨 한도를 넘으면 CapacityExceeded다.
Result<void> MeasureForm(BenchAllocator& memory, TypeRegistry& types, World& source,
                         ObjectHandle level, const InstanceScene& scene, bool packed,
                         FormSample& out) noexcept {
    WorldBodyEncodeOptions options;
    options.configuration = ClassDefaultsConfiguration::Editor;
    options.limits = MakeLevelGraphLimits();
    options.nodes = WorldBodyNodePolicy::Include;
    options.packStructArrays = packed;
    const ObjectHandle roots[] = {level};
    for (uint32 round = 0; round < InstanceSceneRounds; ++round) {
        WorldBodyEncodeResult body(memory);
        memory.ResetPeak();
        const uint64 before = memory.Live();
        const uint64 started = platform::MonotonicNanoseconds();
        if (auto encoded = EncodeWorldBody(memory, source.Objects(), types, source.Access(), roots,
                                           options, body);
            !encoded) {
            return encoded;
        }

        Keep(out.encode, started);
        out.encodePeak = memory.Peak() - before;
        out.bytes = body.bytes.Size();
        if (auto measured = MeasureCompression(memory, body.bytes.View(), out); !measured) {
            return measured;
        }

        // 원본 World가 salt 1을 쓴다.
        if (auto measured = MeasureLoad(memory, types, body, scene.components, round + 2, out);
            !measured) {
            return measured;
        }
    }

    return Result<void>::Success();
}

void PrintForm(const char* name, const InstanceScene& scene, const FormSample& sample) noexcept {
    printf("  %s: bytes=%.2fMiB (%.1f/instance) zstd=%.2fMiB encode=%.3fms begin=%.3fms "
           "validate=%.3fms adopt=%.3fms compress=%.3fms decompress=%.3fms encodePeak=%.1fMiB "
           "loadPeak=%.1fMiB\n",
           name, Mebibytes(sample.bytes),
           static_cast<double>(sample.bytes) / static_cast<double>(scene.instances),
           Mebibytes(sample.zstdBytes), Milliseconds(sample.encode), Milliseconds(sample.begin),
           Milliseconds(sample.validate), Milliseconds(sample.adopt), Milliseconds(sample.compress),
           Milliseconds(sample.decompress), Mebibytes(sample.encodePeak),
           Mebibytes(sample.loadPeak));
}

// 저장 검증(EditorSave) 시간의 최솟값이다. 검증은 형식을 고르지 않는다.
Result<uint64> MeasureSaveCheck(Allocator& memory, TypeRegistry& types, World& source,
                                ObjectHandle level) noexcept {
    uint64 least = NumericLimits<uint64>::Max();
    for (uint32 round = 0; round < InstanceSceneRounds; ++round) {
        Array<LevelDiagnostic> found(memory);
        const uint64 started = platform::MonotonicNanoseconds();
        if (auto checked = ValidateLevelForSave(source.Objects(), types, source.Access(), level,
                                                LevelCheckPoint::EditorSave, found);
            !checked) {
            return Result<uint64>::Failure(checked.Error());
        }

        Keep(least, started);
    }

    return Result<uint64>::Success(least);
}

int MeasureScene(BenchAllocator& memory, TypeRegistry& types, const InstanceScene& scene) noexcept {
    UniquePtr<World> source = MakeWorld(memory, types, "InstanceBenchSource", 1, WorldKind::Editor);
    if (source.Get() == nullptr || !source->Initialize()) {
        return 23;
    }

    auto level = source->CreateLevel("Instances");
    if (!level) {
        return 24;
    }

    if (auto filled = FillScene(memory, *source, level.Value(), scene); !filled) {
        printf("instance scene failed: %s\n", ErrorCodeName(filled.Error()));
        return 25;
    }

    auto check = MeasureSaveCheck(memory, types, *source, level.Value());
    if (!check) {
        printf("instance save check failed: %s\n", ErrorCodeName(check.Error()));
        return 26;
    }

    printf("instances=%u components=%u saveCheck=%.3fms\n", scene.instances, scene.components,
           Milliseconds(check.Value()));
    FormSample packed;
    if (auto measured = MeasureForm(memory, types, *source, level.Value(), scene, true, packed);
        !measured) {
        printf("packed form failed: %s\n", ErrorCodeName(measured.Error()));
        return 27;
    }

    PrintForm("packed", scene, packed);
    FormSample tagged;
    if (auto measured = MeasureForm(memory, types, *source, level.Value(), scene, false, tagged);
        measured) {
        PrintForm("tagged", scene, tagged);
        printf("  packed/tagged: bytes=%.3f encode=%.3f begin=%.3f validate=%.3f adopt=%.3f\n",
               static_cast<double>(packed.bytes) / static_cast<double>(tagged.bytes),
               static_cast<double>(packed.encode) / static_cast<double>(tagged.encode),
               static_cast<double>(packed.begin) / static_cast<double>(tagged.begin),
               static_cast<double>(packed.validate) / static_cast<double>(tagged.validate),
               static_cast<double>(packed.adopt) / static_cast<double>(tagged.adopt));
    } else if (measured.Error() == ErrorCode::CapacityExceeded) {
        printf("  tagged: over the level limits\n");
    } else {
        printf("tagged form failed: %s\n", ErrorCodeName(measured.Error()));
        return 28;
    }

    fflush(stdout);
    return source->Shutdown() ? 0 : 29;
}

} // namespace

int MeasureInstanceScene(ModuleLoader& modules, const InstanceScene& scene) noexcept {
    if (scene.instances == 0 || scene.components == 0 || scene.components > scene.instances) {
        return 21;
    }

    BenchAllocator memory;
    int status = 0;
    {
        BenchTypes types(memory, modules);
        if (!types.Open("LevelAssets") || !modules.Load("WorldIntegration").IsOk()) {
            return 22;
        }

        status = MeasureScene(memory, types.Registry(), scene);
    }

    if (status != 0) {
        return status;
    }

    return memory.Allocations() == 0 ? 0 : 30;
}

} // namespace rocks::level_bench
