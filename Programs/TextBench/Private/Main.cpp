#include <Base/TypeTraits.h>
#include <Launch/EntryPoint.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <Localization/TextMemory.h>
#include <Platform/Clock.h>

#include <stdio.h>

// 화면 문구 비용 측정 도구다(Docs/Design/Localization 4.4절 — LZ1 완료 조건 "변환·Format 비용
// 측정"). 묶음 전체 시간을 건수로 나눈 평균(ns/호출)과 호출당 문구 allocator 할당 수를 낸다.
//
// 재는 것:
// - literal hit: 이미 intern한 Loc 리터럴 하나를 Text로 바꾸고 놓기(HUD가 매 프레임 하는 일)
// - literal spread: intern한 리터럴 600개를 돌아가며 바꾸기(주소 표가 캐시에 덜 맞을 때)
// - literal first: 처음 보는 리터럴의 첫 변환(노드 생성 — 리터럴마다 한 번)
// - from value: 짧은 실행 중 값 Text::FromValue + 해제
// - loc format: Loc(...).Format({{"Count", n}}) + 해제(HUD 숫자 문구)
// - format resolve: 위 문구를 빈 catalog로 해석
// - clone: 보통 노드 Clone + 해제
//
// 사용: TextBench. Release로 빌드해 같은 기기에서 비교한다.
namespace {

using namespace rocks;

constexpr uint32 Calls = 1'000'000;
constexpr double NanosecondsPerSecond = 1'000'000'000.0;

double TicksToNanoseconds(uint64 ticks) {
    return static_cast<double>(ticks) * NanosecondsPerSecond /
           static_cast<double>(platform::MonotonicTickFrequency());
}

// 최적화가 빈 반복을 지우지 않게 하는 값이다.
volatile uint64 sink = 0;

template <typename Call>
void Measure(const char* name, uint32 count, Call&& call) {
    const uint64 allocationsBefore = GetTextMemoryStats().allocator.totalAllocations;
    const uint64 start = platform::MonotonicTicks();
    for (uint32 index = 0; index < count; ++index) {
        call(index);
    }

    const uint64 elapsed = platform::MonotonicTicks() - start;
    const uint64 allocations = GetTextMemoryStats().allocator.totalAllocations - allocationsBefore;
    printf("%-16s mean %8.2f ns  %6.2f allocations  (%u calls)\n", name,
           TicksToNanoseconds(elapsed) / count, static_cast<double>(allocations) / count, count);
}

// 서로 다른 리터럴 Count개다(키·원문이 모두 다르다).
template <usize Index>
struct NumberedLiteral {
    static constexpr char Digit(usize scale) noexcept {
        return static_cast<char>('0' + Index / scale % 10);
    }

    static constexpr char key[] = {'B', 'e',        'n',       'c',      'h', '.',
                                   'K', Digit(100), Digit(10), Digit(1), '\0'};
    static constexpr char source[] = {'B', 'e', 'n', 'c', 'h',        ' ',       's',      'o', 'u',
                                      'r', 'c', 'e', ' ', Digit(100), Digit(10), Digit(1), '\0'};
};

template <usize Count>
struct LiteralSet {
    TextLiteral items[Count];
};

template <usize... Indices>
constexpr LiteralSet<sizeof...(Indices)> MakeLiterals(IndexSequence<Indices...>) noexcept {
    return {{Loc(NumberedLiteral<Indices>::key, NumberedLiteral<Indices>::source)...}};
}

constexpr usize SpreadLiterals = 600;
constexpr LiteralSet<SpreadLiterals> Spread = MakeLiterals(MakeIndexSequence<SpreadLiterals>{});

int RunMain(launch::ApplicationContext& context) noexcept {
    (void)context;
    // 첫 변환은 리터럴마다 한 번뿐이라 600건 평균으로 잰다(같은 600개로 다음 묶음을 잰다).
    Measure("literal first", SpreadLiterals, [](uint32 index) noexcept {
        const Text text = Spread.items[index];
        sink = sink + (text.IsValid() ? 1u : 0u);
    });
    Measure("literal hit", Calls, [](uint32) noexcept {
        const Text text = Loc("Bench.Hit", "Health");
        sink = sink + (text.IsValid() ? 1u : 0u);
    });
    Measure("literal spread", Calls, [](uint32 index) noexcept {
        const Text text = Spread.items[index % SpreadLiterals];
        sink = sink + (text.IsValid() ? 1u : 0u);
    });
    Measure("from value", Calls, [](uint32) noexcept {
        const Text text = Text::FromValue("Player One");
        sink = sink + (text.IsValid() ? 1u : 0u);
    });
    Measure("loc format", Calls, [](uint32 index) noexcept {
        const Text text = Loc("Bench.Ammo", "Ammo {Count}").Format({{"Count", index}});
        sink = sink + (text.IsValid() ? 1u : 0u);
    });

    const TextContextSnapshot source = TextContextSnapshot::Source();
    Measure("format resolve", Calls, [&source](uint32 index) noexcept {
        const Text text = Loc("Bench.Ammo", "Ammo {Count}").Format({{"Count", index}});
        auto resolved = ResolveText(text, source);
        sink = sink + (resolved ? resolved.Value().value.ByteCount() : 0u);
    });

    const Text shared = Text::FromValue("Shared");
    Measure("clone", Calls, [&shared](uint32) noexcept {
        const Text copy = shared.Clone();
        sink = sink + (copy.IsValid() ? 1u : 0u);
    });

    const TextMemoryStats stats = GetTextMemoryStats();
    printf("interned nodes %llu, literal addresses %llu, live objects %llu\n",
           static_cast<unsigned long long>(stats.internedNodes),
           static_cast<unsigned long long>(stats.literalAddresses),
           static_cast<unsigned long long>(stats.liveObjects));
    return 0;
}

const launch::ApplicationDescription& Describe() noexcept {
    static constexpr launch::ApplicationDescription Description{
        .name = "TextBench", .kind = launch::ApplicationKind::Tool, .run = &RunMain};
    return Description;
}

} // namespace

ROCKS_IMPLEMENT_APPLICATION(Describe)
