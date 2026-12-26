#pragma once

#include <Base/Types.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

// 텍스처 에셋이나 실행 중에 만든 render target을 가리키는 값이다
// (Docs/Design/RenderTargetTexture.ko.md 6장).
namespace rocks {

// 실행 중에 만든 render target의 번호다(RuntimeRenderTargetStore). 객체가 아니므로 저장하지 않는다.
// 지운 뒤 같은 slot을 다시 써도 세대가 달라 옛 번호가 새 render target을 가리키지 않는다.
struct RuntimeRenderTargetId {
    SlotHandle slot;
    // 만든 저장소의 번호다(프로세스 안에서 겹치지 않는다).
    uint32 store = 0;

    constexpr bool IsNull() const noexcept {
        return slot.generation == 0;
    }

    bool operator==(const RuntimeRenderTargetId&) const noexcept = default;
};

// 텍스처 에셋 또는 실행 중 render target이다. 둘 가운데 하나만 채운다(둘 다 비면 없음). AssetId를
// 받던 자리에 그대로 쓰도록 두 값에서 암시로 만든다.
//
// 사용 예:
//   textures.WriteTarget(targetAsset);        // AssetId
//   textures.WriteTarget(runtimeTargetId);    // RuntimeRenderTargetId
//   if (target.IsRuntime()) { ... target.runtime ... }
struct RenderTargetRef {
    AssetId asset;
    RuntimeRenderTargetId runtime;

    constexpr RenderTargetRef() noexcept = default;

    constexpr RenderTargetRef(AssetId value) noexcept : asset(value) {
    }

    constexpr RenderTargetRef(RuntimeRenderTargetId value) noexcept : runtime(value) {
    }

    constexpr bool IsRuntime() const noexcept {
        return !runtime.IsNull();
    }

    constexpr bool IsNull() const noexcept {
        return asset.IsNull() && runtime.IsNull();
    }

    bool operator==(const RenderTargetRef&) const noexcept = default;
};

template <>
struct Hash<RuntimeRenderTargetId> {
    uint64 operator()(const RuntimeRenderTargetId& value) const noexcept {
        return HashCombine(MixHash(value.store),
                           (static_cast<uint64>(value.slot.generation) << 32) | value.slot.index);
    }
};

template <>
struct Hash<RenderTargetRef> {
    uint64 operator()(const RenderTargetRef& value) const noexcept {
        return value.IsRuntime() ? Hash<RuntimeRenderTargetId>{}(value.runtime)
                                 : Hash<Guid>{}(value.asset.value);
    }
};

// 에셋이면 그 id, 실행 중 render target이면 "runtime:저장소:slot:세대"다(로그).
template <>
struct Formatter<RenderTargetRef> {
    static constexpr bool IsValidSpec(StringView spec) noexcept {
        return spec.IsEmpty();
    }

    static Result<void> Format(StringBuilderBase& out, const RenderTargetRef& value,
                               StringView spec) noexcept {
        if (!IsValidSpec(spec)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return value.IsRuntime()
                   ? out.TryAppendFormat("runtime:{}:{}:{}", value.runtime.store,
                                         value.runtime.slot.index, value.runtime.slot.generation)
                   : Formatter<AssetId>::Format(out, value.asset, spec);
    }
};

} // namespace rocks
