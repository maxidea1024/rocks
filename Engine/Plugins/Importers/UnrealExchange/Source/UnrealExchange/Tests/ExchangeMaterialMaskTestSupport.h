#pragma once

#include <Base/Types.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

// 교환 물리 재질 마스크 시험이 함께 쓰는 문서와 그림이다(Docs/Design/UnrealExchange 19.7절).
namespace rocks::exchange_test {

// UE 저장 순서(파랑, 초록, 빨강, 알파)의 8×2 그림이다. 윗줄은 빨강, 초록, 파랑, 청록, 자홍, 노랑,
// 흰색, 검정이고 아랫줄은 그 역순이다.
inline constexpr uint32 MaskSizeX = 8;
inline constexpr uint32 MaskSizeY = 2;
inline constexpr uint8 MaskPixels[MaskSizeX * MaskSizeY * 4] = {
    0,   0,   255, 255, 0,   255, 0,   255, 255, 0,   0,   255, 255, 255, 0,   255,
    255, 0,   255, 255, 0,   255, 255, 255, 255, 255, 255, 255, 0,   0,   0,   255,
    0,   0,   0,   255, 255, 255, 255, 255, 0,   255, 255, 255, 255, 0,   255, 255,
    255, 255, 0,   255, 255, 0,   0,   255, 0,   255, 0,   255, 0,   0,   255, 255};

// 그림의 mip 하나다.
struct MaskMip {
    uint32 sizeX = 0;
    uint32 sizeY = 0;
    Span<const uint8> bytes{};
};

// data.mask로 쓸 그림이다. layout과 components는 blob의 배치다. layers와 blocks는 적는 수뿐이고
// 자료는 늘 하나다.
struct MaskPicture {
    StringView format = "BGRA8";
    StringView layout = "u8";
    uint32 components = 4;
    StringView gamma = "sRGB";
    Span<const MaskMip> mips{};
    uint32 layers = 1;
    uint32 blocks = 1;
};

// picture를 data.mask의 JSON 값으로 out에 쓴다.
inline bool AppendMaskPicture(const MaskPicture& picture, StringBuilderBase& out) noexcept {
    const MaskMip& first = picture.mips[0];
    bool ok = static_cast<bool>(out.TryAppendFormat(
        "{{\"format\": \"{}\", \"compression\": \"None\", \"lossyOrigin\": null, \"longLat\": "
        "false, \"numLayers\": {}, \"numBlocks\": {}, \"layers\": [{{\"format\": \"{}\", "
        "\"gammaSpace\": \"{}\"}}], \"blocks\": [{{\"blockX\": 0, \"blockY\": 0, \"sizeX\": {}, "
        "\"sizeY\": {}, \"numSlices\": 1, \"numMips\": {}, \"mips\": [",
        picture.format, picture.layers, picture.blocks, picture.format, picture.gamma, first.sizeX,
        first.sizeY, picture.mips.Size()));
    for (usize index = 0; index < picture.mips.Size() && ok; ++index) {
        const MaskMip& mip = picture.mips[index];
        char hex[ContentHash::HexBytes + 1];
        ContentHasher::Hash(mip.bytes).ToHex(hex);
        ok = static_cast<bool>(out.TryAppendFormat(
            "{}{{\"sizeX\": {}, \"sizeY\": {}, \"numSlices\": 1, \"pixels\": [{{\"blob\": \"{}\", "
            "\"bytes\": {}, \"layout\": \"{}\", \"components\": {}, \"count\": {}}}]}}",
            index == 0 ? StringView() : StringView(", "), mip.sizeX, mip.sizeY,
            StringView(hex, ContentHash::HexBytes), mip.bytes.Size(), picture.layout,
            picture.components, uint64{mip.sizeX} * mip.sizeY));
    }

    return ok && out.TryAppend("]}]}");
}

// objectPath의 마스크 에셋 문서다. settings와 data는 JSON 값 원문이다.
inline bool AppendMaskDocument(StringView objectPath, StringView settings, StringView data,
                               StringBuilderBase& out) noexcept {
    return static_cast<bool>(out.TryAppendFormat(
        "{{\"objectPath\": \"{}\", \"class\": \"PhysicalMaterialMask\", \"ueClass\": "
        "\"/Script/Engine.PhysicalMaterialMask\", \"dependencies\": [], \"diagnostics\": [], "
        "\"settings\": {}, \"data\": {}}}\n",
        objectPath, settings, data));
}

} // namespace rocks::exchange_test
