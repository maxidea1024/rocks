// 식생 타입의 기본값과 값 검사(Docs/Design/Foliage 8.3절).
#include <Core/Error.h>
#include <Foliage/FoliageType.h>

namespace rocks {

namespace {

// 식생은 고르기 전에는 충돌이 없다(UE UFoliageType 생성자).
constexpr StringView FoliageDefaultCollisionProfile = "NoCollision";

bool IsFoliageRange(int32 value, int32 last) noexcept {
    return value >= 0 && value <= last;
}

bool AreFoliageEnumsKnown(const FoliageType& type) noexcept {
    return static_cast<uint8>(type.mobility) <= static_cast<uint8>(ComponentMobility::Movable) &&
           static_cast<uint8>(type.customDepthStencilWriteMask) <=
               static_cast<uint8>(RendererStencilMask::Mask128) &&
           static_cast<uint8>(type.virtualTextureMainPass) <=
               static_cast<uint8>(VirtualTextureMainPass::Always);
}

} // namespace

FoliageType::FoliageType(Allocator& allocator) noexcept
    : virtualTextures(allocator), collisionProfileName(allocator), bodySettings(allocator) {
    (void)collisionProfileName.TryAssign(FoliageDefaultCollisionProfile);
}

Result<void> FoliageType::ValidateValues() const noexcept {
    const bool distances = startCullDistance >= 0 && endCullDistance >= 0 &&
                           (endCullDistance == 0 || endCullDistance >= startCullDistance) &&
                           worldPositionOffsetDisableDistance >= 0;
    const bool valid = distances && virtualTextures.Size() <= MaxVirtualTextures &&
                       IsFoliageRange(virtualTextureCullMips, MaxVirtualTextureCullMips) &&
                       IsFoliageRange(customDepthStencilValue, MaxCustomDepthStencilValue) &&
                       !collisionProfileName.IsEmpty() && AreFoliageEnumsKnown(*this);
    return valid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks
