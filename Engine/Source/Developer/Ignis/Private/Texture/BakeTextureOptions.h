#pragma once

#include <TextureTools/TextureBuild.h>

namespace rocks::bake_texture {

// 굽기 텍스처를 읽고 빌드하는 방식이다. ReadBakeTextureInput과 BuildBakeTexture에 같은 값을 준다.
struct BakeTextureOptions {
    // 머티리얼은 Stored(런타임 텍스처 view가 항등 — 결정 IGD57), 하늘·IES는 Swizzled다.
    TextureLinearChannels channels = TextureLinearChannels::Stored;
    // 첫 mip만 만든다(하늘·IES).
    bool firstMipOnly = false;
};

} // namespace rocks::bake_texture
