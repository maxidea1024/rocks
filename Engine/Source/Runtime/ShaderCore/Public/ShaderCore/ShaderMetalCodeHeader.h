#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>

// Metal 셰이더 코드 머리 v1이다(셰이더 Record 값 1 앞부분 — Docs/Design/ShaderSystem 7.2절 4항
// Metal).
//
// Metal은 compute dispatch 때 스레드 그룹 크기를 API로 넘긴다(HLSL numthreads·SPIR-V LocalSize는
// MSL 함수에 남지 않는다). 그래서 Metal 형식 처리기(ShaderFormatMetal)는 코드 앞에 이 머리를 두고
// 장치(MetalGraphics)는 머리를 떼어 그룹 크기를 읽은 뒤 나머지(metallib 또는 개발 대체 MSL 소스)를
// 연다.
//
// byte 형식(little-endian, 이 순서): 4 byte 표지 "RMTC", u32 버전(= ShaderMetalCodeHeaderVersion),
// u32 스레드 그룹 크기 x·y·z(compute만, 다른 단계는 0), 그 뒤 코드.
//
// 사용 예(장치):
//   shader::ShaderMetalCodeHeader header;
//   Span<const uint8> library;
//   if (!shader::ReadShaderMetalCodeHeader(code, header, library)) { 거부 }
namespace rocks::shader {

inline constexpr uint32 ShaderMetalCodeHeaderVersion = 1;
inline constexpr usize ShaderMetalCodeHeaderBytes = 20;
inline constexpr uint8 ShaderMetalCodeMagic[4] = {'R', 'M', 'T', 'C'};

struct ShaderMetalCodeHeader {
    uint32 threadGroupSize[3] = {};
};

// header를 out 앞 ShaderMetalCodeHeaderBytes byte에 쓴다(out이 짧으면 false).
inline bool WriteShaderMetalCodeHeader(const ShaderMetalCodeHeader& header,
                                       Span<uint8> out) noexcept {
    if (out.Size() < ShaderMetalCodeHeaderBytes) {
        return false;
    }

    const uint32 words[4] = {ShaderMetalCodeHeaderVersion, header.threadGroupSize[0],
                             header.threadGroupSize[1], header.threadGroupSize[2]};
    for (usize index = 0; index < 4; ++index) {
        out[index] = ShaderMetalCodeMagic[index];
    }

    for (usize word = 0; word < 4; ++word) {
        for (usize byte = 0; byte < 4; ++byte) {
            out[4 + word * 4 + byte] = static_cast<uint8>(words[word] >> (byte * 8));
        }
    }

    return true;
}

// code의 머리를 읽고 나머지를 body로 돌려준다. 표지·버전이 다르면 false다.
inline bool ReadShaderMetalCodeHeader(Span<const uint8> code, ShaderMetalCodeHeader& header,
                                      Span<const uint8>& body) noexcept {
    if (code.Size() < ShaderMetalCodeHeaderBytes) {
        return false;
    }

    for (usize index = 0; index < 4; ++index) {
        if (code[index] != ShaderMetalCodeMagic[index]) {
            return false;
        }
    }

    uint32 words[4] = {};
    for (usize word = 0; word < 4; ++word) {
        for (usize byte = 0; byte < 4; ++byte) {
            words[word] |= static_cast<uint32>(code[4 + word * 4 + byte]) << (byte * 8);
        }
    }

    if (words[0] != ShaderMetalCodeHeaderVersion) {
        return false;
    }

    header.threadGroupSize[0] = words[1];
    header.threadGroupSize[1] = words[2];
    header.threadGroupSize[2] = words[3];
    body = Span<const uint8>(code.Data() + ShaderMetalCodeHeaderBytes,
                             code.Size() - ShaderMetalCodeHeaderBytes);
    return true;
}

} // namespace rocks::shader
