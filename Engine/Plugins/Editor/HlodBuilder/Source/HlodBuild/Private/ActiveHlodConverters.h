#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <HlodBuildInterface/HlodSource.h>
#include <HlodBuildInterface/HlodSourceContext.h>
#include <HlodBuildInterface/HlodSourceConverter.h>

namespace rocks {

// 모으는 동안 쓰는 변환이다. 처음 쓸 때 Begin을 부르고 끝나면 모두 End를 부른다.
class ActiveHlodConverters final {
public:
    ActiveHlodConverters(Allocator& allocator, const HlodSourceContext& context) noexcept
        : context_(context), active_(allocator) {
    }

    ~ActiveHlodConverters() noexcept {
        for (HlodSourceConverter* converter : active_) {
            converter->End();
        }
    }

    ActiveHlodConverters(const ActiveHlodConverters&) = delete;
    ActiveHlodConverters& operator=(const ActiveHlodConverters&) = delete;

    // converter를 쓸 준비를 하고 source.builder를 채운다. 그 뒤에 converter.Convert를 부른다.
    Result<void> Use(HlodSourceConverter& converter, HlodSource& source) noexcept {
        if (auto begun = Begin(converter); !begun) {
            return begun;
        }

        return source.builder.TryAssign(converter.Builder());
    }

private:
    Result<void> Begin(HlodSourceConverter& converter) noexcept {
        for (const HlodSourceConverter* active : active_) {
            if (active == &converter) {
                return Result<void>::Success();
            }
        }

        // Begin이 성공한 뒤 자리가 없어 End를 놓치지 않게 먼저 잡는다.
        if (auto reserved = active_.TryReserve(active_.Size() + 1); !reserved) {
            return reserved;
        }

        if (auto begun = converter.Begin(context_); !begun) {
            return begun;
        }

        return active_.TryPushBack(&converter);
    }

    const HlodSourceContext& context_;
    Array<HlodSourceConverter*> active_;
};

} // namespace rocks
