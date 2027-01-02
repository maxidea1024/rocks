#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/PlumeChannelAccess.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Plume/PlumeParticleId.h>

namespace rocks {

// Sparks가 효과 채널의 game 원소를 읽는 객체다(Docs/Design/Plume/12-GameplayIntegration/
// 12.14-Pu11b1ChannelCore.ko.md 12.14.9절 — UE UNiagaraDataChannelReader).
// PlumeChannelSystem.Read와 구독 알림(사본)이 만든다. 실패한 Read도 이 객체를 주고, 그때는 Num
// 0·Get 없음이다.
//
// 인자: name은 채널 변수 이름(대소문자 무시), index는 [0, Num()). 없는 이름·다른 타입은 이름마다 한
// 번 Warning이고 없음이다.
//
// 사용 예(Sparks):
//   let reader = World.System<PlumeChannelSystem>().Read(impacts, context, false);
//   for (i in 0..reader.Num()) { let where = reader.GetPosition("Position", i) ?? continue; }
//
// 수명: 만든 뒤 두 번째 스크립트 재개 단계에서 놓인다(12.14.9절). 스레드: World 게임 스레드
// 전용이다.
ROCKS_CLASS(ScriptType)
class ROCKS_ENGINEPLUME_API PlumeChannelScriptReader final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeChannelScriptReader(Allocator& allocator) noexcept;
    ~PlumeChannelScriptReader() noexcept;

    // 읽을 C++ reader를 맡긴다(PlumeChannelSystem이 만든 직후 부른다).
    void Adopt(PlumeChannelReader reader) noexcept;

    ROCKS_FUNCTION(ScriptCallable, Pure) int32 Num() const noexcept;
    ROCKS_FUNCTION(ScriptCallable) Optional<double> GetFloat(StringView name, int32 index) noexcept;
    ROCKS_FUNCTION(ScriptCallable) Optional<Vec2d> GetVec2(StringView name, int32 index) noexcept;
    ROCKS_FUNCTION(ScriptCallable) Optional<Vec3d> GetVec3(StringView name, int32 index) noexcept;
    ROCKS_FUNCTION(ScriptCallable) Optional<Vec4d> GetVec4(StringView name, int32 index) noexcept;
    ROCKS_FUNCTION(ScriptCallable) Optional<Quatd> GetQuat(StringView name, int32 index) noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    Optional<LinearColor> GetColor(StringView name, int32 index) noexcept;
    ROCKS_FUNCTION(ScriptCallable) Optional<int32> GetInt(StringView name, int32 index) noexcept;
    ROCKS_FUNCTION(ScriptCallable) Optional<bool> GetBool(StringView name, int32 index) noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    Optional<Vec3d> GetPosition(StringView name, int32 index) noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    Optional<PlumeParticleId> GetId(StringView name, int32 index) noexcept;

private:
    ROCKS_NATIVE() PlumeChannelReader reader_;
};

} // namespace rocks
