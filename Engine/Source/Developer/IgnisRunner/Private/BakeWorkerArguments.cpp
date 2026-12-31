#include <IgnisRunner/BakeWorkerArguments.h>

#include <Base/NumericLimits.h>
#include <Core/Text/NumberText.h>

namespace rocks::ignis {

namespace BakeWorkerArguments_cpp {

constexpr StringView TestHooksOption = "--test-hooks";
constexpr StringView PreviewOption = "--preview";
constexpr StringView PrintVersionOption = "--print-version";
// MiB를 byte로 바꿔도 넘치지 않는 상한이다.
constexpr uint64 MaxBudgetMiB = NumericLimits<uint64>::Max() >> 20;

// argument가 "name=값"이면 값을 out에 두고 true다.
bool ReadValue(StringView argument, StringView name, StringView& out) noexcept {
    if (!argument.StartsWith(name) || argument.ByteCount() <= name.ByteCount() ||
        argument.Data()[name.ByteCount()] != '=') {
        return false;
    }

    const usize start = name.ByteCount() + 1;
    out = StringView(argument.Data() + start, argument.ByteCount() - start);
    return true;
}

bool ReadCount(StringView text, uint32& out) noexcept {
    auto value = TryParseUInt32(text);
    if (!value) {
        return false;
    }

    out = value.Value();
    return true;
}

bool ReadHook(StringView argument, BakeRunHooks& hooks) noexcept {
    StringView value;
    if (ReadValue(argument, "--test-cancel-after", value)) {
        return ReadCount(value, hooks.cancelAfterUnits);
    }

    if (ReadValue(argument, "--test-wait-cancel-after", value)) {
        return ReadCount(value, hooks.waitForCancelAfterUnits);
    }

    if (ReadValue(argument, "--test-exit-after", value)) {
        return ReadCount(value, hooks.exitAfterUnits);
    }

    if (ReadValue(argument, "--test-wait-priority-after-previews", value)) {
        return ReadCount(value, hooks.waitForPriorityAfterPreviews);
    }

    if (ReadValue(argument, "--test-fail-preview-write", value)) {
        return ReadCount(value, hooks.failPreviewWrite);
    }

    return ReadValue(argument, "--test-hang-after", value) &&
           ReadCount(value, hooks.hangAfterUnits);
}

bool ReadDenoiser(StringView value, BakeWorkerArguments& out) noexcept {
    out.denoise = value == "None" ? LightBakeDenoiseMode::None : LightBakeDenoiseMode::OnCompletion;
    out.denoiser = value == "Oidn" ? LightBakeDenoiser::Oidn : LightBakeDenoiser::FireflyRemover;
    return value == "None" || value == "Oidn" || value == "FireflyRemover";
}

// 인자 하나를 읽는다. 모르는 인자나 잘못된 값이면 false다.
bool ReadArgument(StringView argument, bool allowsHooks, BakeWorkerArguments& out) noexcept {
    switch (ParseCommandProgressArgument(argument, out.progress)) {
    case CommandProgressArgument::Consumed:
        return true;
    case CommandProgressArgument::Invalid:
        return false;
    case CommandProgressArgument::NotProgress:
        break;
    }

    StringView value;
    if (ReadValue(argument, "--scene", value)) {
        out.scenePath = value;
        return !value.IsEmpty();
    }

    if (ReadValue(argument, "--out", value)) {
        out.outDirectory = value;
        return !value.IsEmpty();
    }

    if (ReadValue(argument, "--backend", value)) {
        out.backend = BakeBackendKind::Cpu;
        return value == "Cpu";
    }

    if (ReadValue(argument, "--denoiser", value)) {
        return ReadDenoiser(value, out);
    }

    if (argument == PrintVersionOption) {
        out.printsVersion = true;
        return true;
    }

    if (argument == PreviewOption) {
        out.showsPreview = true;
        return true;
    }

    if (ReadValue(argument, "--threads", value)) {
        return ReadCount(value, out.threads);
    }

    if (ReadValue(argument, "--memory-budget-mib", value)) {
        auto budget = TryParseUInt64(value);
        out.memoryBudgetMiB = budget ? budget.Value() : 0;
        return budget && budget.Value() <= MaxBudgetMiB;
    }

    return argument == TestHooksOption || (allowsHooks && ReadHook(argument, out.hooks));
}

} // namespace BakeWorkerArguments_cpp

bool ParseBakeWorkerArguments(Span<const StringView> arguments, BakeWorkerArguments& out) noexcept {
    using namespace BakeWorkerArguments_cpp;
    bool allowsHooks = false;
    for (const StringView argument : arguments) {
        allowsHooks = allowsHooks || argument == TestHooksOption;
    }

    for (const StringView argument : arguments) {
        if (!ReadArgument(argument, allowsHooks, out)) {
            return false;
        }
    }

    return out.printsVersion || (!out.scenePath.IsEmpty() && !out.outDirectory.IsEmpty());
}

} // namespace rocks::ignis
