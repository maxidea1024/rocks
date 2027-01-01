#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NumberText.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Memory.h>
#include <SparksVm/BytecodeFile.h>
#include <TestSupport/Environment.h>

#include <stdio.h>

// bytecode fuzz 시험의 공용 도구다(Docs/Design/SparksRelease.ko.md 7.8절): 컴파일한 `.sparkc`를
// 정해진 씨앗으로 바꾸는 BytecodeMutator, 큰 할당을 거부하는 FuzzAllocator, 환경 변수를 읽는
// FuzzOptions. conformance 사례를 가짜 host로 돌리는 `SparksFuzz_*`(SparksTestHost)와 엔진 host로
// 돌리는 `ScriptHostFuzz_*`(ScriptWorld)가 함께 쓴다.
namespace rocks::test::sparks_fuzz {

// 사례와 회로 정해지는 난수다(같은 씨앗이면 같은 변조다).
class FuzzRandom final {
public:
    void Seed(uint64 seed) noexcept {
        state_ = seed;
    }

    // [0, bound). bound가 0이면 0이다.
    uint32 Below(usize bound) noexcept {
        return bound == 0 ? 0 : static_cast<uint32>(Next() % bound);
    }

    uint64 Next() noexcept {
        // SplitMix64
        state_ += 0x9E3779B97F4A7C15ull;
        uint64 value = state_;
        value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ull;
        value = (value ^ (value >> 27)) * 0x94D049BB133111EBull;
        return value ^ (value >> 31);
    }

private:
    uint64 state_ = 0;
};

// 한 번에 큰 할당을 거부하고 센다. 파일 하나와 메모리 예산(CaseMutation::memoryBytes)으로 정해지는
// 크기를 넘으면 파일의 개수 칸을 믿고 할당한 것이다.
class FuzzAllocator final : public Allocator {
public:
    static constexpr usize MaxBytes = usize(64) * 1024 * 1024;

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag) noexcept override {
        if (bytes > MaxBytes) {
            ++refused;
            return Result<void*>::Failure(ErrorCode::OutOfMemory);
        }

        return system.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return system.Deallocate(address);
    }

    SystemAllocator system;
    uint32 refused = 0;
};

// 환경 변수로 고른 회다. 실행 파일이 죽으면 `ROCKS_SPARKS_FUZZ_TRACE=1`로 다시 돌려 마지막 줄의
// 사례와 회를 보고, 그 줄을 `ROCKS_SPARKS_FUZZ_ONLY`에 적으면(`Run/Loops.spark 12`) 그 회만 돈다.
struct FuzzOptions {
    explicit FuzzOptions(Allocator& allocator) noexcept : only(allocator) {
    }

    // rounds는 ROCKS_SPARKS_FUZZ가 없을 때의 회수다. 읽지 못하는 값이 있으면 거짓이다.
    bool Read(Allocator& allocator, uint32 defaultRounds) noexcept {
        rounds = defaultRounds;
        StringBuilder<32> text(allocator);
        if (test::ReadEnvironmentVariable("ROCKS_SPARKS_FUZZ", text)) {
            auto parsed = TryParseUInt32(text.View());
            if (!parsed) {
                return false;
            }

            rounds = parsed.Value();
        }

        text.Clear();
        if (test::ReadEnvironmentVariable("ROCKS_SPARKS_FUZZ_SEED", text)) {
            auto parsed = TryParseUInt32(text.View());
            if (!parsed) {
                return false;
            }

            seed = parsed.Value();
        }

        if (test::ReadEnvironmentVariable("ROCKS_SPARKS_FUZZ_ONLY", only)) {
            // `<사례> <회>`
            usize space = only.View().ByteCount();
            while (space > 0 && only.View().Data()[space - 1] != ' ') {
                --space;
            }

            if (space < 2) {
                return false;
            }

            auto round = TryParseUInt32(
                StringView(only.View().Data() + space, only.View().ByteCount() - space));
            if (!round) {
                return false;
            }

            onlyBytes = space - 1;
            onlyRound = round.Value();
            rounds = onlyRound + 1;
        }

        text.Clear();
        trace = test::ReadEnvironmentVariable("ROCKS_SPARKS_FUZZ_TRACE", text);
        return true;
    }

    // 고른 회만 도는지다.
    bool IsSingle() const noexcept {
        return onlyBytes != 0;
    }

