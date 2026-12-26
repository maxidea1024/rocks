#pragma once

#include <Base/Types.h>
#include <Core/Hash/TypeHash.h>
#include <Object/AssetId.h>

namespace rocks {

// atlas 묶음 하나의 텍스처 칸 수다(계수, 하늘 가림, 정적 그림자).
inline constexpr usize LightmapAtlasTextureCount = 3;

// 렌더 장면이 나눠 쓰는 라이트맵 atlas 한 장 묶음이다(Docs/Design/Renderer 30.6.3절 RS7e1). 셰이더
// 형식의 품질에 맞는 계수 텍스처 하나와 하늘 가림·정적 그림자 텍스처다. 없는 텍스처는 null id다.
struct RenderLightmapAtlasKey {
    AssetId coefficients;
    AssetId skyOcclusion;
    AssetId staticShadow;
    bool highQuality = true;

    bool IsNull() const noexcept {
        return coefficients.IsNull();
    }

    bool operator==(const RenderLightmapAtlasKey&) const noexcept = default;
};

struct RenderLightmapAtlasKeyHash {
    uint64 operator()(const RenderLightmapAtlasKey& key) const noexcept {
        // 계수 텍스처가 atlas마다 다르다.
        return HashCombine(Hash<Guid>{}(key.coefficients.value),
                           MixHash(key.highQuality ? 1u : 0u));
    }
};

// 연결이 쥔 atlas의 준비 상태다.
enum class RenderLightmapAtlasState : uint8 {
    // 쥔 적이 없는 atlas다.
    Unknown,
    // 텍스처를 읽거나 올리는 중이다.
    Loading,
    // 텍스처가 모두 올라갔다. 이 atlas를 쓰는 인스턴스를 같은 packet부터 실을 수 있다.
    Ready,
    // 텍스처 하나가 실패했다.
    Failed
};

} // namespace rocks
