#pragma once

#include <AssetCooker/CookProcessor.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Containers/Array.h>
#include <TargetProfiles/TargetProfile.h>
#include <Texture/RenderTargetTexture.h>

// render target 에셋의 쿠킹과 편집 규칙이다(Docs/Design/RenderTargetTexture.ko.md 4.3절). 원본도
// mip도 없어서 텍스처 빌드를 하지 않는다. 쿠킹은 값을 검사하고, 대상 프로필의 LOD 그룹으로 푼
// 샘플러를 platformData.sampler에 채운다. 픽셀 형식과 mip 칸은 비어 있다.
//
// 사용 예(호스트 — 명령 동안 처리기를 쥔다):
//   RenderTargetTextureCookProcessor renderTargetCook;
//   RegisterRenderTargetTextureCookProcessor(&renderTargetCook, table);
namespace rocks {

// 처리기 정체성이다(쿠킹 패키지에 쓰는 칸이 바뀌면 버전 Guid를 바꾼다).
inline constexpr NuggetProcessorId RenderTargetTextureCookProcessorId{
    Guid{0x524f434b52544743ull, 0x0000000000000001ull},
    Guid{0x524f434b52544756ull, 0x0000000000000001ull}};

// texture를 group(대상 프로필의 LOD 그룹)으로 쿠킹한 샘플러다. 주소는 2D와 배열이 에셋의 것이고
// W는 Clamp다. cube와 volume은 모두 Clamp다. dimension은 그 객체의 타입에서 얻은 값이다.
ROCKS_TEXTURETOOLS_API TextureSamplerSettings
RenderTargetCookSampler(const RenderTargetTexture& texture, TextureDimension dimension,
                        const TextureLodGroup& group) noexcept;

// 처리기다(TypeIdOf<RenderTargetTexture>()에 등록 — 클래스 넷에 쓰인다). 상태가 없다. 에디터 객체는
// 쓰는 동안만 고치고 성공과 실패 모두 되돌린다.
//
// Cook 오류: 만들 수 없는 값(CheckRenderTargetDesc) InvalidSetting(InvalidArgument, detail =
// RenderTargetTextureIssue 번호), render target 클래스가 아닌 대표 에셋 TypeMismatch, 쓰기 오류.
class ROCKS_TEXTURETOOLS_API RenderTargetTextureCookProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return RenderTargetTextureCookProcessorId;
    }

    Result<void> Cook(CookContext& context) const noexcept override;
};

// 쿠킹 처리기 등록이다(AssetCookProcessorSetup — state = RenderTargetTextureCookProcessor*, 명령
// 동안 산다). 텍스처 처리기보다 가까운 타입이라 등록 순서와 무관하다. 오류: null state
// InvalidArgument, CookProcessorTable::Register의 오류.
ROCKS_TEXTURETOOLS_API Result<void>
RegisterRenderTargetTextureCookProcessor(void* state, CookProcessorTable& table) noexcept;

// 편집한 값을 정리하는 hook(NormalizeRenderTargetSettings)을 table에 등록한다. 텍스처의 정리
// 규칙(원본·압축·mip)은 부르지 않는다. RegisterTextureTypeHooks가 부른다. 오류: 등록 오류, 할당
// 실패.
ROCKS_TEXTURETOOLS_API Result<void>
RegisterRenderTargetTextureTypeHooks(AssetTypeHookTable& table,
                                     Array<AssetTypeHookRegistration>& tokens) noexcept;

} // namespace rocks
