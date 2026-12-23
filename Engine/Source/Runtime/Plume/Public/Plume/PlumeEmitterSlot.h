#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Plume/PlumeEmitter.h>
#include <Plume/PlumeEmitterMode.h>

namespace rocks {

// 시스템 안 이미터 자리 하나다(Docs/Design/Plume/04-AssetModel.ko.md 4.3·4.11.3절, UE
// FNiagaraEmitterHandle). emitter는 시스템에 넣을 때 만든 복사본(시스템 패키지의 하위 객체)이다.
// 데이터셋 식별은 이름이 아니라 id다(PUD10). 이름은 시스템 안에서 고유하다.
ROCKS_STRUCT()
struct PlumeEmitterSlot {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Guid id;
    ROCKS_PROPERTY() Name name;
    ROCKS_PROPERTY() bool enabled = true;
    ROCKS_PROPERTY() PlumeEmitterMode mode = PlumeEmitterMode::Standard;
    ROCKS_PROPERTY() ObjectRef<PlumeEmitter> emitter;
    // emitter 안에서 쓰는 버전이다(PlumeEmitterVersion::version.id).
    ROCKS_PROPERTY() Guid emitterVersion;
#if ROCKS_WITH_EDITOR_DATA
    // 편집기 미리보기에서 이 이미터만 돌린다.
    ROCKS_PROPERTY(EditorOnly) bool isolated = false;
#endif
};

// slot이 쓰는 이미터 판 id다: emitterVersion이 빈 Guid면 이미터의 노출 버전(exposedVersion)이다
// (Docs/Design/Plume/04-AssetModel.ko.md 4.3절 — 컴파일 요청과 실행 변환이 같은 규칙을 쓴다).
//
// 사용 예:
//   const Guid wanted = PlumeSlotEmitterVersionId(slot, emitter);
//   // emitter.versions에서 version.id == wanted인 판을 찾는다
inline Guid PlumeSlotEmitterVersionId(const PlumeEmitterSlot& slot,
                                      const PlumeEmitter& emitter) noexcept {
    return slot.emitterVersion == Guid{} ? emitter.exposedVersion : slot.emitterVersion;
}

} // namespace rocks
