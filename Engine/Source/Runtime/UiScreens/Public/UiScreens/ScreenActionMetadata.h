#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::input {
struct InputActionSettings;
}

namespace rocks::ui {

// 입력 액션 하나의 UI 표시 자료다(UE UCommonInputMetadata — Docs/Design/UiToolkit 51.7절 UG3b 2항).
// 액션 설정의 PlayerMappingSettings::metadata(InstancedStruct)에 이 struct를 넣는다. UE는 기본값과
// 액션별 map을 담은 자료 에셋이고 Rocks는 액션마다 인라인 struct 하나다.
//
// 사용 예(입력 액션 에셋을 만드는 도구·시험):
//   auto made = mapping.metadata.Emplace<ScreenActionMetadata>(types, allocator);
//   if (ScreenActionMetadata* meta = mapping.metadata.Get<ScreenActionMetadata>()) {
//       meta->navBarPriority = 10;
//       meta->isGenericInputAction = false;
//   }
ROCKS_STRUCT(DisplayName = "Screen Action Metadata")
struct ScreenActionMetadata {
    ROCKS_GENERATED_BODY()

    // 동작 표시줄 정렬 순서다(작을수록 앞 — UE NavBarPriority). 뒤로 동작은 이 값과 상관없이
    // 끝이다.
    ROCKS_PROPERTY(Edit, Category = "Action Bar") int32 navBarPriority = 0;
    // 참이면 화면 바인딩 콜백으로 처리하고, 거짓이면 게임 입력 액션으로 주입한다(UE
    // bIsGenericInputAction — 예: 메뉴에서 "인벤토리 닫기"를 게임 액션으로 보낸다).
    ROCKS_PROPERTY(Edit, Category = "Action Bar") bool isGenericInputAction = true;
};

// 액션 설정의 metadata다. mappingSettings가 없거나 metadata가 비었거나 다른 struct면 기본값이다
// (metadata는 다른 체계도 쓰는 일반 칸이라 진단하지 않는다).
ROCKS_UISCREENS_API ScreenActionMetadata
ScreenActionMetadataOf(const input::InputActionSettings& settings) noexcept;

} // namespace rocks::ui
