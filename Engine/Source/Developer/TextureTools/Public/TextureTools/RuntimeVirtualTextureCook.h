#pragma once

#include <AssetCooker/CookProcessor.h>

// 런타임 가상 텍스처 에셋의 쿠킹이다(Docs/Design/VirtualTexture 5.1절). 값을 검사하고 필드를 그대로
// 쓴다. 고치지 않는다.
//
// 사용 예(호스트 — 명령 동안 처리기를 쥔다):
//   RuntimeVirtualTextureCookProcessor virtualTextureCook;
//   RegisterRuntimeVirtualTextureCookProcessor(&virtualTextureCook, table);
namespace rocks {

// 처리기 정체성이다(쿠킹 패키지에 쓰는 칸이 바뀌면 버전 Guid를 바꾼다).
inline constexpr NuggetProcessorId RuntimeVirtualTextureCookProcessorId{
    Guid{0x524f434b52565443ull, 0x0000000000000001ull},
    Guid{0x524f434b52565456ull, 0x0000000000000001ull}};

// 상태가 없다. Cook 오류: 만들 수 없는 값(CheckRuntimeVirtualTexture) InvalidSetting
// (InvalidArgument, detail = RuntimeVirtualTextureIssue 번호), 다른 클래스의 대표 에셋
// TypeMismatch, 쓰기 오류.
class ROCKS_TEXTURETOOLS_API RuntimeVirtualTextureCookProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return RuntimeVirtualTextureCookProcessorId;
    }

    Result<void> Cook(CookContext& context) const noexcept override;
};

// 쿠킹 처리기 등록이다(AssetCookProcessorSetup — state = RuntimeVirtualTextureCookProcessor*, 명령
// 동안 산다). 오류: null state InvalidArgument, CookProcessorTable::Register의 오류.
ROCKS_TEXTURETOOLS_API Result<void>
RegisterRuntimeVirtualTextureCookProcessor(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks
