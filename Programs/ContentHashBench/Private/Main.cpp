#include <ContentHashing/Blake3Hasher.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/Sha256.h>
#include <Core/Memory/SystemAllocator.h>
#include <Launch/EntryPoint.h>
#include <Platform/Clock.h>
#include <Platform/Memory.h>

#include <stdio.h>

// 콘텐츠 해시 처리량 측정 도구다(Docs/Design/ContentHash.ko.md CH-B1). 단일 스레드에서 입력 크기
// 64 B·1 KiB·1 MiB·22 MB마다 BLAKE3(지금 커널 — content_hashing::ActiveKernelName)와 Core
// SHA-256(SHA 확장이 있으면 HW 커널)을 한 번에 계산하는 처리량으로 잰다.
//
// 사용:
//   ContentHashBench               기본(크기마다 약 256 MiB씩, 5회 중 최고값)
//   ContentHashBench --rounds 9    반복 횟수(최고값을 보고한다)
//   ContentHashBench --mib 512     크기마다 처리할 양(MiB)
//
// 결과는 기기·빌드 구성에 따라 달라지므로 같은 기기·Release에서 비교한다.
namespace {

using namespace rocks;

// 큰 입력 하나는 22 MB다(텍스처·메시 원본 크기 대표값 — CH-B1).
constexpr usize LargeInputBytes = usize{22} * 1000 * 1000;

struct Options {
    uint32 rounds = 5;
    usize mebibytes = 256;
};

double Seconds(uint64 start) {
    return static_cast<double>(platform::MonotonicNanoseconds() - start) * 1e-9;
}

// body를 rounds번 실행해 가장 짧은 시간을 돌려준다.
template <typename Body>
double Best(uint32 rounds, Body&& body) {
    double best = 1e30;
    for (uint32 round = 0; round < rounds; ++round) {
        const uint64 start = platform::MonotonicNanoseconds();
        body();
        const double elapsed = Seconds(start);
        best = elapsed < best ? elapsed : best;
    }

    return best;
}

bool ParseNumber(const char* text, usize low, usize high, usize& value) {
    value = 0;
    for (const char* digit = text; *digit != '\0'; ++digit) {
        if (*digit < '0' || *digit > '9' || value > high) {
            return false;
        }

        value = value * 10 + static_cast<usize>(*digit - '0');
    }

    return value >= low && value <= high;
}

bool Parse(Span<const StringView> arguments, Options& options) {
    for (usize index = 0; index < arguments.Size(); ++index) {
        const bool hasValue = index + 1 < arguments.Size();
        usize value = 0;
        if (platform::CStringEquals(arguments[index].Data(), "--rounds") && hasValue) {
            if (!ParseNumber(arguments[++index].Data(), 1, 100, value)) {
                return false;
            }

            options.rounds = static_cast<uint32>(value);
        } else if (platform::CStringEquals(arguments[index].Data(), "--mib") && hasValue) {
            if (!ParseNumber(arguments[++index].Data(), 1, 4096, value)) {
                return false;
            }

            options.mebibytes = value;
        } else {
            return false;
        }
    }

    return true;
}

int Run(const Options& options) {
    SystemAllocator allocator;
    Array<uint8> input(allocator);
    if (!input.TryResize(LargeInputBytes)) {
        printf("out of memory\n");
        return 1;
    }

    for (usize i = 0; i < LargeInputBytes; ++i) {
        input[i] = static_cast<uint8>(i * 13 + 5);
    }

    const StringView kernel = content_hashing::ActiveKernelName();
    printf("BLAKE3 kernel %.*s, %.0f MiB per size, best of %u rounds, single thread\n",
           static_cast<int>(kernel.ByteCount()), kernel.Data(),
           static_cast<double>(options.mebibytes), options.rounds);
    printf("%-10s %14s %14s %8s\n", "size", "BLAKE3", "SHA-256", "ratio");
    const usize sizes[] = {64, 1024, usize{1} << 20, LargeInputBytes};
    uint8 sink = 0;
    for (usize size : sizes) {
        const usize total = options.mebibytes << 20;
        const usize count = total / size != 0 ? total / size : 1;
        const Span<const uint8> message = input.View().Left(size);
        const double blake3 = Best(options.rounds, [&]() {
            for (usize i = 0; i < count; ++i) {
                sink = static_cast<uint8>(sink ^ Blake3Hasher::Hash(message).bytes[0]);
            }
        });
        const double sha256 = Best(options.rounds, [&]() {
            for (usize i = 0; i < count; ++i) {
                sink = static_cast<uint8>(sink ^ Sha256::Hash(message).bytes[0]);
            }
        });
        const double megabytes = static_cast<double>(count * size) / (1024.0 * 1024.0);
        printf("%-10u %9.1f MB/s %9.1f MB/s %8.2f\n", static_cast<unsigned>(size),
               megabytes / blake3, megabytes / sha256, sha256 / blake3);
    }

    // 최적화가 계산을 지우지 않도록 결과를 쓴다.
    printf("checksum %u\n", static_cast<unsigned>(sink));
    return 0;
}

// 실행 본문이다(Launch 공통 실행 계층이 크래시 수집·명령줄 캡처 뒤 부른다).
int RunMain(launch::ApplicationContext& context) noexcept {
    Options options;
    if (!Parse(context.Arguments(), options)) {
        printf("usage: ContentHashBench [--rounds <1-100>] [--mib <1-4096>]\n");
        return 1;
    }

    return Run(options);
}

const launch::ApplicationDescription& Describe() noexcept {
    static constexpr launch::ApplicationDescription Description{
        .name = "ContentHashBench", .kind = launch::ApplicationKind::Tool, .run = &RunMain};
    return Description;
}

} // namespace

ROCKS_IMPLEMENT_APPLICATION(Describe)
