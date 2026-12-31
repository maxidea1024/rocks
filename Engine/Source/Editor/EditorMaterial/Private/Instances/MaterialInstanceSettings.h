#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Material/MaterialLightBakeOverrides.h>
#include <MaterialSchema/MaterialAssetReference.h>
#include <MaterialSchema/MaterialTraitOverrides.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class EditorPackageSet;
} // namespace rocks

namespace rocks::editor {

class AppliedAssetReader;

class MaterialInstanceObject;

// 인스턴스에서 파라미터가 아닌 속성을 읽고 쓴다(Docs/Design/MaterialEditor 15.5절). 인스턴스는 덮은
// 값만 가지므로, 부모의 유효 값(inherited)을 먼저 읽고 그 위에 덮은 값을 얹어 보인다.
//
// 사용 예:
//   (void)ReadInheritedMaterialSettings(packages, parent, inherited);
//   (void)ReadMaterialSettings(packages, instance, inherited, shown);
//   ... 사용자가 shown을 고친 뒤 ...
//   MaterialSettingAssets assets;
//   (void)OpenMaterialSettingAssets(packages, shown, assets);
//   auto changed = WriteMaterialSettings(packages, instance, shown, assets);
//
// 스레드: 에셋 Registry의 소유 스레드 전용이다.

// 속성이 가리키는 에셋의 객체다. 인스턴스가 객체로 참조하는 것만 있다.
struct MaterialSettingAssets {
    ObjectHandle parent{};
    ObjectHandle physicalMaterial{};
    ObjectHandle subsurfaceProfile{};
    ObjectHandle specularProfile{};
    ObjectHandle toonProfile{};
};

// parent를 부모로 둔 인스턴스가 물려받는 값을 out에 쓴다. 켜고 끔은 모두 꺼짐이다. parent가
// null이면 기본값이다. 오류: 사슬이 끊기거나 돎, 객체를 열지 못함, 할당 실패. 실패하면 out은
// 기본값이다.
Result<void> ReadInheritedMaterialSettings(EditorPackageSet& packages, ObjectHandle parent,
                                           MaterialInstanceObject& out,
                                           AppliedAssetReader* applied = nullptr) noexcept;

// instance의 값을 out에 쓴다. 덮지 않은 속성은 inherited의 값이다. out의 showInherited는 그대로다.
// 오류: 객체를 열지 못함.
Result<void> ReadMaterialSettings(EditorPackageSet& packages, ObjectHandle instance,
                                  const MaterialInstanceObject& inherited,
                                  MaterialInstanceObject& out) noexcept;

// settings가 가리키는 에셋을 연다. 꺼진 속성의 에셋은 열지 않는다. 오류: 에셋을 열지 못함.
Result<void> OpenMaterialSettingAssets(EditorPackageSet& packages,
                                       const MaterialInstanceObject& settings,
                                       MaterialSettingAssets& out) noexcept;

// 새로 고른 Polyte 대체 머티리얼이 머티리얼인지 본다. 이 속성은 Soft 참조라 id만 저장하므로 쓰기
// 전에 부른다. instance에 이미 있는 값, 꺼진 값, 없음은 보지 않는다. 색인에 없는 에셋은 막지
// 않는다: 물려받은 대체 머티리얼이 지워졌어도 속성을 켜고 없음으로 바꿀 수 있어야 한다.
// 오류: 머티리얼이 아니면 TypeMismatch, instance를 읽거나 에셋을 열지 못함.
Result<void> CheckPolyteMaterialSetting(EditorPackageSet& packages, ObjectHandle instance,
                                        const MaterialInstanceObject& settings) noexcept;

// settings를 instance에 쓴다. 꺼진 속성의 override는 지운다. 바뀐 것이 있으면 참이다. 기록과 통지는
// 하지 않는다(편집 명령 안에서 부른다). 오류: instance를 쓸 수 없음, 가리킨 에셋의 형이 다르면
// TypeMismatch(Polyte 대체 머티리얼은 CheckPolyteMaterialSetting이 본다).
Result<bool> WriteMaterialSettings(EditorPackageSet& packages, ObjectHandle instance,
                                   const MaterialInstanceObject& settings,
                                   const MaterialSettingAssets& assets) noexcept;

// WriteMaterialSettings가 고치는 MaterialInstance 필드의 이름이다.
Span<const StringView> MaterialSettingFields() noexcept;

// 두 객체를 인스턴스에 쓰면 같은가다. 꺼진 속성의 값과 화면에만 쓰는 값은 보지 않는다.
bool SameMaterialSettings(const MaterialInstanceObject& left,
                          const MaterialInstanceObject& right) noexcept;

// 끈 속성의 앞 값을 기억했다가 다시 켤 때 돌려준다. 인스턴스는 덮은 값만 가지므로 끄면 값을 잃는다.
// 잠깐 껐다 켜며 견주는 동안 값을 잃지 않게 창이 열려 있는 동안만 기억한다(UE도 창의 객체가 값을
// 쥔다).
//
// 사용 예:
//   memory.Note(stored, inherited, edited);   // 켜고 끔이 바뀐 편집을 쓰기 전에
//   (void)WriteMaterialSettings(packages, instance, edited, assets);
class MaterialSettingMemory final {
public:
    explicit MaterialSettingMemory(Allocator& allocator) noexcept : traits_(allocator) {
    }

    // before는 편집 전, after는 편집 뒤 값이다. 다시 켠 속성의 값이 아직 물려받은 값이면 기억한
    // 값으로 바꾼다.
    void Note(const MaterialInstanceObject& before, const MaterialInstanceObject& inherited,
              MaterialInstanceObject& after) noexcept;

private:
    // 꺼져 있고 앞 값이 있는 속성만 값을 갖는다.
    material::MaterialTraitOverrides traits_;
    MaterialLightBakeOverrides light_;
    Optional<material::MaterialAssetReference> physicalMaterial_;
    Optional<material::MaterialAssetReference> subsurfaceProfile_;
    Optional<material::MaterialAssetReference> specularProfile_;
    Optional<material::MaterialAssetReference> toonProfile_;
    Optional<material::MaterialAssetReference> polyteMaterial_;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
