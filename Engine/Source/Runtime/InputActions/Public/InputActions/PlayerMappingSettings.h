#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <Meta/Annotations.h>
#include <Object/InstancedStruct.h>

namespace rocks::input {

// 리바인딩 표시 정보다(UE UPlayerMappableKeySettings — Docs/Design/InputActions 2.5절). 액션 또는
// 바인딩이 갖는다.
//
// 사용 예:
//   PlayerMappingSettings jump(allocator);
//   (void)jump.name.TryAssign("Jump");
ROCKS_STRUCT()
struct PlayerMappingSettings {
    ROCKS_GENERATED_BODY()

    explicit PlayerMappingSettings(Allocator& allocator) noexcept
        : name(allocator), supportedProfiles(allocator) {
    }

    // 사용자 설정의 저장 키다. 프로젝트 안에서 유일하다.
    ROCKS_PROPERTY(Edit, Category = "Settings",
                   Help = "Unique name of the mapping used to save rebinds.")
    String name;
    ROCKS_PROPERTY(Edit, Category = "Settings") Text displayName;
    ROCKS_PROPERTY(Edit, Category = "Settings") Text displayCategory;
    // 이 매핑을 쓰는 키 프로필 id다. 비면 모든 프로필이다.
    ROCKS_PROPERTY(Edit, Category = "Settings", DisplayName = "Supported Key Profile Ids",
                   Help = "Key profiles that use this mapping. Empty means every profile.")
    Array<String> supportedProfiles;
    // 매핑에 딸린 표시·연결 정보다(UE Metadata — 2.5절 IA11). 아무 리플렉션 struct나 담을 수
    // 있고(InstancedStruct 담기 조건 — 강한 참조 없음) 비어 있을 수 있다. 평가는 읽지 않고, 같은 id
    // 액션의 설정 충돌 진단도 보지 않는다. 예: UiScreens가 동작 표시줄 순서·generic 여부 struct를
    // 넣고, 비었거나 모르는 struct면 자기 기본값을 쓴다. UI는 액션 수준 매핑의 metadata만 읽는다
    // (PlayerActionInput::ActionSettings — 바인딩 수준 Override의 metadata는 평가기 표에 없다).
    ROCKS_PROPERTY(Edit, Category = "Settings", DisplayName = "Metadata",
                   Help = "Extra data for this mapping, such as action bar settings for the UI.")
    InstancedStruct<> metadata;
};

} // namespace rocks::input
