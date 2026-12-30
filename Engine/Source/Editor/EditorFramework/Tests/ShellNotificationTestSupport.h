#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiFramework/Notifications/NotificationList.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 셸 알림의 글을 보는 시험의 공용 부품이다(ShellAssetSaveReportTests.cpp·
// ShellAssetReimportTests.cpp): 글꼴 없는 셰이퍼와 목록의 알림 글 읽기.
namespace rocks::shell_notification_test {

inline constexpr float NotificationGlyphAdvance = 8.0f;

// 글자마다 같은 폭으로 셰이핑한다(글 내용만 본다).
class NotificationTestShaper final : public ui::TextShaper {
public:
    explicit NotificationTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> Shape(ui::TextLabel& label, const Text& text, float size) noexcept override {
        return ShapePlain(label, text.SourcePattern(), size);
    }

    Result<void> ShapeStyled(ui::TextLabel& label, StringView resolved,
                             const ui::FontStyle& style) noexcept override {
        return ShapePlain(label, resolved, style.size);
    }

private:
    Result<void> ShapePlain(ui::TextLabel& label, StringView source, float size) noexcept {
        auto count = source.TryCountCodePoints();
        if (!count) {
            return Result<void>::Failure(count.Error());
        }

        Array<text::TextCluster> clusters(allocator_);
        for (usize index = 1; index <= count.Value(); ++index) {
            auto offset = source.TryByteOffsetOfCodePoint(index);
            if (!offset) {
                return Result<void>::Failure(offset.Error());
            }

            auto added = clusters.TryPushBack(
                {.byteEnd = offset.Value(), .advance = NotificationGlyphAdvance});
            if (!added) {
                return added;
            }
        }

        return label.SetShapedText(source, clusters.View(), {}, size, false);
    }

    Allocator& allocator_;
};

// index번째 알림의 글이다(없으면 빈 view).
inline StringView NoticeText(ui::NotificationList& list, usize index) noexcept {
    ui::NotificationItem* item = list.Item(index);
    return item != nullptr && item->TextElement() != nullptr ? item->TextElement()->GetText()
                                                             : StringView();
}

// index번째 알림의 아랫글이다(없으면 빈 view).
inline StringView NoticeSubText(ui::NotificationList& list, usize index) noexcept {
    ui::NotificationItem* item = list.Item(index);
    return item != nullptr && item->SubTextLabel() != nullptr ? item->SubTextLabel()->GetText()
                                                              : StringView();
}

} // namespace rocks::shell_notification_test
