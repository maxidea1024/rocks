#include "AssetBrowserDragOperation.h"

#include "../AssetBrowserLog.h"

#include <Core/Diagnostics/Log.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Popups/DragDecorator.h>

namespace rocks::editor {

namespace {

// 판정의 장식 아이콘이다(받음 확인·거부 금지, 판정 없음은 아이콘 없음).
Optional<ui::VectorImageKey> VerdictIcon(ui::DragOverReply verdict) noexcept {
    switch (verdict) {
    case ui::DragOverReply::Accept:
        return ui::icons::MenuCheck;
    case ui::DragOverReply::Reject:
        return ui::icons::CloseSmall;
    case ui::DragOverReply::Unhandled:
        break;
    }

    return {};
}

} // namespace

AssetBrowserDragOperation::AssetBrowserDragOperation(Allocator& allocator,
                                                     SharedPtr<ui::TextShaper> shaper) noexcept
    : allocator_(allocator), shaper_(Move(shaper)), paths_(allocator), views_(allocator) {
}

AssetBrowserDragOperation::~AssetBrowserDragOperation() noexcept = default;

Result<void> AssetBrowserDragOperation::Initialize(Span<const StringView> paths,
                                                   Text label) noexcept {
    if (!paths_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (paths.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 보기는 문자열을 가리키므로 두 배열을 먼저 다 잡는다(다시 잡으면 보기가 어긋난다).
    if (!paths_.TryReserve(paths.Size()) || !views_.TryReserve(paths.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const StringView path : paths) {
        String copy(allocator_);
        if (auto copied = copy.TryAssign(path); !copied) {
            paths_.Clear();
            return copied;
        }

        (void)paths_.TryPushBack(Move(copy));
    }

    for (const String& path : paths_) {
        (void)views_.TryPushBack(path.View());
    }

    label_ = Move(label);
    return Result<void>::Success();
}

Span<const StringView> AssetBrowserDragOperation::Paths() const noexcept {
    return Span<const StringView>(views_.Data(), views_.Size());
}

void AssetBrowserDragOperation::SetVerdict(ui::DragOverReply verdict) noexcept {
    if (verdict_ == verdict) {
        return;
    }

    verdict_ = verdict;
    if (auto decorator = decorator_.Lock()) {
        if (auto set = decorator->SetIcon(VerdictIcon(verdict)); !set) {
            Log::Warning(LogAssetBrowser,
                         "The Asset Browser drag decorator icon could not be changed ({Error})",
                         ErrorCodeName(set.Error()));
        }
    }
}

Result<SharedPtr<ui::Element>>
AssetBrowserDragOperation::MakeDecorator(Allocator& allocator) noexcept {
    auto decorator = SharedPtr<ui::DragDecorator>::TryMake(allocator, allocator, shaper_);
    if (!decorator) {
        return Result<SharedPtr<ui::Element>>::Failure(decorator.Error());
    }

    if (auto ready = decorator.Value()->Initialize({.text = label_.Clone(),
                                                    .icon = VerdictIcon(verdict_),
                                                    .fontSize = ui::NormalFontSize});
        !ready) {
        return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    decorator_ = decorator.Value();
    return Result<SharedPtr<ui::Element>>::Success(decorator.Value());
}

} // namespace rocks::editor
