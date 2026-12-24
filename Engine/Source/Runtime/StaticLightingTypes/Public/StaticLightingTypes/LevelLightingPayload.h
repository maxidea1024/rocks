#pragma once

namespace rocks {

// Level이 가진 구운 조명 결과의 바탕 타입이다(Docs/Design/Ignis 14.17.6절). World는 내용을 모르고
// 편입 옵션(LevelAdoptOptions::lightingPayload)으로 받아 World::GetLevelLightingPayload로
// 돌려주기만 한다. 조명 등록부가 PayloadType을 보고 아는 타입일 때만 내려 본다. 만든 뒤에는 바꾸지
// 않는다.
//
// 상속하는 타입은 공개 헤더에 ROCKS_DECLARE_NATIVE_TYPE_KEY를 두고 PayloadType에서 자기
// TypeKeyOf를 준다. 예: LightingPartPayload(StaticLighting).
class LevelLightingPayload {
public:
    LevelLightingPayload() noexcept = default;
    LevelLightingPayload(const LevelLightingPayload&) = delete;
    LevelLightingPayload& operator=(const LevelLightingPayload&) = delete;
    virtual ~LevelLightingPayload() = default;

    // 실제 타입의 TypeKeyOf다(Core/TypeKey.h).
    virtual const void* PayloadType() const noexcept = 0;
};

} // namespace rocks
