#pragma once

#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Localization/Text.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefArray.h>
#include <Plume/PlumeEmitterVersion.h>
#include <Plume/PlumeLibraryVisibility.h>

namespace rocks {

// Plume 이미터 자산이다(Docs/Design/Plume/04-AssetModel.ko.md 4.4·4.11.3절, UE UNiagaraEmitter).
// 시스템에 넣으면 복사본이 시스템 패키지의 하위 객체가 되고 원본은 상속 부모가 된다. 버전 데이터는
// versions의 하위 객체다.
//
// 스레드: 자산 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_PLUME_API PlumeEmitter final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeEmitter(Allocator& allocator) noexcept : versions(allocator) {
    }

    ROCKS_PROPERTY() ObjectRefArray<PlumeEmitterVersion> versions;
    ROCKS_PROPERTY() Guid exposedVersion;
    ROCKS_PROPERTY() bool versioningEnabled = false;

#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly)
    PlumeLibraryVisibility libraryVisibility = PlumeLibraryVisibility::Unexposed;
    ROCKS_PROPERTY(EditorOnly) Text category;
    ROCKS_PROPERTY(EditorOnly) Text description;
    ROCKS_PROPERTY(EditorOnly) Text keywords;
#endif
};

} // namespace rocks
