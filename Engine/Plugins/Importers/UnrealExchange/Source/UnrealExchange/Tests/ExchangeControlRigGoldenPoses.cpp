#include "ExchangeControlRigGoldenPoses.h"

#include "ExchangeTestSupport.h"

#include <stdio.h>
#include <stdlib.h>

namespace rocks::exchange_control_rig_test {

namespace exchange_control_rig_golden_poses {

using Poses = ExchangeControlRigGoldenPoses;

constexpr StringView PosesFile =
    "/Plugins/Importers/UnrealExchange/Tests/Golden/GoldenControlRigPoses.txt";
// 이동 셋, 회전 넷, 크기 셋이다.
constexpr usize TransformFields = 10;

// text의 수를 out의 개수만큼 읽는다. 모자라거나 남으면 거짓이다.
bool ReadNumbers(const char* text, double* out, usize count) noexcept {
    for (usize index = 0; index < count; ++index) {
        char* end = nullptr;
        out[index] = strtod(text, &end);
        if (end == text) {
            return false;
        }

        text = end;
    }

    return *text == '\0';
}

bool ReadTransform(const char* text, Transform3d& out) noexcept {
    double fields[TransformFields] = {};
    if (!ReadNumbers(text, fields, TransformFields)) {
        return false;
    }

    out =
        Transform3d(Quatd(fields[3], fields[4], fields[5], fields[6]),
                    Vec3d(fields[0], fields[1], fields[2]), Vec3d(fields[7], fields[8], fields[9]));
    return true;
}

// rig의 frame번째 프레임이다. 바로 다음 프레임이면 만든다. 건너뛰거나 돌아가면 null이다.
Poses::Frame* FrameOf(Allocator& allocator, Poses::Rig& rig, uint32 frame) noexcept {
    if (frame == rig.frames.Size() && !rig.frames.TryPushBack(Poses::Frame(allocator))) {
        return nullptr;
    }

    return frame + 1 == rig.frames.Size() ? &rig.frames[frame] : nullptr;
}

bool ReadInput(Allocator& allocator, Poses::InputKind kind, StringView name, const char* numbers,
               Poses::Frame& frame) noexcept {
    Poses::Input input(allocator);
    input.kind = kind;
    bool isRead = false;
    if (kind == Poses::InputKind::Float) {
        isRead = ReadNumbers(numbers, &input.number, 1);
    } else if (kind == Poses::InputKind::Position) {
        double fields[3] = {};
        isRead = ReadNumbers(numbers, fields, 3);
        input.value.translation = Vec3d(fields[0], fields[1], fields[2]);
    } else {
        isRead = ReadTransform(numbers, input.value);
    }

    // 결과 뒤에 입력이 오면 프레임의 경계를 잘못 읽은 것이다.
    return isRead && frame.bones.IsEmpty() && input.name.TryAssign(name) &&
           frame.inputs.TryPushBack(Move(input));
}

// `<종류> <프레임> <이름> <수…>`다.
bool ReadItem(Allocator& allocator, StringView line, Poses::Rig& rig) noexcept {
    StringView kind;
    StringView rest;
    StringView frameText;
    StringView tail;
    StringView name;
    StringView numbers;
    if (!line.Split(" ", kind, rest) || !rest.Split(" ", frameText, tail) ||
        !tail.Split(" ", name, numbers)) {
        return false;
    }

    // 뒤에 빈칸이 있어 숫자에서 멈춘다.
    Poses::Frame* const frame =
        FrameOf(allocator, rig, static_cast<uint32>(strtoul(frameText.Data(), nullptr, 10)));
    if (frame == nullptr) {
        return false;
    }

    if (kind == "result") {
        Poses::Bone bone(allocator);
        return ReadTransform(numbers.Data(), bone.value) && bone.name.TryAssign(name) &&
               frame->bones.TryPushBack(Move(bone));
    }

    constexpr struct {
        StringView word;
        Poses::InputKind kind;
    } Kinds[] = {{"bone", Poses::InputKind::Bone},
                 {"float", Poses::InputKind::Float},
                 {"position", Poses::InputKind::Position},
                 {"transform", Poses::InputKind::Transform}};
    for (const auto& each : Kinds) {
        if (kind == each.word) {
            return ReadInput(allocator, each.kind, name, numbers.Data(), *frame);
        }
    }

    return false;
}

bool ReadLine(Allocator& allocator, StringView line, Array<Poses::Rig>& rigs) noexcept {
    constexpr StringView RigWord = "rig ";
    if (!line.StartsWith(RigWord)) {
        return !rigs.IsEmpty() && ReadItem(allocator, line, rigs.Last());
    }

    Poses::Rig rig(allocator);
    return rig.name.TryAssign(StringView(line.Data() + RigWord.ByteCount(),
                                         line.ByteCount() - RigWord.ByteCount())) &&
           rigs.TryPushBack(Move(rig));
}

} // namespace exchange_control_rig_golden_poses

bool ExchangeControlRigGoldenPoses::Read(Allocator& allocator) noexcept {
    using namespace exchange_control_rig_golden_poses;
    Array<char> text(allocator);
    if (!exchange_test::ReadRepositoryFile(allocator, PosesFile, text) || !text.TryPushBack('\0')) {
        return false;
    }

    // 줄마다 끝을 '\0'으로 바꿔 strtod가 다음 줄로 넘어가지 않게 한다.
    char* line = text.Data();
    char* const last = text.Data() + text.Size() - 1;
    while (line != last) {
        char* end = line;
        while (*end != '\n' && *end != '\0') {
            ++end;
        }

        const bool isLast = end == last;
        *end = '\0';
        if (!ReadLine(allocator, StringView(line, static_cast<usize>(end - line)), rigs)) {
            printf("  GoldenControlRigPoses.txt: %s\n", line);
            return false;
        }

        line = isLast ? last : end + 1;
    }

    return !rigs.IsEmpty();
}

} // namespace rocks::exchange_control_rig_test
