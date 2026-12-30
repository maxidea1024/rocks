#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

// 셰이더 Record 값 4(Statistics)의 배치와 SPIR-V 명령 세기다(Docs/Design/ShaderSystem 16.3절
// SSD103). 워커의 형식 처리기가 통계를 켠 job에 두고, 메인 프로세스가 읽는다.
//
// 배치(little-endian): u32 배치 버전(ShaderStatisticsVersion), u8 센 코드(ShaderStatisticsSource),
// u32 명령 수, u32 텍스처 명령 수, u32 흐름 제어 명령 수.
//
// 사용 예(워커):
//   auto counted = CountSpirvInstructions(words);
//   if (counted) { AddShaderJobStatistics(result, counted.Value()); }
//
// 사용 예(메인 프로세스):
//   auto statistics = DecodeShaderStatistics(values.Part(ShaderNuggetValue::Statistics).View());
//
// 스레드: 모든 함수는 재진입 가능하다.
namespace rocks::shader {

inline constexpr uint32 ShaderStatisticsVersion = 1;

// 무엇의 명령을 세었는가다. 종류가 다르면 수를 견주지 않는다.
enum class ShaderStatisticsSource : uint8 {
    Dxbc = 1,
    Dxil = 2,
    // Vulkan의 코드이거나, OpenGL ES·Metal 원문으로 바꾸기 전의 중간 코드다.
    SpirV = 3
};

struct ShaderStatistics {
    ShaderStatisticsSource source = ShaderStatisticsSource::SpirV;
    uint32 instructions = 0;
    uint32 textureInstructions = 0;
    uint32 flowControlInstructions = 0;

    bool operator==(const ShaderStatistics&) const noexcept = default;
};

// 값 4 byte를 만든다(out은 먼저 비운다). 오류: 모르는 종류 InvalidArgument, 할당 실패 OutOfMemory.
ROCKS_SHADERCOMPILERCOMMON_API Result<void> EncodeShaderStatistics(const ShaderStatistics& value,
                                                                   Array<uint8>& out) noexcept;

// 값 4 byte를 읽는다. 크기·버전·종류가 다르면 CorruptData다.
ROCKS_SHADERCOMPILERCOMMON_API Result<ShaderStatistics>
DecodeShaderStatistics(Span<const uint8> bytes) noexcept;

// SPIR-V 모듈(머리 포함)의 함수 안 명령을 센다. 값을 옮기기만 하는 명령은 빼므로(SSD103) 장치가
// 실행하는 수의 어림이다. 모듈이 망가졌으면 CorruptData다.
ROCKS_SHADERCOMPILERCOMMON_API Result<ShaderStatistics>
CountSpirvInstructions(Span<const uint32> module) noexcept;

} // namespace rocks::shader
