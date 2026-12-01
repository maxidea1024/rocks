#include <Base/Compiler.h>
#include <ContentHashing/Blake3Hasher.h>
#include <ContentHashing/Private/Blake3Kernels.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Json.h>
#include <Platform/File.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

#include <stdio.h>

// BLAKE3 계산기 시험이다(Docs/Design/ContentHash.ko.md CH-B1·CH-B2):
// - 공식 벡터(test_vectors.json — 길이 0–102,400, chunk 경계) 전부를 한 번에·조각으로 넣어 본다.
//   커널마다(시험 mask로 이식 판·SSE2·SSE4.1·AVX2·AVX-512를 강제) 돌리고, 이 CPU에 없는 커널은
//   건너뛰었다고 출력한다. AArch64는 NEON이 컴파일 때 정해져 mask로 이식 판을 강제할 수 없다(이식
//   판은 자가 시험의 기준으로만 쓴다).
// - 자가 시험: 실제 커널은 통과하고, 일부러 틀린 커널은 그 bit가 꺼진다.
// - Reset·복사·빈 Update, ActiveKernelName.
using namespace rocks;

namespace blake3_hasher_tests_file {

namespace kernels = content_hashing::detail;

constexpr const char* VectorPath =
    "Core/Source/ThirdParty/Blake3/BLAKE3-1.8.9/test_vectors/test_vectors.json";
// 공식 벡터 입력은 0, 1, ..., 250을 되풀이한다.
constexpr usize VectorPatternPeriod = 251;
// 조각 입력 크기다(블록·chunk 경계를 엇갈리게 지난다).
constexpr usize VectorPieceSizes[] = {1, 63, 1031};

SystemAllocator& Allocator_() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

bool ReadFile(const char* path, Array<char>& out) noexcept {
    platform::File file;
    if (!file.Open(path, platform::FileOpenMode::ReadExisting)) {
        return false;
    }

    uint64 size = 0;
    bool ok = static_cast<bool>(file.Size(size)) &&
              static_cast<bool>(out.TryResize(static_cast<usize>(size)));
    if (ok && size != 0) {
        ok = static_cast<bool>(file.ReadExact(out.Data(), static_cast<usize>(size)).status);
    }

    const bool closed = static_cast<bool>(file.Close());
    return ok && closed;
}

// 시험 mask를 정하고 끝날 때 제한 없음으로 되돌린다.
struct ScopedKernelMask {
    explicit ScopedKernelMask(uint32 mask) noexcept {
        kernels::SetKernelMaskForTesting(mask);
    }

