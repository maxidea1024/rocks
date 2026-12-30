#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <SettingsEditor/SettingsSectionDesc.h>

namespace rocks::editor {

// 설정 화면 절 덮어쓰기 등록부다(Docs/Design/RocksStrata 31장 STD128). 타입마다 덮어쓰기 하나를
// owner 이름과 함께 둔다. 카탈로그는 만들 때 이 표를 읽는다(열린 화면은 다음 카탈로그부터 새
// 등록을 본다). 소유 스레드(편집기 UI 스레드) 전용이다.
//
// 사용 예:
//   SettingsSections sections(allocator);
//   (void)sections.Register({.type = id, .category = "Engine"}, "PhysicsEditor");
//   if (const SettingsSections::Entry* found = sections.Find(id)) { ... }
//   sections.UnregisterOwner("PhysicsEditor");
class ROCKS_SETTINGSEDITOR_API SettingsSections {
public:
    // 등록한 덮어쓰기 하나다(글자는 등록부가 복사해 갖고 Text는 Clone해 쥔다).
    struct Entry {
        TypeId type{};
        String owner;
        String category;
        Text displayName{};
        Text description{};
    };

    explicit SettingsSections(Allocator& allocator) noexcept;

    SettingsSections(const SettingsSections&) = delete;
    SettingsSections& operator=(const SettingsSections&) = delete;

    // desc를 owner 이름으로 등록한다. 오류: 빈 타입·빈 owner InvalidArgument, 같은 타입이 이미
    // 있으면 AlreadyExists, 할당 실패(등록하지 않는다).
    Result<void> Register(const SettingsSectionDesc& desc, StringView owner) noexcept;

    // owner의 등록을 모두 지운다(지운 수를 돌려준다).
    usize UnregisterOwner(StringView owner) noexcept;

    // type의 덮어쓰기다(없으면 null). 다음 등록·지우기까지 유효하다.
    const Entry* Find(TypeId type) const noexcept;

    usize Count() const noexcept {
        return entries_.Size();
    }

private:
    Allocator& allocator_;
    Array<Entry> entries_;
};

} // namespace rocks::editor
