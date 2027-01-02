#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <PlantGraph/Surface/PlantBarkChannel.h>
#include <Texture/Texture.h>

namespace rocks::plant {

// 띠에 넣을 그림 하나다(Docs/Design/Foliage 20.5절).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantBarkTexture {
    ROCKS_GENERATED_BODY()

    explicit PlantBarkTexture(Allocator& allocator) noexcept
        : customName(allocator), texture(allocator) {
    }

    // 같은 그림 한 장에 드는지다.
    bool IsSameChannel(const PlantBarkTexture& other) const noexcept {
        return channel == other.channel && (channel != PlantBarkChannel::Custom ||
                                            customName.View() == other.customName.View());
    }

    // other의 값을 모두 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantBarkTexture& other) noexcept;

    // 리플렉션 검증 hook이다. 오류: 잘못된 참조 InvalidArgument.
    static Result<void> Validate(const PlantBarkTexture& settings) noexcept {
        return settings.texture.Validate();
    }

    ROCKS_PROPERTY(Edit, Category = "Bark", Help = "What the texture is for.")
    PlantBarkChannel channel = PlantBarkChannel::BaseColor;
    ROCKS_PROPERTY(Edit, Category = "Bark", DisplayName = "Name",
                   EnableIf = "channel == PlantBarkChannel::Custom",
                   Help = "Name of the channel. A texture parameter of the material with the same "
                          "name gets the baked texture.")
    String customName;
    ROCKS_PROPERTY(Edit, Category = "Bark", Help = "Texture to put in the strip.")
    SoftObjectRef<Texture2D> texture;
};

} // namespace rocks::plant
