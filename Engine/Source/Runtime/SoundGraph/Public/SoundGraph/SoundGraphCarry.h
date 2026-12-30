#pragma once

#include <AudioAssets/SoundSourceRef.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <SoundGraph/SoundGraphClipStreams.h>
#include <SoundGraph/SoundGraphProgram.h>
#include <SoundGraph/SoundGraphServices.h>
#include <SoundGraph/SoundGraphTypes.h>

// 재생 중 교체 때 노드 상태를 새 인스턴스로 잇는 규칙이다(Docs/Design/AudioSystem 3.60b절).
//
// 제어 쪽이 짝(노드 키·종류·상태 크기가 같은 노드)을 찾아 두고, AudioRT가 교체를 받는 블록 경계에서
// 짝마다 노드 종류의 carry를 부른다. 상태는 복사한다 — 옛 인스턴스는 페이드 동안 계속 돈다.
//
// 노드 종류의 carry 쓰기:
// - 상태에 포인터가 없으면 CopySoundNodeState를 그대로 쓴다.
// - 자원(처리기·버퍼) 포인터가 있으면 CopyState 뒤에 새 자원 주소를 다시 넣고 내용을 옮긴다.
// - 프로그램·bank가 쥔 값의 주소가 있으면 Hold로 알린다. 새 인스턴스가 그 소유자를 쥔다.
//
// 예(문자열 하나를 든 상태):
//   void CarryValue(SoundNodeCarry& carry) noexcept {
//       carry.CopyState();
//       carry.HoldString(carry.To<HeldValueState>().text);
//   }
//
// 스레드: carry는 AudioRT에서 부른다(무할당·무잠금). 소유자 목록은 제어 쪽이 만들고 놓는다.
namespace rocks::soundgraph {

// 이은 상태가 계속 가리킬 수 있는 앞 인스턴스의 소유물 하나다. held는 AudioRT가 carry 동안 켜고,
// 제어 쪽이 옛 인스턴스를 놓을 때(교체 끝) 읽는다.
struct SoundGraphPreviousOwner {
    SharedPtr<const SoundGraphProgram> program;
    SharedPtr<const SoundGeneratorWaveTableBanks> waveTableBanks;
    SharedPtr<SoundGraphSignalPatcher> patcher;
    // 넘겨받은 압축 clip 디코더의 테이블이다. 옛 인스턴스가 놓일 때 여기로 옮긴다.
    UniquePtr<SoundGraphClipStreams> clipStreams;
    // carry 동안 clipStreams 소유자를 찾는 주소다(옮기기 전에도 같다).
    SoundGraphClipStreams* streamTable = nullptr;
    bool held = false;
};

// 짝 하나를 잇는 문맥이다.
struct ROCKS_SOUNDGRAPH_API SoundNodeCarry {
    void* to = nullptr;
    void* from = nullptr;
    usize stateBytes = 0;
    // 노드 자원(createResource — 없으면 null)과 공유 칸(없으면 null)이다.
    void* toResource = nullptr;
    void* fromResource = nullptr;
    void* toShared = nullptr;
    const void* fromShared = nullptr;
    usize sharedBytes = 0;
    const SoundNodeSettings* settings = nullptr;
    // 새 노드의 init 환경이다(node·shared·resource가 그 노드 것).
    const SoundNodeEnvironment* environment = nullptr;
    // 새 인스턴스가 스스로 쥐는 프로그램과 bank다. 여기 있는 값은 앞 소유자를 쥐지 않는다(편집
    // 뒤에도 clip은 대개 두 프로그램이 나눈다).
    const SoundGraphProgram* program = nullptr;
    const SoundGeneratorWaveTableBanks* waveTableBanks = nullptr;
    Span<SoundGraphPreviousOwner*> owners;

    template <class State>
    State& To() const noexcept {
        return *static_cast<State*>(to);
    }

    template <class State>
    State& From() const noexcept {
        return *static_cast<State*>(from);
    }

    // 옛 상태를 byte로 복사한다.
    void CopyState() const noexcept;

    // 두 쪽 다 공유 칸이 있으면 내용을 복사한다(같은 칸이면 아무것도 하지 않는다).
    void CopyShared() const noexcept;

    // 주소의 소유자를 쥐게 한다. null이거나 앞 소유물이 아닌 주소(파라미터로 받은 값 — 엔진이
    // 재생이 끝날 때까지 쥔다)는 아무것도 하지 않는다.
    void HoldString(const SoundGraphString* text) const noexcept;
    void HoldClip(const SoundGraphClip* clip) const noexcept;
    void HoldPcm(const SoundPcm* pcm) const noexcept;
    void HoldClipInfo(const SoundGraphClipInfo* info) const noexcept;
    void HoldBank(const SoundGraphWaveTableBank* bank) const noexcept;
    void HoldPatcher(const SoundGraphSignalPatcher* patcher) const noexcept;
    void HoldStream(const SoundGraphClipStream* stream) const noexcept;

    // type 타입 값 count개(배열 원소 — Clip·String·WaveTableBank는 주소, 그 밖은 값)의 소유자를
    // 모두 쥐게 한다.
    void HoldElements(SoundPinType type, const void* elements, uint32 count) const noexcept;
};

// 포인터가 없는 상태의 carry다(byte 복사).
ROCKS_SOUNDGRAPH_API void CopySoundNodeState(SoundNodeCarry& carry) noexcept;

// 난수를 쓰는 상태(instanceSeed·node 필드가 있고 포인터가 없는 것)의 carry다. 지금 수열은 이어지고,
// 다음에 다시 시드하면 새 프로그램의 노드 번호를 쓴다 — 처음부터 재생한 것과 같은 수열이 된다.
template <class State>
void CopySeededSoundNodeState(SoundNodeCarry& carry) noexcept {
    const uint64 instanceSeed = carry.To<State>().instanceSeed;
    const uint32 node = carry.To<State>().node;
    carry.CopyState();
    carry.To<State>().instanceSeed = instanceSeed;
    carry.To<State>().node = node;
}

} // namespace rocks::soundgraph
