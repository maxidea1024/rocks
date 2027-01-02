#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <RenderGraph/GraphTypes.h>

namespace rocks::render {

// 접근 목록(GraphPassAccesses) 하나에 이미 선언한 텍스처의 집합이다. pass 하나가 머티리얼 수백 개의
// 텍스처를 선언하므로, 선언한 것을 훑으면 그리기 수 × 선언 수가 된다. 텍스처의 번호마다 bit 하나를
// 둔다(Docs/Design/Renderer 59.4절). 접근 목록마다 하나씩 만들고 한 그래프의 텍스처만 담는다.
//
// 사용 예:
//   DeclaredTextures declared(allocator);
//   auto isNew = declared.Add(texture);
//   if (!isNew) { return Result<void>::Failure(isNew.Error()); }
//   if (isNew.Value()) { accesses.Texture(texture, access); }
class DeclaredTextures final {
public:
    explicit DeclaredTextures(Allocator& allocator) noexcept : words_(allocator) {
    }

    // texture를 넣고, 처음 보는 것이면 참이다. 빈 텍스처는 담지 않고 늘 참이라, 선언을 받는
    // 그래프가 오류로 알린다. 메모리가 모자라면 OutOfMemory이고 담지 않는다.
    Result<bool> Add(GraphTexture texture) noexcept {
        if (texture.IsNull()) {
            return Result<bool>::Success(true);
        }

        const usize word = texture.index / BitsPerWord;
        if (word >= words_.Size() && !Grow(word + 1)) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }

        const uint64 bit = uint64{1} << (texture.index % BitsPerWord);
        const bool isNew = (words_[word] & bit) == 0;
        words_[word] |= bit;
        return Result<bool>::Success(isNew);
    }

private:
    static constexpr uint32 BitsPerWord = 64;

    bool Grow(usize needed) noexcept {
        const usize before = words_.Size();
        const usize size = needed > before * 2 ? needed : before * 2;
        if (!words_.TryResize(size)) {
            return false;
        }

        for (usize index = before; index < size; ++index) {
            words_[index] = 0;
        }

        return true;
    }

    Array<uint64> words_;
};

} // namespace rocks::render
