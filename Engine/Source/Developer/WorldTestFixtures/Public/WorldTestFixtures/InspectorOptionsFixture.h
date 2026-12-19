#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <World/Component.h>

namespace rocks::world_fixture {

// Inspector 후보 콤보 fixture다(Docs/Design/Localization 8.4절 LZ5e3 — EditorMetadata 2.5절
// Options): 멤버 함수 후보 String(extended면 Ultra가 더해진다), static 후보 Name, 후보 배열 원소,
// 읽기 전용 후보 String, 후보 없는 String.
ROCKS_CLASS()
class ROCKS_WORLDTESTFIXTURES_API InspectorOptionsProbeComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit InspectorOptionsProbeComponent(Allocator& allocator) noexcept
        : Component(allocator), quality(allocator), tags(allocator), shownOnly(allocator),
          plain(allocator), allocator_(&allocator) {
    }

    // quality·shownOnly 후보다: Low·High, extended면 Ultra도.
    ROCKS_FUNCTION(Pure) Array<String> QualityOptions() const noexcept;

    // channel·tags 후보다(static — 모듈 수명의 allocator): Music·Voice.
    ROCKS_FUNCTION(Pure) static Array<String> ChannelOptions() noexcept;

    ROCKS_PROPERTY(Edit, Category = "Options") bool extended = false;
    ROCKS_PROPERTY(Edit, Category = "Options", Options = "QualityOptions") String quality;
    ROCKS_PROPERTY(Edit, Category = "Options",
                   Options = "rocks::world_fixture::InspectorOptionsProbeComponent::ChannelOptions")
    Name channel;
    ROCKS_PROPERTY(Edit, Category = "Options",
                   Options = "rocks::world_fixture::InspectorOptionsProbeComponent::ChannelOptions")
    Array<String> tags;
    ROCKS_PROPERTY(DisplayOnly, Category = "Options", Options = "QualityOptions") String shownOnly;
    // 후보 함수가 없는 String이다(글자 칸 — ValueOptions Unsupported).
    ROCKS_PROPERTY(Edit, Category = "Options") String plain;

private:
    ROCKS_NATIVE() Allocator* allocator_ = nullptr;
};

} // namespace rocks::world_fixture
