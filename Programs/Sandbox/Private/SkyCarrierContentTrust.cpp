#include "SkyCarrierContentTrust.h"

#include <AssetRuntime/ContentSignature.h>
#include <EngineAssets/EngineAssetsSubsystem.h>

namespace sandbox {

namespace {

// `content-sign keygen`이 만든 공개 키다. 짝이 되는 비밀 키는 저장소에 두지 않는다. 키를 바꾸면 이
// 값과 묶음을 함께 새로 만든다.
constexpr rocks::TrustedContentKey Keys[] = {
    {rocks::crypto::KeyId{rocks::Guid{0x54dfe4900e534776ull, 0xb568d69d270d071bull}},
     rocks::crypto::Ed25519PublicKey{{0xe6, 0x60, 0xe2, 0x1f, 0x02, 0x1e, 0xfb, 0x9c,
                                      0xee, 0x26, 0x4b, 0x46, 0x80, 0xe6, 0xcc, 0x6c,
                                      0x11, 0xdf, 0xcc, 0xf0, 0xa2, 0xe0, 0xb5, 0x7a,
                                      0xc9, 0x58, 0xf6, 0xcb, 0x86, 0xc8, 0xe6, 0x4e}}},
};

// `content-sign sign`에 준 --product·--channel과 같아야 한다.
constexpr rocks::StringView Product = "RocksSandbox";
constexpr rocks::StringView Channel = "sky-carrier";

} // namespace

bool TrustSkyCarrierContent() noexcept {
    auto scope = rocks::MakeContentScope(Product, Channel);
    if (!scope) {
        return false;
    }

    static rocks::ContentTrust trust;
    trust.keys = rocks::Span<const rocks::TrustedContentKey>(Keys);
    trust.scope = scope.Value();
    rocks::EngineAssetsSubsystem::SetContentTrust(&trust);
    return true;
}

} // namespace sandbox
