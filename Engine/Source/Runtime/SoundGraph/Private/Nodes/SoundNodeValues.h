#pragma once

#include <Core/Math/RandomStream.h>
#include <Platform/Memory.h>
#include <SoundGraph/SoundGraphTypes.h>

// 노드 구현 공용 도우미다(Docs/Design/AudioSystem 3.57.24절): 스칼라 핀(Float·Int·Bool·Time)을
// double로 읽고 쓰기, 같은 타입 핀 값 복사(Audio는 블록 버퍼), 난수 노드 seed 규칙(UE
// EvaluateSeedChanges — seed −1은 인스턴스 seed와 노드 번호 stream, 3.57.5절).
namespace rocks::soundgraph::nodes {

// 난수 노드 seed 입력의 "인스턴스 seed에서 파생" 값이다(UE −1 = 시각 seed).
inline constexpr int32 DefaultSoundSeed = -1;
// UE FMath::IsNearlyEqual 기본 허용 오차(UE_SMALL_NUMBER)다.
inline constexpr float SoundNearlyEqualTolerance = 1.0e-8f;

// 스칼라 핀 값을 double로 읽는다(Bool은 1·0).
inline double ReadScalar(const SoundNodeContext& context, uint32 pin, SoundPinType type) noexcept {
    switch (type) {
    case SoundPinType::Int:
        return static_cast<double>(context.IntIn(pin));
    case SoundPinType::Bool:
        return context.BoolIn(pin) ? 1.0 : 0.0;
    case SoundPinType::Time:
        return context.TimeIn(pin);
    default:
        return static_cast<double>(context.FloatIn(pin));
    }
}

// 스칼라 출력 핀에 값을 쓴다(Int는 0 쪽 버림, Bool은 0 아님).
inline void WriteScalar(const SoundNodeContext& context, uint32 pin, SoundPinType type,
                        double value) noexcept {
    switch (type) {
    case SoundPinType::Int:
        context.IntOut(pin) = static_cast<int32>(value);
        break;
    case SoundPinType::Bool:
        context.BoolOut(pin) = value != 0.0;
        break;
    case SoundPinType::Time:
        context.TimeOut(pin) = value;
        break;
    default:
        context.FloatOut(pin) = static_cast<float>(value);
        break;
    }
}

// 입력 핀 값을 같은 타입 출력 핀에 복사한다(Audio는 블록 frame).
inline void CopyPinValue(const SoundNodeContext& context, uint32 input, uint32 output,
                         SoundPinType type) noexcept {
    if (type == SoundPinType::Audio) {
        platform::MemoryCopy(context.AudioOut(output), context.AudioIn(input),
                             static_cast<usize>(context.frames) * sizeof(float));
        return;
    }

    WriteScalar(context, output, type, ReadScalar(context, input, type));
}

// seed −1인 난수 노드의 PCG stream이다(노드마다 다르다 — 노드 번호 + 1).
inline constexpr uint64 SoundNodeRandomStream(uint32 node) noexcept {
    return static_cast<uint64>(node) + 1u;
}

// UE EvaluateSeedChanges다: seed가 바뀌었거나 처음이면 stream을 다시 정한다(−1은 인스턴스 seed와
// 노드 stream, 그 밖은 그 seed와 기본 stream — 같은 seed면 노드가 달라도 같은 수열, UE와 같다).
struct SoundSeedTracker {
    int32 seed = DefaultSoundSeed;
    bool initialized = false;
    bool defaultSeeded = false;

    void Evaluate(int32 input, RandomStream& stream, uint64 instanceSeed, uint32 node) noexcept {
        if (input != DefaultSoundSeed) {
            if (defaultSeeded || !initialized || input != seed) {
                initialized = true;
                defaultSeeded = false;
                seed = input;
                stream.Seed(static_cast<uint64>(static_cast<uint32>(input)));
            }

            return;
        }

        if (!defaultSeeded || !initialized) {
            initialized = true;
            defaultSeeded = true;
            seed = input;
            stream.Seed(instanceSeed, SoundNodeRandomStream(node));
        }
    }
};

} // namespace rocks::soundgraph::nodes
