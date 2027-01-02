#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/PlumeChannelAccess.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Plume/PlumeParticleId.h>

namespace rocks {

// Sparks가 효과 채널에 원소를 쓰는 객체다(Docs/Design/Plume/12-GameplayIntegration/
// 12.14-Pu11b1ChannelCore.ko.md 12.14.9절 — UE UNiagaraDataChannelWriter).
// PlumeChannelSystem.Write가 만든다. 실패한 Write도 이 객체를 주고, 그때는 Num 0·Set 거짓이다.
//
// 인자: name은 채널 변수 이름(대소문자 무시), index는 [0, Num()). Set은 되면 참이다. 없는 이름·다른
// 타입은 이름마다 한 번 Warning이고 거짓이다. 다음 소비 뒤(쓴 단계가 끝난 뒤)에는 낡아 거짓이다.
//
// 사용 예(Sparks):
//   let writer = World.System<PlumeChannelSystem>().Write(impacts, context, 1, true, true, true);
//   _ = writer.SetPosition("Position", 0, hitLocation);
//
// 수명: 만든 뒤 두 번째 스크립트 재개 단계에서 놓인다(12.14.9절). 스레드: World 게임 스레드
// 전용이다.
ROCKS_CLASS(ScriptType)
class ROCKS_ENGINEPLUME_API PlumeChannelScriptWriter final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeChannelScriptWriter(Allocator& allocator) noexcept;
    ~PlumeChannelScriptWriter() noexcept;

    // 쓸 C++ writer를 맡긴다(PlumeChannelSystem이 만든 직후 부른다).
    void Adopt(PlumeChannelWriter writer) noexcept;

    ROCKS_FUNCTION(ScriptCallable, Pure) int32 Num() const noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    bool SetFloat(StringView name, int32 index, double value) noexcept;
    ROCKS_FUNCTION(ScriptCallable) bool SetVec2(StringView name, int32 index, Vec2d value) noexcept;
    ROCKS_FUNCTION(ScriptCallable) bool SetVec3(StringView name, int32 index, Vec3d value) noexcept;
    ROCKS_FUNCTION(ScriptCallable) bool SetVec4(StringView name, int32 index, Vec4d value) noexcept;
    ROCKS_FUNCTION(ScriptCallable) bool SetQuat(StringView name, int32 index, Quatd value) noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    bool SetColor(StringView name, int32 index, LinearColor value) noexcept;
    ROCKS_FUNCTION(ScriptCallable) bool SetInt(StringView name, int32 index, int32 value) noexcept;
    ROCKS_FUNCTION(ScriptCallable) bool SetBool(StringView name, int32 index, bool value) noexcept;
    // World cm 원값이다(double — 먼 좌표도 그대로).
    ROCKS_FUNCTION(ScriptCallable)
    bool SetPosition(StringView name, int32 index, Vec3d value) noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    bool SetId(StringView name, int32 index, PlumeParticleId value) noexcept;

private:
    ROCKS_NATIVE() PlumeChannelWriter writer_;
};

} // namespace rocks
