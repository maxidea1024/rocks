#include "PlumeAllocator.h"
#include "PlumeSpriteRendererInfoRuntime.h"

#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeSpriteRendererProperties.generated.h>
#include <Plume/SpriteRendererInfoPort.h>

// sprite 렌더러 정보 포트다(Docs/Design/Plume/09-DataPorts/09.14-Pu8f3RendererInfoPorts.ko.md
// 9.14.1·9.14.3절).
namespace rocks {

namespace {

// 렌더러 값을 실행 값으로 옮긴다(enum은 값, Vec2d는 성분마다 가장 가까운 float — UE
// FVector2f(FVector2D)).
PlumeSpriteRendererInfoValues SpriteValues(PlumeRendererSourceMode sourceMode,
                                           PlumeSpriteAlignment alignment, PlumeSpriteFacing facing,
                                           bool subImageBlend, const Vec2d& subImageSize,
                                           bool valid) noexcept {
    PlumeSpriteRendererInfoValues values;
    values.valid = valid;
    values.sourceMode = static_cast<int32>(sourceMode);
    values.alignment = static_cast<int32>(alignment);
    values.facing = static_cast<int32>(facing);
    values.subImageBlend = subImageBlend;
    values.subImageSize[0] = static_cast<float>(subImageSize.x);
    values.subImageSize[1] = static_cast<float>(subImageSize.y);
    return values;
}

} // namespace

SpriteRendererInfoPort::SpriteRendererInfoPort(Allocator& allocator) noexcept
    : RendererInfoPortBase(allocator) {
}

bool SpriteRendererInfoPort::Equals(const PlumeDataPort& other) const noexcept {
    return static_cast<const SpriteRendererInfoPort&>(other).spriteRenderer.Handle() ==
           spriteRenderer.Handle();
}

Result<void> SpriteRendererInfoPort::CopyToInternal(const PlumePortCopyTarget& target,
                                                    PlumeDataPort& destination) const noexcept {
    const ObjectHandle renderer = spriteRenderer.Handle();
    // 원본 Registry를 모르면 참조를 옮길 수 없다(PlumeCopyPort가 채운다 — 직접 부른 쪽이 비우면
    // 조용히 같은 Registry로 보지 않는다).
    if (!renderer.IsNull() && target.sourceRegistry == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!renderer.IsNull() && target.sourceRegistry != &target.registry) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto& out = static_cast<SpriteRendererInfoPort&>(destination);
    return target.registry.SetReference(target.access, target.destination, out.spriteRenderer,
                                        renderer);
}

Result<UniquePtr<PlumePortRuntime>>
SpriteRendererInfoPort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    using RuntimeResult = Result<UniquePtr<PlumePortRuntime>>;
    PlumeSpriteRendererInfoValues values;
    const ObjectHandle renderer = spriteRenderer.Handle();
    if (renderer.IsNull()) {
        // 렌더러 기본값이다(UE GetDefault — 리플렉션 기본값과 같다, 시험이 대조한다).
        values = SpriteValues(PlumeRendererSourceMode::Particles, PlumeSpriteAlignment::Automatic,
                              PlumeSpriteFacing::Automatic, true, Vec2d(1.0, 1.0), false);
    } else {
        if (source.registry == nullptr || source.access == nullptr) {
            return RuntimeResult::Failure(ErrorCode::InvalidArgument);
        }

        auto borrowed =
            source.registry->Resolve<PlumeSpriteRendererProperties>(*source.access, renderer);
        if (!borrowed) {
            return RuntimeResult::Failure(borrowed.Error());
        }

        auto read = borrowed.Value().Get();
        if (!read) {
            return RuntimeResult::Failure(read.Error());
        }

        const PlumeSpriteRendererProperties& sprite = *read.Value();
        values = SpriteValues(sprite.sourceMode, sprite.alignment, sprite.facing,
                              sprite.subImageBlend, sprite.subImageSize, true);
    }

    auto made =
        UniquePtr<PlumeSpriteRendererInfoRuntime>::TryMake(detail::PlumeAllocator(), values);
    if (!made) {
        return RuntimeResult::Failure(made.Error());
    }

    return RuntimeResult::Success(Move(made.Value()));
}

ObjectHandle SpriteRendererInfoPort::RendererHandle() const noexcept {
    return spriteRenderer.Handle();
}

} // namespace rocks
