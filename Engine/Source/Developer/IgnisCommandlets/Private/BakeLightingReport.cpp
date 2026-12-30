#include "BakeLightingReport.h"

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <Ignis/BakeDiagnosticText.h>
#include <IgnisCommandlets/BakeLightingCommandlet.h>
#include <Localization/TextContext.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks::commandlet_host {

namespace BakeLightingReport_cpp {

namespace {

constexpr double NanosecondsPerSecond = 1e9;
constexpr double PercentScale = 100.0;
constexpr double BytesPerMebibyte = 1024.0 * 1024.0;

StringView SeverityName(IgnisDiagnosticSeverity severity) noexcept {
    switch (severity) {
    case IgnisDiagnosticSeverity::Info:
        return "info";
    case IgnisDiagnosticSeverity::Warning:
        return "warning";
    case IgnisDiagnosticSeverity::Error:
        return "error";
    }

    return "error";
}

StringView ResultName(LightBakeResult result) noexcept {
    switch (result) {
    case LightBakeResult::Succeeded:
        return "succeeded";
    case LightBakeResult::UpToDate:
        return "the baked lighting is up to date; checked";
    case LightBakeResult::Cancelled:
        return "cancelled";
    case LightBakeResult::Blocked:
        return "the scene cannot be baked; stopped";
    case LightBakeResult::ComputeFailed:
        return "the lighting computation failed; stopped";
    case LightBakeResult::PublishFailed:
        return "the baked lighting could not be saved; stopped";
    }

    return "stopped";
}

double Seconds(uint64 nanoseconds) noexcept {
    return static_cast<double>(nanoseconds) / NanosecondsPerSecond;
}

double Mebibytes(uint64 bytes) noexcept {
    return static_cast<double>(bytes) / BytesPerMebibyte;
}

} // namespace

} // namespace BakeLightingReport_cpp

Result<void> BakeLightingReport::Write(const LightBakeOutcome& outcome) noexcept {
    for (const BakeDiagnostic& diagnostic : outcome.diagnostics) {
        if (auto written = WriteDiagnostic(diagnostic); !written) {
            return written;
        }
    }

    for (const BakePublishLevelResult& level : outcome.levels) {
        if (level.error == ErrorCode::None || level.error == ErrorCode::Cancelled) {
            continue;
        }

        StringBuilder<LineBytes> line(allocator);
        if (!level.failedPath.IsEmpty()) {
            (void)line.TryAppend(level.failedPath.View());
        } else if (auto named = AppendAsset(line, level.level); !named) {
            return named;
        }

        if (auto written = Fail(output, allocator, BakeLightingName, 0,
                                "{}: {}: cannot save the baked lighting",
                                ErrorCodeName(level.error), line.View());
            !written) {
            return Result<void>::Failure(written.Error());
        }
    }

    for (const AssetId& level : outcome.staleLevels) {
        StringBuilder<LineBytes> line(allocator);
        if (auto named = AppendAsset(line, level); !named) {
            return named;
        }

        if (auto written = Fail(output, allocator, BakeLightingName, 0,
                                "warning: {}: the baked lighting of this level does not match the "
                                "current scene; bake it again",
                                line.View());
            !written) {
            return Result<void>::Failure(written.Error());
        }
    }

    for (const LightBakeLevelStatistics& level : outcome.statistics) {
        if (auto written = WriteStatistics(level); !written) {
            return written;
        }
    }

    if (auto written = WriteVolume(outcome.volume); !written) {
        return written;
    }

    return WriteSummary(outcome);
}

Result<void> BakeLightingReport::WriteDiagnostic(const BakeDiagnostic& diagnostic) noexcept {
    using namespace BakeLightingReport_cpp;
    const Text text = FormatBakeDiagnostic(diagnostic);
    auto shown = ResolveText(text, TextContextSnapshot::Source());
    if (!shown) {
        return Result<void>::Failure(shown.Error());
    }

    StringBuilder<LineBytes> where(allocator);
    if (diagnostic.object.entity != Guid{}) {
        if (auto named = AppendObject(where, diagnostic.object); !named) {
            return named;
        }

        if (auto separated = where.TryAppend(": "); !separated) {
            return separated;
        }
    }

    if (!diagnostic.asset.IsNull()) {
        if (auto named = AppendAsset(where, diagnostic.asset); !named) {
            return named;
        }

        if (auto separated = where.TryAppend(": "); !separated) {
            return separated;
        }
    }

    auto written = Fail(output, allocator, BakeLightingName, 0, "IGN{:03} {}: {}{}",
                        static_cast<uint32>(diagnostic.code), SeverityName(diagnostic.severity),
                        where.View(), shown.Value().value.View());
    return written ? Result<void>::Success() : Result<void>::Failure(written.Error());
}

Result<void> BakeLightingReport::WriteStatistics(const LightBakeLevelStatistics& level) noexcept {
    using namespace BakeLightingReport_cpp;
    StringBuilder<LineBytes> line(allocator);
    if (auto named = AppendAsset(line, level.level); !named) {
        return named;
    }

    if (auto counted =
            line.TryAppendFormat(": {} objects, {} atlases", level.objects, level.atlases);
        !counted) {
        return counted;
    }

    if (level.atlasTexels != 0) {
        const double used = PercentScale * static_cast<double>(level.usedTexels) /
                            static_cast<double>(level.atlasTexels);
        if (auto sized =
                line.TryAppendFormat(" (largest {}x{}, {:.1f}% used)", level.largestAtlasWidth,
                                     level.largestAtlasHeight, used);
            !sized) {
            return sized;
        }
    }

    if (level.streamingCells != 0) {
        if (auto counted =
                line.TryAppendFormat(", {} streaming cells with lightmaps", level.streamingCells);
            !counted) {
            return counted;
        }
    }

    if (auto counted = line.TryAppendFormat(", {} of {} texels invalid", level.invalidTexels,
                                            level.coveredTexels);
        !counted) {
        return counted;
    }

    if (level.volumeBricks != 0) {
        if (auto counted = line.TryAppendFormat(", {} volume lightmap bricks ({:.1f} MiB)",
                                                level.volumeBricks, Mebibytes(level.volumeBytes));
            !counted) {
            return counted;
        }
    }

    if (auto ended = line.TryAppend("\n"); !ended) {
        return ended;
    }

    return output.write(output.context, results, line.View());
}

Result<void> BakeLightingReport::WriteVolume(const LightBakeVolumeStatistics& volume) noexcept {
    if (volume.bricks == 0) {
        return Result<void>::Success();
    }

    StringBuilder<LineBytes> line(allocator);
    if (auto formatted = line.TryAppendFormat(
            "volume lightmap: {} bricks, {} samples invalid, {} buried and {} redundant bricks "
            "removed\n",
            volume.bricks, volume.invalidSamples, volume.buriedBricks, volume.trimmedBricks);
        !formatted) {
        return formatted;
    }

    return output.write(output.context, results, line.View());
}

Result<void> BakeLightingReport::WriteSummary(const LightBakeOutcome& outcome) noexcept {
    using namespace BakeLightingReport_cpp;
    StringBuilder<LineBytes> line(allocator);
    const uint64 total =
        outcome.extractNanoseconds + outcome.bakeNanoseconds + outcome.publishNanoseconds;
    if (auto formatted = line.TryAppendFormat(
            "{}: {} in {:.1f} s (scene {:.1f} s, bake {:.1f} s, save {:.1f} s)\n", BakeLightingName,
            ResultName(outcome.result), Seconds(total), Seconds(outcome.extractNanoseconds),
            Seconds(outcome.bakeNanoseconds), Seconds(outcome.publishNanoseconds));
        !formatted) {
        return formatted;
    }

    if (outcome.error != ErrorCode::None) {
        auto reason = Fail(output, allocator, BakeLightingName, 0, "{}: the bake stopped",
                           ErrorCodeName(outcome.error));
        if (!reason) {
            return Result<void>::Failure(reason.Error());
        }
    }

    return output.write(output.context, results, line.View());
}

Result<void> BakeLightingReport::AppendAsset(StringBuilderBase& line, AssetId asset) noexcept {
    auto entry = index.FindById(asset);
    return entry ? line.TryAppend(entry.Value()->path.View()) : line.TryAppendFormat("{}", asset);
}

Result<void> BakeLightingReport::AppendObject(StringBuilderBase& line,
                                              const EntityRef& object) noexcept {
    auto appended = Result<void>::Success();
    bool isNamed = false;
    (void)world.With<Actor>(world.FindActorByEntityId(object.entity), [&](Actor& actor) noexcept {
        isNamed = !actor.Label().IsEmpty();
        if (isNamed) {
            appended = line.TryAppend(actor.Label());
        }
    });
    if (!isNamed) {
        appended = line.TryAppendFormat("{}", object.entity);
    }

    if (!appended || object.subPath.IsEmpty()) {
        return appended;
    }

    return line.TryAppendFormat(" ({})", object.subPath.View());
}

} // namespace rocks::commandlet_host
