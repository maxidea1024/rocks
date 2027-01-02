#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// 머티리얼 생성 원문의 자원 이름이다(Docs/Design/MaterialSystem 7.4절 9항, UiToolkit 41.11절 2항).
// 원문 작성기(MaterialCompiler)가 이 이름으로 쓰고, 머티리얼 pass를 여는
// 렌더러(Renderer·UiRender)가 이 이름으로 binding 자리를 찾는다 — 셋이 같은 상수를 쓴다.
//   상수 블록                 MaterialConstants
//   텍스처 slot k              MaterialTexture<k>
//   그 짝 샘플러               MaterialTexture<k>Sampler
//   공유 샘플러                SharedWrapSampler·SharedClampSampler
//   SVT slot k(Renderer 48.10절 2) page table MaterialTexture<k>, tile
//   MaterialTexture<k>TileA·TileB,
//                              tile 샘플러 MaterialTexture<k>TileASampler·TileBSampler(텍스처
//                              X마다 XSampler 하나 — ShaderSystem 7.2절 9항), packed 블록
//                              MaterialTexture<k>Uniforms(MaterialTexture<k>Packed0·Packed1)
//
// 런타임 가상 텍스처 slot k(VirtualTexture 7.2절)는 페이지 테이블 MaterialTexture<k>, 내용 종류가
// 쓰는 만큼의 layer MaterialTexture<k>Layer0–2, 상수 블록 MaterialTexture<k>Uniforms를 묶는다. 상수
// 블록은 float4 배열 MaterialTexture<k>Constants 하나다. layer는 SharedClampSampler로 읽는다.
//
// 사용 예(렌더러가 slot 자리를 찾을 때):
//   char name[material::MaterialTextureNameBytes];
//   const auto slot = graphics::FindTextureSlot(layout, material::MaterialTextureName(k, name));
namespace rocks::material {

inline constexpr StringView MaterialConstantsName("MaterialConstants");
// 파라미터 컬렉션 상수 블록이다(artifact의 collections 번호 순 — MaxMaterialCollections개).
inline constexpr StringView MaterialCollectionNames[] = {StringView("MaterialCollection0"),
                                                         StringView("MaterialCollection1")};
inline constexpr StringView MaterialTexturePrefix("MaterialTexture");
inline constexpr StringView MaterialSamplerSuffix("Sampler");
inline constexpr StringView SharedWrapSamplerName("SharedWrapSampler");
inline constexpr StringView SharedClampSamplerName("SharedClampSampler");
inline constexpr StringView SparseVolumeTileASuffix("TileA");
inline constexpr StringView SparseVolumeTileBSuffix("TileB");
inline constexpr StringView SparseVolumeTileASamplerSuffix("TileASampler");
inline constexpr StringView SparseVolumeTileBSamplerSuffix("TileBSampler");
inline constexpr StringView SparseVolumeUniformsSuffix("Uniforms");
inline constexpr StringView SparseVolumePacked0Suffix("Packed0");
inline constexpr StringView SparseVolumePacked1Suffix("Packed1");
// 가상 텍스처 layer의 접미다(번호 순).
inline constexpr StringView VirtualTextureLayerSuffixes[] = {"Layer0", "Layer1", "Layer2"};
inline constexpr StringView VirtualTextureUniformsSuffix("Uniforms");
inline constexpr StringView VirtualTextureConstantsSuffix("Constants");
// 가상 텍스처 slot 하나의 상수 블록의 float4 수다(배치는 VirtualTexture 7.2절).
inline constexpr uint32 VirtualTextureConstantVectors = 7;
// 텍스처 slot 이름 버퍼 byte 수다(접두 15 + 10진 번호 최대 10자리 + 접미 최대 12 + NUL).
inline constexpr usize MaterialTextureNameBytes = 40;

// "MaterialTexture<slot><suffix>"를 out에 쓰고(NUL 종료) 그 이름을 돌려준다. suffix는 위 접미
// 상수(12 byte 이하)다 — 더 길면 잘린다.
inline StringView MaterialTextureName(uint32 slot, StringView suffix,
                                      char (&out)[MaterialTextureNameBytes]) noexcept {
    usize length = MaterialTexturePrefix.ByteCount();
    for (usize index = 0; index < length; ++index) {
        out[index] = MaterialTexturePrefix.Data()[index];
    }

    char digits[MaterialTextureNameBytes] = {};
    usize count = 0;
    do {
        digits[count++] = static_cast<char>('0' + slot % 10);
        slot /= 10;
    } while (slot != 0);

    while (count > 0) {
        out[length++] = digits[--count];
    }

    for (usize index = 0; index < suffix.ByteCount() && length + 1 < MaterialTextureNameBytes;
         ++index) {
        out[length++] = suffix.Data()[index];
    }

    out[length] = '\0';
    return StringView(out, length);
}

// "MaterialTexture<slot>"을 out에 쓰고(NUL 종료) 그 이름을 돌려준다.
inline StringView MaterialTextureName(uint32 slot, char (&out)[MaterialTextureNameBytes]) noexcept {
    return MaterialTextureName(slot, StringView(), out);
}

} // namespace rocks::material
