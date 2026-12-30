#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Platform/Atomics.h>

namespace rocks {

class PlumeDataSetLayout;

// 입자 데이터 버퍼 하나다(Docs/Design/Plume/05-ParametersAndData.ko.md 5.6·5.8.3절, UE
// FNiagaraDataBuffer). float·int32·half 성분마다 연속 열(SoA)이고 열 사이 간격(stride)은 할당 수
// × 성분 크기를 32 byte로 올린 값이다. 각 블록 시작은 32 byte 정렬이다.
//
// 참조 수로 소유한다. ParticleSet이 만들 때 소유 참조 하나를 갖고, 읽는 쪽(렌더러)이 읽기 참조를
// 더한다. 마지막 참조를 놓는 쪽이 버퍼를 해제한다(UE FNiagaraDataBuffer 참조 수). 그래서 셋이
// 먼저 없어져도 렌더러가 쥔 버퍼는 렌더러가 놓을 때까지 산다.
//   buffer->AddReadRef();                        // 셋 소유 스레드에서, 현재 버퍼에만
//   SubmitToRenderer(buffer);                    // 렌더러가 읽는 동안 셋은 다른 버퍼에 쓴다
//   buffer->ReleaseReadRef();                    // 다 읽은 쪽이 어느 스레드에서든(이 뒤 buffer
//   금지)
//
// 수명: 열 포인터·열 포인터 표·IdToIndex는 셋이 이 버퍼를 다시 쓰기 버퍼로 잡아 Allocate할 때
// 무효가 된다. 읽기 참조를 쥔 동안에는 셋이 이 버퍼를 쓰기 버퍼로 잡지 않으므로 유효하다.
// 스레드: 참조 수만 원자다. 그 밖은 셋 소유 스레드에서 바꾸고, 읽기 참조를 쥔 쪽은 참조를 놓을
// 때까지 내용을 읽기만 한다.
class ROCKS_PLUME_API ParticleBuffer {
public:
    ParticleBuffer(const ParticleBuffer&) = delete;
    ParticleBuffer& operator=(const ParticleBuffer&) = delete;
    ParticleBuffer(ParticleBuffer&&) = delete;
    ParticleBuffer& operator=(ParticleBuffer&&) = delete;

    // 유효 인스턴스 수다.
    int32 InstanceCount() const noexcept;

    // 열이 담을 수 있는 인스턴스 수다(≥ InstanceCount).
    int32 AllocatedCount() const noexcept;

    // 열 사이 간격(byte)이다.
    uint32 FloatStride() const noexcept;
    uint32 Int32Stride() const noexcept;
    uint32 HalfStride() const noexcept;

    // 성분 열 시작이다. 전제: component < layout의 해당 종류 성분 수, AllocatedCount() > 0.
    float* FloatComponent(uint32 component) noexcept;
    const float* FloatComponent(uint32 component) const noexcept;
    int32* Int32Component(uint32 component) noexcept;
    const int32* Int32Component(uint32 component) const noexcept;
    uint16* HalfComponent(uint32 component) noexcept; // binary16 bit
    const uint16* HalfComponent(uint32 component) const noexcept;

    // 성분 열 포인터 표다(UE register table). PlumeVmDataSetBinding이 그대로 쓴다.
    Span<float* const> FloatColumns() const noexcept;
    Span<int32* const> Int32Columns() const noexcept;
    Span<uint16* const> HalfColumns() const noexcept;

    // 영속 ID → 이 버퍼의 행 번호 표다(죽은 ID는 −1). 영속 ID를 안 쓰면 비어 있다.
    Span<const int32> IdToIndex() const noexcept;
    // 이 버퍼를 쓴 프레임의 시뮬레이션이 새로 만든 입자 수다(UE NumSpawnedInstances — Docs/Design/
    // Plume/09-DataPorts/09.16-Pu8f5ParticleRead.ko.md 9.16.3절). 0 ≤ 값 ≤ InstanceCount()다. 같은
    // 프레임 이벤트 처리기 버퍼는 주 패스 값을 이어받고, 빈 버퍼(ResetBuffers)는 0이다.
    int32 SpawnedCount() const noexcept;

    // 열 블록이 잡은 byte 수다(통계).
    usize AllocatedBytes() const noexcept;

    void AddReadRef() noexcept;

    // 읽기 참조를 놓는다. 셋이 이미 없어졌고 이것이 마지막 참조면 버퍼를 해제한다.
    void ReleaseReadRef() noexcept;

    // 읽기 참조가 하나라도 있는가.
    bool IsBeingRead() const noexcept;

private:
    friend class ParticleSet;

    // float·int32·half 세 종류다.
    static constexpr usize ComponentKindCount = 3;

    struct Block {
        uint8* data = nullptr;
        usize capacity = 0; // byte
        uint32 stride = 0;  // byte
    };

    explicit ParticleBuffer(const PlumeDataSetLayout& layout) noexcept;
    ~ParticleBuffer() noexcept;

    // 소유 참조 하나를 가진 버퍼를 만든다. 오류: OutOfMemory.
    static Result<ParticleBuffer*> Create(const PlumeDataSetLayout& layout) noexcept;

    // 참조 하나를 놓고 0이 되면 해제한다(소유 참조·읽기 참조 공용).
    void ReleaseReference() noexcept;

    Result<void> Allocate(int32 count) noexcept;
    void SetInstanceCount(int32 count) noexcept;
    Result<void> ResizeIdTable(int32 count) noexcept;
    Span<int32> MutableIdToIndex() noexcept;
    Result<void> RebuildColumns() noexcept;
    void ReleaseBlocks() noexcept;

    const PlumeDataSetLayout* layout_;
    Block blocks_[ComponentKindCount];
    int32 instanceCount_ = 0;
    int32 allocatedCount_ = 0;
    int32 spawnedCount_ = 0;
    Array<float*> floatColumns_;
    Array<int32*> int32Columns_;
    Array<uint16*> halfColumns_;
    Array<int32> idToIndex_;
    platform::Atomic<int32> references_{1}; // 소유 참조 1 + 읽기 참조
    platform::Atomic<int32> readers_{0};    // 읽기 참조만(셋이 소유를 놓은 뒤에도 정확)
};

} // namespace rocks
