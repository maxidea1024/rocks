#pragma once

#include "SettingsCatalogSection.h"

#include <Config/ConfigContext.h>
#include <Core/Containers/Array.h>
#include <Object/TypeRegistry.h>
#include <SettingsEditor/SettingsSections.h>

namespace rocks::editor {

// 설정 화면 절 목록이다(Docs/Design/RocksStrata 31장 STD128·31.4 세부 1 — UE 설정 컨테이너·범주·절
// 트리). config 문맥의 설정 struct 목록에 덮어쓰기 표를 합쳐 컨테이너 → 범주 → 표시 이름 순(범주는
// 열쇠의 byte 순, 표시 이름은 보이는 글자의 화면 언어 순, 같으면 섹션 이름)으로 늘어놓는다. 화면
// 언어를 바꾸면 다음에 만들 때 새 순서다(UE도 그렇다). 컨테이너는 branch `Editor`면 Editor
// Preferences, 그 밖은 Project Settings다. 범주 기본은 Editor → General, Game → Game, 기본 branch →
// Engine, 플러그인 branch → branch 이름이다. 표시 이름은 덮어쓰기 → 타입 DisplayName → 섹션 이름
// 낱말 나누기 순이다. 설명은 덮어쓰기 → 타입 Help다. 형식 등록부에 없는 struct는 available이
// 거짓이고 Warning을 남긴다(STD138). 노출(Edit·DisplayOnly) 필드가 없는 struct는 절을 만들지
// 않는다(세부 1 개정 20 — 사용자 상태만 담는 설정). 소유 스레드 전용이다.
//
// 사용 예:
//   SettingsCatalog catalog(allocator);
//   if (auto built = catalog.Build(config, types, sections); built) {
//       for (const SettingsCatalogSection& section : catalog.Sections()) { ... }
//   }
class SettingsCatalog {
public:
    // 범주 기본 이름이다.
    static constexpr StringView EngineCategory = "Engine";
    static constexpr StringView GameCategory = "Game";
    static constexpr StringView GeneralCategory = "General";

    explicit SettingsCatalog(Allocator& allocator) noexcept;

    // 목록을 다시 만든다(옛 목록을 버린다). 오류: GetSettingsTypes의 오류, 할당 실패(그때 목록은
    // 비어 있다).
    Result<void> Build(const config::ConfigContext& config, TypeRegistry& types,
                       const SettingsSections& overrides) noexcept;

    Span<const SettingsCatalogSection> Sections() const noexcept {
        return sections_.View();
    }

    // type의 절이다(없으면 null). 다음 Build까지 유효하다.
    const SettingsCatalogSection* Find(TypeId type) const noexcept;

    // branch의 설정이 서는 화면이다.
    static SettingsContainer ContainerOf(StringView branch) noexcept;
    // 목록을 만들지 않고 type이 서는 화면을 찾는다. 오류: 등록되지 않은 설정 NotFound,
    // GetSettingsTypes의 오류.
    static Result<SettingsContainer>
    FindContainer(Allocator& allocator, const config::ConfigContext& config, TypeId type) noexcept;

    // branch의 기본 범주다.
    static StringView DefaultCategory(StringView branch) noexcept;

private:
    Result<void> AddSection(const config::SettingsTypeInfo& info, TypeRegistry& types,
                            const SettingsSections& overrides) noexcept;

    Allocator& allocator_;
    Array<SettingsCatalogSection> sections_;
};

} // namespace rocks::editor
