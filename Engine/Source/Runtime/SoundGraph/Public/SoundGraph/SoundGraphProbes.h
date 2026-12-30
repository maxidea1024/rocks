#pragma once

#include <AudioAssets/SoundSourceRef.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <SoundGraph/SoundGraphProgram.h>
#include <SoundGraph/SoundGraphTypes.h>

// 재생 중인 그래프의 중간 출력을 보는 감시 묶음이다(Docs/Design/AudioSystem 3.60b.4절 — 편집기의
// 핀 툴팁과 연결선 표시). 이름 있는 값 출력을 게임 코드가 볼 때는 WatchGraphOutput을 쓴다.
//
// 사용 예:
//   SoundGraphProbe probes[] = {{.kind = SoundGraphProbeKind::NodeOutput, .node = 3, .output = 0}};
//   auto set = SoundGraphProbeSet::TryCreate(allocator, program, probes);
//   audio->SetGraphProbes(handle, set.Value());
//   ...
//   const SoundGraphProbeReading reading = set.Value()->Read(0);   // 프레임마다
//
// 스레드: 만들기와 Read는 한 제어 스레드, Write*는 AudioRT다.
namespace rocks::soundgraph {

// 묶음 하나의 감시 수 상한이다.
inline constexpr uint32 MaxSoundGraphProbes = 256;
// 글 값에서 옮기는 byte 수다(넘는 글은 잘린다 — UTF-8 문자 가운데에서 잘리지 않는다).
inline constexpr uint32 SoundGraphProbeTextBytes = 64;

enum class SoundGraphProbeKind : uint8 {
    // 실행 번호 node인 노드의 출력 output이다.
    NodeOutput,
    // 그래프 입력 output이다(node는 쓰지 않는다).
    GraphInput
};

struct SoundGraphProbe {
    SoundGraphProbeKind kind = SoundGraphProbeKind::NodeOutput;
    uint32 node = 0;
    uint32 output = 0;

    bool operator==(const SoundGraphProbe& other) const noexcept {
        return kind == other.kind && node == other.node && output == other.output;
    }
};

// 감시 하나의 지금 값이다. type이 쓰는 칸만 의미가 있다.
struct SoundGraphProbeReading {
    SoundPinType type = SoundPinType::Float;
    // 한 블록이라도 썼는지다.
    bool hasValue = false;
    // 앞 Read 뒤에 쓴 블록이 있는지다. 거짓이면 Audio의 0은 무음이 아니라 아직 새 소리가 없는
    // 것이다.
    bool isNew = false;
    // Float와 Time(초)이다. Audio면 앞 Read 뒤 표본의 최대 절댓값이다.
    double number = 0.0;
    // Int, Bool(0·1), 배열의 원소 수, Clip과 WaveTableBank의 테이블 번호(테이블 밖이면 -1)다.
    int64 integer = 0;
    // Trigger면 앞 Read 뒤(처음이면 묶음을 건 뒤)에 늘어난 수다. 묶음을 바꾸면 처음부터 세므로
    // 누계는 읽는 쪽이 더한다.
    uint64 triggers = 0;
    // String의 앞부분이다.
    char text[SoundGraphProbeTextBytes] = {};
    uint32 textBytes = 0;
};

// 컴파일 때 정해진 값(SoundGraphPinOrigin의 고정 값 등)을 감시와 같은 모양으로 옮긴다. value의
// Clip·String·배열은 program 테이블의 번호다. String·배열의 번호가 테이블 밖이면 hasValue가
// 거짓이고, Clip은 -1이다. WaveTableBank는 번호를 그대로 준다(bank는 프로그램이 아니라 스냅숏에
// 있다).
ROCKS_SOUNDGRAPH_API SoundGraphProbeReading ReadFixedSoundValue(const SoundGraphProgram& program,
                                                                const SoundValue& value) noexcept;

class ROCKS_SOUNDGRAPH_API SoundGraphProbeSet {
public:
    // program의 출력들을 보는 묶음이다. 결과의 Read 번호는 probes의 순서다. 오류: program null·
    // 번호가 프로그램 밖 InvalidArgument, probes가 MaxSoundGraphProbes를 넘음 CapacityExceeded,
    // 할당 실패.
    [[nodiscard]] static Result<SharedPtr<SoundGraphProbeSet>>
    TryCreate(Allocator& allocator, SharedPtr<const SoundGraphProgram> program,
              Span<const SoundGraphProbe> probes) noexcept;

    explicit SoundGraphProbeSet(Allocator& allocator) noexcept;

    SoundGraphProbeSet(const SoundGraphProbeSet&) = delete;
    SoundGraphProbeSet& operator=(const SoundGraphProbeSet&) = delete;

    const SoundGraphProgram* Program() const noexcept {
        return program_.Get();
    }

    usize Size() const noexcept {
        return order_.Size();
    }

    // probes 순서로 index번째 값이다. Audio의 최대와 Trigger의 수는 읽으면 0에서 다시 센다.
    SoundGraphProbeReading Read(usize index) noexcept;

    // --- AudioRT ---

    // 실행 순서로 at번째 감시가 node의 것인지다. 아니거나 끝이면 거짓이다.
    bool IsNodeAt(usize at, uint32 node) const noexcept {
        return at < cells_.Size() && cells_[at].node == node;
    }

    // 그래프 입력 감시는 앞에 모여 있다.
    usize InputCount() const noexcept {
        return inputCount_;
    }

    // 실행 순서로 at번째 감시의 출력 번호(GraphInput이면 입력 번호)다.
    uint32 OutputAt(usize at) const noexcept {
        return cells_[at].output;
    }

    // 그 출력의 칸 내용을 옮긴다. banks는 인스턴스의 WaveTable bank 테이블이다(없으면 null).
    void Write(usize at, const void* slot, const SoundGeneratorWaveTableBanks* banks) noexcept;

private:
    static constexpr uint32 InputNode = NoSoundSlot;
    static constexpr usize TextWords = SoundGraphProbeTextBytes / sizeof(uint64);

    // 실행 순서로 놓은 감시와 그 원자 칸이다.
    struct Cell {
        uint32 node = 0;
        uint32 output = 0;
        SoundPinType type = SoundPinType::Float;
        // 쓴 블록 수다(마지막에 release로 올린다).
        uint64 blocks = 0;
        // 값의 bit 표현이다(Audio면 최대 절댓값의 float bit).
        uint64 bits = 0;
        uint64 triggers = 0;
        // String: 홀수면 쓰는 중이다. 읽는 쪽은 앞뒤가 같은 짝수일 때만 쓴다.
        uint64 textSequence = 0;
        uint64 textBytes = 0;
        uint64 text[TextWords] = {};
        // 읽는 쪽만 쓴다: 마지막 Read가 본 블록 수와 trigger 누계다.
        uint64 readBlocks = 0;
        uint64 readTriggers = 0;
    };

    Array<Cell> cells_;
    // probes 순서 → cells_ 번호다.
    Array<uint32> order_;
    SharedPtr<const SoundGraphProgram> program_;
    usize inputCount_ = 0;
};

} // namespace rocks::soundgraph
