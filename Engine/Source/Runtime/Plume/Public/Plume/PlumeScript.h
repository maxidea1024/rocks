#pragma once

#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefArray.h>
#include <Plume/PlumeScriptRole.h>
#include <Plume/PlumeScriptVersion.h>
#include <Plume/PlumeStoredParameter.h>

namespace rocks {

// Plume 스크립트 자산이다(Docs/Design/Plume/04-AssetModel.ko.md 4.5·4.11.3절, UE UNiagaraScript).
// 모듈·함수·동적 입력 라이브러리 자산이고, 이미터·시스템 안 단계 스크립트도 같은 클래스의 하위
// 객체다. 버전 데이터는 versions의 하위 객체(편집 전용)이고 사용처는 버전 id로 고정한다.
//
// 사용 예(노출 버전 찾기):
//   for (usize index = 0; index < script.versions.Size(); ++index) {
//       // versions[index]를 Resolve해 version.id == script.exposedVersion인 것을 쓴다
//   }
//
// 스레드: 자산 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_PLUME_API PlumeScript final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeScript(Allocator& allocator) noexcept
#if ROCKS_WITH_EDITOR_DATA
        : versions(allocator), liveConstants(allocator)
#endif
    {
        (void)allocator;
    }

    ROCKS_PROPERTY() PlumeScriptRole role = PlumeScriptRole::Module;

#if ROCKS_WITH_EDITOR_DATA
    // 버전 데이터는 편집 전용이다(UE VersionData·ExposedVersion·bVersioningEnabled).
    ROCKS_PROPERTY(EditorOnly) ObjectRefArray<PlumeScriptVersion> versions;
    ROCKS_PROPERTY(EditorOnly) Guid exposedVersion;
    // 거짓이면 버전 하나만 쓰고 버전 패널을 숨긴다(UE bVersioningEnabled 기본 거짓).
    ROCKS_PROPERTY(EditorOnly) bool versioningEnabled = false;
    // 단계 스크립트의 즉시 상수·static 값이다(UE RapidIterationParameters — 스택이 정한 모듈 입력
    // 값, 이름은 "Constants.<이미터>.<모듈>.<입력>" 꼴). 시스템 컴파일 요청이 모은다(06.12.11
    // PU4e2).
    ROCKS_PROPERTY(EditorOnly) Array<PlumeStoredParameter> liveConstants;
#endif
};

} // namespace rocks
