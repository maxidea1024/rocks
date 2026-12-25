#include "MaterialNodeFavorites.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EditorMaterial/MaterialFavoriteSettings.generated.h>

namespace rocks::editor {

namespace {

constexpr StringView MaterialFavoriteNodesTarget = "Editor.MaterialFavorites.nodes";
// 설정 값 표기에서 목록의 원소를 가른다. 종류 이름에는 없는 글자다.
constexpr StringView MaterialFavoriteSeparator = ",";
// 값 글의 처음 칸이다(이름 열 개쯤 — 넘으면 allocator로 자란다).
constexpr usize MaterialFavoriteTextBytes = 256;

Result<void> PushFavorite(StringView type, Array<String>& out) noexcept {
    String copy(out.GetAllocator());
    if (auto copied = copy.TryAssign(type); !copied) {
        return copied;
    }

    return out.TryPushBack(Move(copy));
}

} // namespace

Span<const String> MaterialNodeFavorites::Types() const noexcept {
    return attached_ != nullptr ? attached_->nodes.View() : own_.View();
}

bool MaterialNodeFavorites::Contains(StringView type) const noexcept {
    for (const String& favorite : Types()) {
        if (favorite.View() == type) {
            return true;
        }
    }

    return false;
}

Result<void> MaterialNodeFavorites::MakeNext(StringView type, bool isFavorite,
                                             Array<String>& next) const noexcept {
    for (const String& favorite : Types()) {
        if (favorite.View() == type) {
            continue;
        }

        if (auto pushed = PushFavorite(favorite.View(), next); !pushed) {
            return pushed;
        }
    }

    return isFavorite ? PushFavorite(type, next) : Result<void>::Success();
}

Result<void> MaterialNodeFavorites::Set(StringView type, bool isFavorite) noexcept {
    if (Contains(type) == isFavorite) {
        return Result<void>::Success();
    }

    Array<String> next(allocator_);
    StringBuilder<MaterialFavoriteTextBytes> text(allocator_);
    Result<void> made = MakeNext(type, isFavorite, next);
    for (usize index = 0; index < next.Size(); ++index) {
        if (made && index > 0) {
            made = text.TryAppend(MaterialFavoriteSeparator);
        }

        if (made) {
            made = text.TryAppend(next[index].View());
        }
    }

    if (!made) {
        Log::Error(LogEditorMaterial, "The favorite nodes could not be changed ({Error})",
                   ErrorCodeName(made.Error()));
        return made;
    }

    Result<void> written = Result<void>::Success();
    if (!writer_.IsAttached()) {
        own_ = Move(next);
    } else {
        written = writer_.Write(MaterialFavoriteNodesTarget, text.View());
    }

    // 파일에 쓰지 못해도 이번 실행의 목록은 바뀌었을 수 있다. 그러면 열린 화면도 따라간다.
    if (Contains(type) == isFavorite) {
        ++revision_;
    }

    return written;
}

Result<void> MaterialNodeFavorites::Attach(config::ConfigContext& config,
                                           platform::FileSystem& files) noexcept {
    auto value = writer_.Attach(config, files, GeneratedType<MaterialFavoriteSettings>::Id());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    if (attached_ == nullptr) {
        attached_ = static_cast<const MaterialFavoriteSettings*>(value.Value());
        ++revision_;
    }

    return Result<void>::Success();
}

void MaterialNodeFavorites::Detach() noexcept {
    if (attached_ != nullptr) {
        own_.Clear();
        for (const String& favorite : attached_->nodes) {
            if (auto kept = PushFavorite(favorite.View(), own_); !kept) {
                own_.Clear();
                Log::Warning(LogEditorMaterial,
                             "The favorite nodes could not be kept after the settings were "
                             "released ({Error})",
                             ErrorCodeName(kept.Error()));
                break;
            }
        }
    }

    writer_.Detach();
    attached_ = nullptr;
}

} // namespace rocks::editor
