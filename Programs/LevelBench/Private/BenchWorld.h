#pragma once

#include <Core/Memory/UniquePtr.h>
#include <World/World.h>

namespace rocks::level_bench {

constexpr double FrameSeconds = 1.0 / 60.0;
constexpr double BytesPerMebibyte = 1024.0 * 1024.0;

inline double Milliseconds(uint64 nanoseconds) noexcept {
    return static_cast<double>(nanoseconds) * 1e-6;
}

inline double Mebibytes(uint64 bytes) noexcept {
    return static_cast<double>(bytes) / BytesPerMebibyte;
}

// 빈 World 하나를 만든다(Initialize는 부르는 쪽이 한다). salt는 World마다 다르게 준다. 저장할
// 레벨을 만드는 World는 Editor를 준다 — 편집 World의 CreateLevel만 저장 검증이 요구하는
// WorldSettings를 함께 둔다. 만들지 못하면 null이다.
inline UniquePtr<World> MakeWorld(Allocator& memory, TypeRegistry& types, StringView name,
                                  uint32 salt, WorldKind kind) noexcept {
    WorldDesc desc;
    desc.name = name;
    desc.context = {0x4c564c424e43ull, salt};
    desc.timeStep = {FrameSeconds, 0.25, 8};
    desc.kind = kind;
    auto created = UniquePtr<World>::TryMake(memory, memory, types, desc);
    return created ? Move(created.Value()) : UniquePtr<World>();
}

} // namespace rocks::level_bench
