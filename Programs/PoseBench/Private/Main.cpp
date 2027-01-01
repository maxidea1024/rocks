#include "BenchAllocator.h"
#include "IkBench.h"
#include "RetargetBench.h"
#include "RigBench.h"
#include "WarpBench.h"

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Launch/EntryPoint.h>
#include <stdio.h>

// IK와 포즈 리타깃, root motion 맞추기의 비용 측정 도구다(Docs/Design/IkRig 5.6절,
// Docs/Design/PoseRetarget 5.7절, Docs/Design/MotionWarping 3.7절, Docs/Design/ControlRig 18.13절).
//
// 사용: PoseBench [--characters N] [--rounds N]
//   --characters: 여러 명으로 잴 때의 수(기본 100). 1명은 늘 함께 잰다
//   --rounds: 되풀이하는 수(기본 21). 가장 작은 값과 가운데 값을 찍는다
namespace {

using namespace rocks;

constexpr uint32 DefaultCharacters = 100;
constexpr uint32 DefaultRounds = 21;
constexpr uint32 MostCharacters = 10000;
constexpr uint32 MostRounds = 1001;

// 종료 상태다(0 성공).
enum class BenchStatus : int {
    Ok = 0,
    Usage = 1,
    Ik = 2,
    Retarget = 3,
    Leak = 4,
    Warp = 5,
    Rig = 6,
};

// text를 1에서 most까지의 10진수로 읽는다.
bool ParseCount(StringView text, uint32 most, uint32& value) noexcept {
    uint64 parsed = 0;
    for (const char digit : text) {
        if (digit < '0' || digit > '9') {
            return false;
        }

        parsed = parsed * 10 + static_cast<uint64>(digit - '0');
        if (parsed > most) {
            return false;
        }
    }

    value = static_cast<uint32>(parsed);
    return parsed > 0;
}

BenchStatus Measure(uint32 characters, uint32 rounds) noexcept {
    pose_bench::BenchAllocator allocator;
    if (!pose_bench::MeasureIk(allocator, characters, rounds)) {
        return BenchStatus::Ik;
    }

    if (!pose_bench::MeasureRetarget(allocator, characters, rounds)) {
        return BenchStatus::Retarget;
    }

    if (!pose_bench::MeasureWarp(allocator, characters, rounds)) {
        return BenchStatus::Warp;
    }

    if (!pose_bench::MeasureRig(allocator, characters, rounds)) {
        return BenchStatus::Rig;
    }

    return allocator.LiveBytes() == 0 ? BenchStatus::Ok : BenchStatus::Leak;
}

int RunMain(launch::ApplicationContext& context) noexcept {
    const Span<const StringView> arguments = context.Arguments();
    uint32 characters = DefaultCharacters;
    uint32 rounds = DefaultRounds;
    // 인자는 (옵션, 값) 쌍이다. 실행 파일은 없다.
    for (usize index = 0; index < arguments.Size(); index += 2) {
        const bool hasValue = index + 1 < arguments.Size();
        const bool isRead =
            hasValue && ((arguments[index] == StringView("--characters") &&
                          ParseCount(arguments[index + 1], MostCharacters, characters)) ||
                         (arguments[index] == StringView("--rounds") &&
                          ParseCount(arguments[index + 1], MostRounds, rounds)));
        if (!isRead) {
            printf("usage: PoseBench [--characters 1-%u] [--rounds 1-%u]\n", MostCharacters,
                   MostRounds);
            return static_cast<int>(BenchStatus::Usage);
        }
    }

    const BenchStatus status = Measure(characters, rounds);
    if (status != BenchStatus::Ok) {
        printf("PoseBench failed with status %d\n", static_cast<int>(status));
    }

    return static_cast<int>(status);
}

// 무인 측정 도구다. 실패가 대화상자에서 멈추지 않게 OS·CRT 오류 대화상자를 끈다.
const launch::ApplicationDescription& Describe() noexcept {
    static constexpr launch::ApplicationDescription Description{
        .name = "PoseBench",
        .kind = launch::ApplicationKind::Tool,
        .settings = {.suppressSystemErrorDialogs = true},
        .run = &RunMain};
    return Description;
}

} // namespace

ROCKS_IMPLEMENT_APPLICATION(Describe)
