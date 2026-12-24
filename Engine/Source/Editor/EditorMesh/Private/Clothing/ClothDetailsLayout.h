#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Meta/TypeSchema.h>

namespace rocks::editor {

class ClothingState;

// Clothing 탭의 천 Details 배치다(Docs/Design/MeshEditor 12.2절 MXD29, 12.5절 5): 메시의 필드를
// 모두 숨기고 고른 천의 Physics Asset·설정(config)·공유 설정(sharedConfig)을 필드 경로 행으로
// 넣는다. 행과 범주는 리플렉션에서 뽑으므로 설정 칸이 늘어도 고치지 않는다. 고른 천이 없으면 행이
// 없다. 소유 스레드 전용이다.
//
// 사용 예:
//   InspectorInstanceLayout instance;
//   instance.type = ObjectTypeIdOf<SkeletalMesh>();
//   instance.customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateRaw(
//       &layout, &ClothDetailsLayout::Customize);
class ClothDetailsLayout final {
public:
    ClothDetailsLayout(Allocator& allocator, SharedPtr<ClothingState> state) noexcept;

    ClothDetailsLayout(const ClothDetailsLayout&) = delete;
    ClothDetailsLayout& operator=(const ClothDetailsLayout&) = delete;

    // 오류: 배치 기록·할당의 오류.
    Result<void> Customize(InspectorLayoutBuilder& layout) noexcept;
    // 고른 천이 마지막으로 지은 것과 다르면 다시 짓게 한다.
    void Sync() noexcept;

private:
    // struct 멤버 member("config")의 노출된 필드마다 행 하나다. schema는 그 struct의 것이다.
    Result<void> AddMembers(InspectorLayoutBuilder& layout, StringView member,
                            const TypeSchema& schema) noexcept;
    // 고른 천의 경로 path("config.massMode") 행을 category에 넣는다.
    Result<void> AddRow(InspectorLayoutBuilder& layout, StringView category,
                        StringView path) noexcept;
    // 처음 보는 범주를 차례에 더한다.
    Result<void> UseCategory(InspectorLayoutBuilder& layout, StringView category) noexcept;

    Allocator& allocator_;
    SharedPtr<ClothingState> state_;
    InspectorRefreshRequest refresh_;
    // 이번 짓기에 나온 범주다(스키마의 문자열을 빌린다).
    Array<StringView> categories_;
    uint32 shownCloth_;
};

} // namespace rocks::editor
