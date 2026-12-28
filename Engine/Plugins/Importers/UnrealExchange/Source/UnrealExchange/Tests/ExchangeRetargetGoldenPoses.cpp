#include "ExchangeRetargetGoldenPoses.h"

#include "ExchangeTestSupport.h"

#include <Core/Text/StringBuilder.h>
#include <stdio.h>
#include <stdlib.h>

namespace rocks::exchange_retarget_test {

namespace {

constexpr StringView PosesFile =
    "/Plugins/Importers/UnrealExchange/Tests/Golden/GoldenRetargetPoses.txt";
// 프레임, 본, 이동 셋, 회전 넷이다.
constexpr usize PoseFields = 9;

// 본 하나를 더한다. 새 프레임이면 pose를 시작한다.
bool AddBone(Allocator& allocator, uint32 frame, uint32 bone, const Transform3d& value,
             Array<ExchangeRetargetGoldenPoses::Pose>& out) noexcept {
    if (bone == 0) {
        ExchangeRetargetGoldenPoses::Pose pose(allocator);
        pose.frame = frame;
        if (!out.TryPushBack(Move(pose))) {
            return false;
        }
    }

    return !out.IsEmpty() && out.Last().frame == frame && out.Last().bones.Size() == bone &&
           out.Last().bones.TryPushBack(value);
}

bool ReadPose(Allocator& allocator, const char* text,
              Array<ExchangeRetargetGoldenPoses::Pose>& out) noexcept {
    double values[PoseFields] = {};
    for (double& value : values) {
        char* end = nullptr;
        value = strtod(text, &end);
        if (end == text) {
            return false;
        }

        text = end;
    }

    const Quatd rotation(values[5], values[6], values[7], values[8]);
    return AddBone(allocator, static_cast<uint32>(values[0]), static_cast<uint32>(values[1]),
                   Transform3d(rotation, Vec3d(values[2], values[3], values[4]), Vec3d::One()),
                   out);
}

bool ReadRun(Allocator& allocator, StringView text,
             Array<ExchangeRetargetGoldenPoses::Run>& out) noexcept {
    StringView name;
    StringView rest;
    StringView solver;
    StringView tail;
    StringView ops;
    StringView profile;
    ExchangeRetargetGoldenPoses::Run run(allocator);
    if (!text.Split(" ", name, rest) || !rest.Split(" ", solver, tail) ||
        !tail.Split(" ", ops, profile) || profile.IsEmpty()) {
        return false;
    }

    if (profile == "None") {
        profile = {};
    }

    // 뒤에 빈칸이 있어 숫자에서 멈춘다.
    run.solver = static_cast<int32>(strtol(solver.Data(), nullptr, 10));
    return run.name.TryAssign(name) && run.ops.TryAssign(ops) && run.profile.TryAssign(profile) &&
           out.TryPushBack(Move(run));
}

} // namespace

bool ExchangeRetargetGoldenPoses::Run::Has(StringView op) const noexcept {
    const StringView list = ops.View();
    usize start = 0;
    for (usize end = 0; end <= list.ByteCount(); ++end) {
        if (end == list.ByteCount() || list.Data()[end] == ',') {
            if (StringView(list.Data() + start, end - start) == op) {
                return true;
            }

            start = end + 1;
        }
    }

    return op == StringView("Poses");
}

bool ExchangeRetargetGoldenPoses::Read(Allocator& allocator) noexcept {
    constexpr StringView SourceWord = "source ";
    constexpr StringView RunWord = "run ";
    constexpr StringView TargetWord = "target ";
    constexpr StringView GoalWord = "goal ";
    Array<char> text(allocator);
    if (!exchange_test::ReadRepositoryFile(allocator, PosesFile, text) || !text.TryPushBack('\0')) {
        return false;
    }

    char* line = text.Data();
    char* const last = text.Data() + text.Size() - 1;
    while (line != last) {
        char* end = line;
        while (*end != '\n' && *end != '\0') {
            ++end;
        }

        const bool isLast = end == last;
        *end = '\0';
        const StringView view(line, static_cast<usize>(end - line));
        bool read = false;
        if (view.StartsWith(SourceWord)) {
            read = ReadPose(allocator, line + SourceWord.ByteCount(), source);
        } else if (view.StartsWith(RunWord)) {
            read = ReadRun(allocator, StringView(line + RunWord.ByteCount()), runs);
        } else if (view.StartsWith(TargetWord) && !runs.IsEmpty()) {
            read = ReadPose(allocator, line + TargetWord.ByteCount(), runs.Last().poses);
        } else if (view.StartsWith(GoalWord) && !runs.IsEmpty()) {
            read = ReadPose(allocator, line + GoalWord.ByteCount(), runs.Last().goals);
        }

        if (!read) {
            printf("  GoldenRetargetPoses.txt: %s\n", line);
            return false;
        }

        line = isLast ? last : end + 1;
    }

    return !source.IsEmpty() && !runs.IsEmpty();
}

} // namespace rocks::exchange_retarget_test
