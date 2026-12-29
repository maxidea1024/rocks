#pragma once

#include <Base/Types.h>

namespace sandbox {

// 텍스처 스트리밍 시험 장면에서 판을 놓는 방법이다(Docs/Design/TextureStreaming 5.9.2절).
enum class TextureStreamingPlace : rocks::uint8 {
    // 정적 메시 하나다.
    Mesh,
    // 크기가 1/4인 메시를 4배로 키운 인스턴스 하나다.
    Instanced,
    // Polyte 메시다.
    Polyte,
    // 빛을 받는 Masked 판과, 그 그림자를 받는 뒤의 벽이다.
    Masked,
    // 카메라 뒤에 있어 그림에 나오지 않는다.
    Hidden
};

// 시험 장면의 판 하나다. 표(TextureStreamingPanels.h)는 make_streaming.py가 만든다.
struct TextureStreamingPanel {
    // 머티리얼 이름은 `M_Stream<name>`이다.
    const char* name;
    // 텍스처의 AssetId 글이다. 여러 판이 같은 텍스처를 쓰기도 한다.
    const char* texture;
    // 스트리밍하지 않는 짝 텍스처의 AssetId 글이다. 기준 장면이 이것을 쓴다.
    const char* wholeTexture;
    TextureStreamingPlace place;
    // 가운데의 자리(cm)다. 카메라는 원점에서 +X를 본다.
    double x;
    double y;
    double z;
    // 한 변의 길이(cm)와, 위가 멀어지게 눕힌 각도(도)다.
    double size;
    double tilt;
    // 전체 mip 수다.
    rocks::uint32 mips;
    // 판이 읽는 가장 큰 mip의 번호다. 머티리얼이 mip을 정했으면 그 mip이다. 이 mip까지 상주하면
    // 그림은 다 올라온 것과 같고, 모자라면 남은 가장 큰 mip의 색이 된다.
    rocks::uint32 sampledMip;
    // render.texture_streaming.boost가 1일 때와 2일 때 계획이 정해야 하는 mip 수다. 머티리얼이
    // mip을 정한 판은 크기를 재지 않으므로 전체다. 0이면 표가 값을 정하지 않는다: 계획에 들지
    // 않거나 식으로 정해지지 않는 판이다.
    rocks::uint32 defaultMips;
    rocks::uint32 boostedMips;
};

} // namespace sandbox
