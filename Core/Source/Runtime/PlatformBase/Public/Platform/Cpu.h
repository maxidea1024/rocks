#pragma once

#include <Base/Compiler.h>

// 실행 중인 CPU의 명령어 확장 지원 여부다. 빌드는 기준 명령(x64: SSE2, ARM64: NEON)만 쓰고, 더 넓은
// 명령(AVX2 등)을 쓰는 경로는 실행 시 이 값으로 고른다.
//
// 사용 예:
//   const platform::CpuFeatures& cpu = platform::QueryCpuFeatures();
//   if (cpu.avx2 && cpu.fma) { RunAvx2Path(); } else { RunBaselinePath(); }
namespace rocks::platform {

struct CpuFeatures {
    // x64. ssse3·sse41·sse42는 CPUID에서 서로 독립 bit다(실제 CPU는 함께 갖추지만 가상 머신이
    // 일부만 가릴 수 있다).
    bool ssse3 = false;
    bool sse41 = false;
    bool sse42 = false;
    bool popcnt = false;
    // AVX 계열은 CPU 지원과 OS의 YMM 상태 저장 지원(XGETBV)이 모두 있을 때만 true다.
    bool avx = false;
    bool avx2 = false;
    bool fma = false;
    bool bmi2 = false;
    // AVX-512 Foundation·Vector Length 확장이다. CPU 지원과 OS의 opmask·ZMM 상태 저장 지원(XCR0 bit
    // 5·6·7과 YMM bit)이 모두 있을 때만 true다(BLAKE3 AVX-512 커널 — Docs/Design/ContentHash.ko.md
    // CH10).
    bool avx512f = false;
    bool avx512vl = false;
    // AES-NI(AESENC 등)·carry-less 곱셈(PCLMULQDQ)·SHA 확장(SHA256RNDS2 등)이다. 명령 자체는 XMM만
    // 쓰므로 AVX와 독립이다. 암호 모듈(Crypto)은 AES 경로에 aes·pclmulqdq·avx를 모두
    // 요구한다(Docs/Design/Crypto.ko.md 6절).
    bool aes = false;
    bool pclmulqdq = false;
    bool sha = false;

    // ARM64 기준 SIMD다(ARM64에서는 항상 true).
    bool neon = false;
    // ARMv8 Crypto Extensions의 선택 기능이다(FEAT_AES·FEAT_PMULL·FEAT_SHA256). 저가 SoC에는 없을
    // 수 있다. Apple Silicon은 모두 갖춘다. 감지: macOS sysctl hw.optional.arm.FEAT_*, Android
    // getauxval(AT_HWCAP).
    bool armAes = false;
    bool armPmull = false;
    bool armSha2 = false;
    // FEAT_DIT(Data Independent Timing, ARMv8.4)다. 지금은 macOS만 감지하고(sysctl
    // hw.optional.arm.FEAT_DIT) 다른 OS는 false다. 켜고 끄기는 Platform/DataIndependentTiming.h다.
    bool armDit = false;
    // FEAT_SB(speculation barrier 명령 SB, ARMv8.5)다. DIT를 켠 뒤 barrier로 쓴다(없으면 DSB·ISB).
    // armDit와 같이 지금은 macOS만 감지한다(sysctl hw.optional.arm.FEAT_SB).
    bool armSb = false;
};

// 처음 호출할 때 한 번 조사하고 이후 같은 값을 돌려준다. 여러 스레드에서 동시에 불러도 된다.
ROCKS_PLATFORMBASE_API const CpuFeatures& QueryCpuFeatures() noexcept;

} // namespace rocks::platform
