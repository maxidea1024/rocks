#include <Plume/PlumePortRuntime.h>

// 포트 실행 객체의 기본 구현이다(Docs/Design/Plume/09-DataPorts/09.10-Pu8dPortRuntime.ko.md
// 9.10.2절).
namespace rocks {

Result<void>
PlumePortRuntime::InitInstance(void* data, const PlumePortInstanceContext& context) const noexcept {
    (void)data;
    (void)context;
    return Result<void>::Success();
}

void PlumePortRuntime::DestroyInstance(void* data,
                                       const PlumePortInstanceContext& context) const noexcept {
    (void)data;
    (void)context;
}

bool PlumePortRuntime::TickInstance(void* data, const PlumePortInstanceContext& context,
                                    float deltaSeconds) const noexcept {
    (void)data;
    (void)context;
    (void)deltaSeconds;
    return false;
}

bool PlumePortRuntime::TickInstancePostSimulate(void* data, const PlumePortInstanceContext& context,
                                                float deltaSeconds) const noexcept {
    (void)data;
    (void)context;
    (void)deltaSeconds;
    return false;
}

void PlumePortRuntime::FrameEndInstance(void* data,
                                        const PlumePortInstanceContext& context) const noexcept {
    (void)data;
    (void)context;
}

Result<void> PlumePortRuntime::AppendSpawns(void* data, const PlumePortInstanceContext& context,
                                            int32 emitter,
                                            Array<PlumePortSpawnEntry>& out) const noexcept {
    (void)data;
    (void)context;
    (void)emitter;
    (void)out;
    return Result<void>::Success();
}

void PlumePortRuntime::BeginSpawnRun(void* data, int32 emitter,
                                     const PlumePortSpawnEntry* entry) const noexcept {
    (void)data;
    (void)emitter;
    (void)entry;
}

PlumePortTickGroups PlumePortRuntime::TickGroups(const void* data) const noexcept {
    (void)data;
    return PlumePortTickGroups{};
}

Result<void> PlumePortRuntime::WriteGpuWords(const void* instanceData, Span<uint32> words,
                                             Array<uint32>& data) const noexcept {
    (void)instanceData;
    (void)words;
    (void)data;
    return Result<void>::Failure(ErrorCode::Unsupported);
}

} // namespace rocks