    ~ScopedKernelMask() {
        kernels::SetKernelMaskForTesting(kernels::Blake3AllFeatures);
    }
};

struct KernelChoice {
    const char* name;
    uint32 mask;
};

#if ROCKS_ARCH_X64
constexpr KernelChoice KernelChoices[] = {
    {"Portable", 0},
    {"SSE2", kernels::Blake3Sse2},
    {"SSE4.1", kernels::Blake3Sse2 | kernels::Blake3Ssse3 | kernels::Blake3Sse41},
    {"AVX2", kernels::Blake3Sse2 | kernels::Blake3Ssse3 | kernels::Blake3Sse41 |
                 kernels::Blake3Avx | kernels::Blake3Avx2},
    {"AVX-512", kernels::Blake3AllFeatures},
};
#else
constexpr KernelChoice KernelChoices[] = {
    {"NEON", kernels::Blake3AllFeatures},
};
#endif

// 공식 벡터 파일을 읽어 입력 길이마다 기대 해시(앞 32 byte)를 돌려준다.
struct VectorCase {
    usize length = 0;
    ContentHash hash;
};

bool LoadVectors(Array<VectorCase>& cases) noexcept {
    Array<char> text(Allocator_());
    if (!ReadFile(VectorPath, text)) {
        return false;
    }

    JsonDocument document(Allocator_());
    if (!document.Parse(StringView(text.Data(), text.Size())).Succeeded()) {
        return false;
    }

    const JsonValue list = document.Root().Find("cases");
    if (!list.IsArray()) {
        return false;
    }

    for (usize index = 0; index < list.Size(); ++index) {
        const JsonValue entry = list.At(index);
        auto length = entry.Find("input_len").TryGetUInt64();
        const StringView hex = entry.Find("hash").GetString();
        if (!length || hex.ByteCount() < ContentHash::HexBytes) {
            return false;
        }

        auto parsed = ContentHash::ParseHex(StringView(hex.Data(), ContentHash::HexBytes));
        if (!parsed) {
            return false;
        }

        VectorCase item;
        item.length = static_cast<usize>(length.Value());
        item.hash = parsed.Value();
        if (!cases.TryPushBack(item)) {
            return false;
        }
    }

    return true;
}

// 지금 mask로 모든 벡터를 한 번에·조각으로 계산해 본다. 틀린 경우 수를 돌려준다.
usize CountVectorMismatches(Span<const VectorCase> cases, Span<const uint8> input) noexcept {
    usize mismatches = 0;
    for (const VectorCase& item : cases) {
        const Span<const uint8> data = input.Left(item.length);
        if (Blake3Hasher::Hash(data) != item.hash) {
            printf("  BLAKE3 %s: length %u one-shot mismatch\n",
                   content_hashing::ActiveKernelName().Data(), static_cast<unsigned>(item.length));
            ++mismatches;
        }

        for (usize piece : VectorPieceSizes) {
            Blake3Hasher hasher;
            for (usize offset = 0; offset < item.length; offset += piece) {
                const usize left = item.length - offset;
                hasher.Update(data.Slice(offset, left < piece ? left : piece));
            }

            if (hasher.Finish() != item.hash) {
                printf("  BLAKE3 %s: length %u pieces of %u mismatch\n",
                       content_hashing::ActiveKernelName().Data(),
                       static_cast<unsigned>(item.length), static_cast<unsigned>(piece));
                ++mismatches;
            }
        }
    }

    return mismatches;
}

// 일부러 틀린 hash_many다(첫 출력 byte를 뒤집는다 — 자가 시험 실패 경로 시험).
void BrokenHashMany(const uint8_t* const* inputs, size_t inputCount, size_t blocks,
                    const uint32_t key[8], uint64_t counter, bool incrementCounter, uint8_t flags,
                    uint8_t flagsStart, uint8_t flagsEnd, uint8_t* out) {
    kernels::PortableKernel().hashMany(inputs, inputCount, blocks, key, counter, incrementCounter,
                                       flags, flagsStart, flagsEnd, out);
    out[0] = static_cast<uint8_t>(out[0] ^ 1u);
}

// 일부러 틀린 compress_xof다(마지막 출력 byte를 뒤집는다).
void BrokenCompressXof(const uint32_t cv[8], const uint8_t block[64], uint8_t blockLength,
                       uint64_t counter, uint8_t flags, uint8_t out[64]) {
    kernels::PortableKernel().compressXof(cv, block, blockLength, counter, flags, out);
    out[63] = static_cast<uint8_t>(out[63] ^ 0x80u);
}

// 공식 벡터 전부가 커널마다 맞는다. 없는 커널은 건너뛰었다고 출력한다.
TEST(ContentHashing_Blake3OfficialVectors) {
    Array<VectorCase> cases(Allocator_());
    REQUIRE(LoadVectors(cases));
    REQUIRE(cases.Size() == 35);
    const usize longest = cases[cases.Size() - 1].length;
    Array<uint8> input(Allocator_());
    REQUIRE(input.TryResize(longest));
    for (usize i = 0; i < longest; ++i) {
        input[i] = static_cast<uint8>(i % VectorPatternPeriod);
    }

    for (const KernelChoice& choice : KernelChoices) {
        // mask를 걸어도 그 커널을 고르지 않으면 이 CPU에 없는 것이다.
        ScopedKernelMask mask(choice.mask);
        if (content_hashing::ActiveKernelName() != StringView(choice.name)) {
            printf("  ContentHashing_Blake3OfficialVectors: %s skipped (CPU lacks it)\n",
                   choice.name);
            continue;
        }

        CHECK(CountVectorMismatches(cases.View(), input.View()) == 0);
        // 계산하는 동안 mask가 바뀌지 않았는지(그 커널로 돌았는지) 다시 본다.
        CHECK(content_hashing::ActiveKernelName() == StringView(choice.name));
    }
}

// 이 CPU의 실제 커널은 모두 자가 시험을 통과하고, 감지 결과는 CPU 기능을 넘지 않는다.
TEST(ContentHashing_Blake3KernelsPassSelfTest) {
    const uint32 cpu = kernels::SelectKernelFeatures(platform::QueryCpuFeatures());
    CHECK(kernels::PassesSelfTest(kernels::PortableKernel()));
    for (const kernels::Blake3Kernel& kernel : kernels::NativeKernels()) {
        if ((cpu & kernel.features) != kernel.features) {
            printf("  ContentHashing_Blake3KernelsPassSelfTest: %.*s skipped (CPU lacks it)\n",
                   static_cast<int>(kernel.name.ByteCount()), kernel.name.Data());
            continue;
        }

        CHECK(kernels::PassesSelfTest(kernel));
    }

    CHECK(kernels::CheckedKernelFeatures() == cpu);
    CHECK(kernels::CheckKernels(cpu, kernels::NativeKernels()) == cpu);
}

// 틀린 커널은 그 bit만 꺼지고 다른 bit는 남는다(hash_many·compress 각각).
TEST(ContentHashing_Blake3FailedKernelIsDisabled) {
    const kernels::Blake3Kernel& portable = kernels::PortableKernel();
    const kernels::Blake3Kernel brokenMany = {"BrokenMany", kernels::Blake3Avx2, &BrokenHashMany,
                                              nullptr, nullptr};
    const kernels::Blake3Kernel brokenXof = {"BrokenXof", kernels::Blake3Sse41, portable.hashMany,
                                             portable.compressInPlace, &BrokenCompressXof};
    const kernels::Blake3Kernel good = {"Good", kernels::Blake3Sse2, portable.hashMany,
                                        portable.compressInPlace, portable.compressXof};
    CHECK(!kernels::PassesSelfTest(brokenMany));
    CHECK(!kernels::PassesSelfTest(brokenXof));
    CHECK(kernels::PassesSelfTest(good));

    const kernels::Blake3Kernel kernels[] = {good, brokenXof, brokenMany};
    const uint32 candidate = kernels::Blake3Sse2 | kernels::Blake3Ssse3 | kernels::Blake3Sse41 |
                             kernels::Blake3Avx | kernels::Blake3Avx2;
    CHECK(kernels::CheckKernels(candidate, Span<const kernels::Blake3Kernel>(kernels)) ==
          (kernels::Blake3Sse2 | kernels::Blake3Ssse3 | kernels::Blake3Avx));

    // 후보 bit가 없는 커널은 시험하지 않는다(틀려도 그대로).
    CHECK(kernels::CheckKernels(kernels::Blake3Sse2, Span<const kernels::Blake3Kernel>(kernels)) ==
          kernels::Blake3Sse2);
}

// 커널 이름은 dispatch 우선순위를 따른다.
TEST(ContentHashing_Blake3KernelNames) {
#if ROCKS_ARCH_X64
    CHECK(kernels::KernelName(0) == StringView("Portable"));
    CHECK(kernels::KernelName(kernels::Blake3Sse2) == StringView("SSE2"));
    CHECK(kernels::KernelName(kernels::Blake3Sse2 | kernels::Blake3Sse41) == StringView("SSE4.1"));
    CHECK(kernels::KernelName(kernels::Blake3Sse41 | kernels::Blake3Avx2) == StringView("AVX2"));
    CHECK(kernels::KernelName(kernels::Blake3Avx2 | kernels::Blake3Avx512F) == StringView("AVX2"));
    CHECK(kernels::KernelName(kernels::Blake3AllFeatures) == StringView("AVX-512"));
#else
    CHECK(kernels::KernelName(0) == StringView("NEON"));
#endif
    const StringView active = content_hashing::ActiveKernelName();
    CHECK(active == kernels::KernelName(kernels::CheckedKernelFeatures()));
    printf("  ContentHashing_Blake3KernelNames: active kernel %.*s\n",
           static_cast<int>(active.ByteCount()), active.Data());
}

// Finish 뒤 처음 상태로 돌아가고, 복사본은 따로 이어 가며, 빈 Update는 아무것도 바꾸지 않는다.
TEST(ContentHashing_Blake3HasherState) {
    const uint8 abc[] = {'a', 'b', 'c'};
    const ContentHash empty = Blake3Hasher::Hash(Span<const uint8>());
    char hex[ContentHash::HexBytes + 1];
    empty.ToHex(hex);
    CHECK(StringView(hex) ==
          StringView("af1349b9f5f9a1a6a0404dea36dcc9499bcb25c9adc112b7cc9a93cae41f3262"));

    Blake3Hasher hasher;
    hasher.Update(Span<const uint8>(abc));
    hasher.Update(Span<const uint8>());
    Blake3Hasher copy = hasher;
    const ContentHash first = hasher.Finish();
    CHECK(first == Blake3Hasher::Hash(Span<const uint8>(abc)));
    CHECK(hasher.Finish() == empty);
    CHECK(copy.Finish() == first);

    hasher.Update(Span<const uint8>(abc));
    hasher.Reset();
    CHECK(hasher.Finish() == empty);
}

} // namespace blake3_hasher_tests_file
