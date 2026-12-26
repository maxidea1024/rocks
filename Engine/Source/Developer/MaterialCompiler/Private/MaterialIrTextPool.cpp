#include <Core/Move.h>
#include <MaterialCompiler/MaterialIrTextPool.h>

// 번역 결과가 갖는 글 저장소다(Docs/Design/Terrain 14.6.1절).
namespace rocks::material {

Result<StringView> IrTextPool::Store(StringView text) noexcept {
    if (text.IsEmpty()) {
        return Result<StringView>::Success(StringView());
    }

    for (const Array<char>& stored : texts_) {
        const StringView view(stored.Data(), stored.Size());
        if (view == text) {
            return Result<StringView>::Success(view);
        }
    }

    Array<char> copy(texts_.GetAllocator());
    if (auto appended = copy.TryAppend(Span<const char>(text.Data(), text.ByteCount()));
        !appended) {
        return Result<StringView>::Failure(appended.Error());
    }

    if (auto pushed = texts_.TryPushBack(Move(copy)); !pushed) {
        return Result<StringView>::Failure(pushed.Error());
    }

    const Array<char>& stored = texts_[texts_.Size() - 1];
    return Result<StringView>::Success(StringView(stored.Data(), stored.Size()));
}

} // namespace rocks::material