    // name의 round번째 회를 도는지다. trace면 회를 출력한다(무너진 자리를 찾는다).
    bool Runs(StringView name, uint32 round) const noexcept {
        if (IsSingle() &&
            (name != StringView(only.View().Data(), onlyBytes) || round != onlyRound)) {
            return false;
        }

        if (trace) {
            printf("fuzz %.*s %u\n", static_cast<int>(name.ByteCount()), name.Data(), round);
            static_cast<void>(fflush(stdout));
        }

        return true;
    }

    StringBuilder<128> only;
    usize onlyBytes = 0;
    uint32 onlyRound = 0;
    uint32 rounds = 0;
    uint64 seed = 0;
    bool trace = false;
};

// 표에서 고른 원소 하나를 바꾼다: 같은 표의 다른 원소로 바꾸거나, 4 byte 하나에 가까운
// 값·경계값·난수를 쓴다. 어느 칸이 어떤 뜻인지 몰라도 되므로 형식에 칸이 늘어도 그대로 쓴다.
template <typename T>
inline void MutateTable(FuzzRandom& random, Array<T>& table) noexcept {
    if (table.IsEmpty()) {
        return;
    }

    T& element = table[random.Below(table.Size())];
    if (random.Below(4) == 0) {
        element = table[random.Below(table.Size())];
        return;
    }

    // 1 byte 칸이 많은 struct는 byte로, 나머지는 uint32로 바꾼다.
    uint8* const bytes = reinterpret_cast<uint8*>(&element);
    if (sizeof(T) < sizeof(uint32) || random.Below(2) == 0) {
        uint8& byte = bytes[random.Below(sizeof(T))];
        const uint8 choices[] = {
            uint8(byte + 1),      uint8(byte - 1), uint8(byte ^ (1u << random.Below(8))),
            uint8(random.Next()), uint8(0),        uint8(0xFF)};
        byte = choices[random.Below(6)];
        return;
    }

    uint8* const at = bytes + random.Below(sizeof(T) / sizeof(uint32)) * sizeof(uint32);
    uint32 value = 0;
    platform::MemoryCopy(&value, at, sizeof(value));
    const uint32 choices[] = {value + 1, value - 1,   random.Below(16), uint32(random.Next()),
                              0u,        0xFFFFFFFFu, 0x7FFFFFFFu,      0x80000000u};
    value = choices[random.Below(8)];
    platform::MemoryCopy(at, &value, sizeof(value));
}

// 명령 단어 하나를 바꾼다: opcode만, 피연산자 byte만, 다른 명령으로.
inline void MutateWord(FuzzRandom& random, sparks::BytecodeModule& module) noexcept {
    if (module.words.IsEmpty()) {
        return;
    }

    uint32& word = module.words[random.Below(module.words.Size())];
    switch (random.Below(4)) {
    case 0:
        word = (word & ~0xFFu) | random.Below(static_cast<uint32>(sparks::Opcode::Count));
        break;
    case 1:
        word = module.words[random.Below(module.words.Size())];
        break;
    default: {
        const uint32 shift = 8 * (1 + random.Below(3));
        const uint32 byte = (word >> shift) & 0xFF;
        const uint32 choices[] = {byte + 1, byte - 1, random.Below(16), random.Below(256)};
        word = (word & ~(0xFFu << shift)) | ((choices[random.Below(4)] & 0xFF) << shift);
        break;
    }
    }
}

// 문자열 표는 글자만 바꾼다(길이·시작은 파일에서 다시 만들어진다). 서술자 문자열(인자·형태 표기)을
// 읽는 코드가 대상이다.
inline void MutateText(FuzzRandom& random, sparks::BytecodeModule& module) noexcept {
    if (module.stringBytes.IsEmpty()) {
        return;
    }

    constexpr char Letters[] = "0123456789,;:()<>[]?.SRBaz \x01\x7F\x80\xFF";
    char& letter = module.stringBytes[random.Below(module.stringBytes.Size())];
    letter = random.Below(4) == 0 ? module.stringBytes[random.Below(module.stringBytes.Size())]
                                  : Letters[random.Below(sizeof(Letters) - 1)];
}

