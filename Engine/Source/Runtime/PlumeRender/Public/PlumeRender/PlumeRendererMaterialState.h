#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Object/AssetId.h>
#include <Plume/PlumeRendererParameterValue.h>
#include <Plume/PlumeUserObjectValue.h>

namespace rocks {

// 머티리얼 덮어쓰기 항목 하나의 경고 표지다(PlumeRendererMaterialState::flags — 렌더러·항목마다 한
// 번).
inline constexpr uint8 PlumeRendererMaterialWarnedParameter = 1u << 0;
inline constexpr uint8 PlumeRendererMaterialWarnedValue = 1u << 1;
inline constexpr uint8 PlumeRendererMaterialWarnedTexture = 1u << 2;
inline constexpr uint8 PlumeRendererMaterialWarnedTextureKind = 1u << 3;

// 장면 표현이 렌더러마다 가진 머티리얼 상태다(지금은 Sprite — 10.21절 PU7e가 Ribbon·Mesh에도 쓴다,
// Docs/Design/Plume/10-Renderers/ 10.18-Pu6cRenderData.ko.md 10.18.6절 "PU6c4 구현 모양").
// PlumeRendererState가 가진다.
// - slot: 행 자원 묶음 번호(렌더러 상태 번호 — 10.21.3절, 묶음 안 머티리얼은 칸 0).
// - userIndex·user: User 머티리얼 리더의 저장소 번호와 tick 직후 읽은 값.
// - values·valueUserIndices: 수 binding 값과 User 번호(실행 설정 values 리더 차례).
// - objects·objectUserIndices: 텍스처 binding 값과 User 번호(objects 리더 차례).
// - asset: 마지막 tick에 푼 머티리얼 에셋(null이면 null 머티리얼 — 엔진 기본).
// - textureAssets: 항목마다 푼 텍스처 에셋(텍스처 항목이 아니거나 값이 없으면 null). 덮어쓰기는 이
//   에셋으로 장면 묶음 slot이 지금 답하는 칸에서 찾는다(10.21.3절 — 칸 번호를 쓰지 않아 옛 묶음을
//   보여 주는 동안·보내기 실패 뒤에도 다른 텍스처를 싣지 않는다).
// - parameters·revision: 항목마다 desc 매개변수 번호(못 찾으면 −1)와 그것을 푼 머티리얼 렌더 정보
//   revision(0은 풀지 않음 — 바뀌면 다시 푼다).
// - flags: 항목마다 경고 표지(PlumeRendererMaterialWarned* — 텍스처 에셋 아님과 종류 다름은 따로).
// - userWarned·userMaterialWarned·rendererMaterialWarned: User 값 공간 어긋남·User 값이 머티리얼이
//   아님·렌더러 material이 머티리얼이 아님 경고를 했는가(셋은 따로 — 하나가 다른 것을 가리지
//   않는다).
//
// 수명: PlumeRendererState가 가진다. 스레드: 게임 lane 전용이다.
struct PlumeRendererMaterialState {
    explicit PlumeRendererMaterialState(Allocator& allocator) noexcept
        : values(allocator), valueUserIndices(allocator), objects(allocator),
          objectUserIndices(allocator), textureAssets(allocator), parameters(allocator),
          flags(allocator) {
    }

    uint32 slot = 0;
    int32 userIndex = -1;
    PlumeUserObjectValue user;
    Array<PlumeRendererParameterValue> values;
    Array<int32> valueUserIndices;
    Array<PlumeUserObjectValue> objects;
    Array<int32> objectUserIndices;
    AssetId asset;
    Array<AssetId> textureAssets;
    Array<int32> parameters;
    uint64 revision = 0;
    Array<uint8> flags;
    bool userWarned = false;
    bool userMaterialWarned = false;
    bool rendererMaterialWarned = false;
};

} // namespace rocks