inline void MutateModule(FuzzRandom& random, sparks::BytecodeModule& module) noexcept {
    switch (random.Below(24)) {
    case 0:
        MutateTable(random, module.scalars);
        break;
    case 1:
    case 2:
        MutateTable(random, module.refs);
        break;
    case 3:
        MutateTable(random, module.types);
        break;
    case 4:
        MutateTable(random, module.typeFields);
        break;
    case 5:
        MutateTable(random, module.classes);
        break;
    case 6:
        MutateTable(random, module.classFields);
        break;
    case 7:
        MutateTable(random, module.hooks);
        break;
    case 8:
        MutateTable(random, module.handlers);
        break;
    case 9:
        MutateTable(random, module.handlerPaths);
        break;
    case 10:
        MutateTable(random, module.events);
        break;
    case 11:
    case 12:
        MutateTable(random, module.functions);
        break;
    case 13:
        MutateTable(random, module.switches);
        break;
    case 14:
        MutateTable(random, module.cases);
        break;
    case 15:
        MutateTable(random, module.awaits);
        break;
    case 16:
        MutateTable(random, module.liveRanges);
        break;
    case 17:
        MutateTable(random, module.classNatives);
        MutateTable(random, module.classInterfaces);
        break;
    case 18:
        MutateTable(random, module.cvars);
        MutateTable(random, module.editRanges);
        MutateTable(random, module.editorButtons);
        MutateTable(random, module.netFields);
        MutateTable(random, module.rpcs);
        break;
    case 19:
        MutateText(random, module);
        break;
    default:
        MutateWord(random, module);
        break;
    }
}

// 컴파일한 파일 하나를 바꾼다. 같은 이름·회·씨앗이면 같은 변조다.
class BytecodeMutator final {
public:
    BytecodeMutator(Allocator& allocator, uint64 seed) noexcept
        : allocator_(&allocator), seed_(seed) {
    }

    // name의 round번째 회를 시작한다(난수를 다시 심는다).
    void Begin(StringView name, uint32 round) noexcept {
        uint64 seed = 0xCBF29CE484222325ull; // FNV-1a
        for (usize at = 0; at < name.ByteCount(); ++at) {
            seed = (seed ^ static_cast<uint8>(name.Data()[at])) * 0x100000001B3ull;
        }

        random_.Seed(seed + round + (seed_ << 32));
    }

    // file을 바꾼 byte를 out에 쓴다. 파일을 다시 쓸 수 없으면 거짓이다(할당 실패).
    bool Mutate(Span<const uint8> file, Array<uint8>& out) noexcept {
        ++files_;
        // 여덟에 하나는 파일 byte를 바로 바꾼다(구역 길이·개수·자르기).
        if (random_.Below(8) == 0) {
            if (!out.TryAppend(file)) {
                return false;
            }

            if (random_.Below(4) == 0) {
                return static_cast<bool>(out.TryResize(random_.Below(out.Size())));
            }

            for (uint32 left = 1 + random_.Below(3); left > 0; --left) {
                out[random_.Below(out.Size())] = static_cast<uint8>(random_.Next());
            }

            return true;
        }

        sparks::BytecodeModule module(*allocator_);
        sparks::BytecodeRejection rejection;
        if (auto read = sparks::ReadBytecodeFile(file, module, rejection); !read) {
            printf("fuzz: the compiled file cannot be read: %u\n",
                   static_cast<uint32>(read.Error()));
            return false;
        }

        // 한두 자리만 바꾼 모듈이 verifier를 잘 통과한다. 가끔 여러 자리를 바꾼다.
        for (uint32 left = random_.Below(4) == 0 ? 2 + random_.Below(4) : 1; left > 0; --left) {
            MutateModule(random_, module);
        }

        if (auto written = sparks::WriteBytecodeFile(module, out); !written) {
            printf("fuzz: the changed module cannot be written: %u\n",
                   static_cast<uint32>(written.Error()));
            return false;
        }

        sparks::BytecodeModule check(*allocator_);
        if (sparks::ReadBytecodeFile(out.View(), check, rejection)) {
            ++accepted_;
        }

        return true;
    }

    // 바꾼 파일 수와 그 가운데 verifier가 받은 수다.
    uint64 Files() const noexcept {
        return files_;
    }

    uint64 Accepted() const noexcept {
        return accepted_;
    }

private:
    Allocator* allocator_;
    FuzzRandom random_;
    uint64 seed_ = 0;
    uint64 files_ = 0;
    uint64 accepted_ = 0;
};

} // namespace rocks::test::sparks_fuzz
