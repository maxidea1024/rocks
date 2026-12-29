#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/SoftObjectRef.h>
#include <Object/StructRefArray.h>
#include <Plume/PlumeAssetVersion.h>
#include <Plume/PlumeGraphPortDefault.h>
#include <Plume/PlumeInputRename.h>
#include <Plume/PlumeLibraryVisibility.h>
#include <Plume/PlumeModuleDependency.h>
#include <Plume/PlumeNumericOutputTypeSelection.h>
#include <Plume/PlumeScriptRole.h>
#include <Plume/PlumeScriptVariable.h>

#if ROCKS_WITH_EDITOR_DATA
#include <NodeGraph/GraphDocument.h>
#endif

namespace rocks {

class PlumeScript;

// 모듈이 기본으로 들어갈 수 있는 단계다(PlumeScriptRole bit — 입자 생성·보간 생성·갱신·이벤트·
// 시뮬레이션 단계, UE FVersionedNiagaraScriptData::ModuleUsageBitmask 기본).
inline constexpr uint32 PlumeDefaultModuleUsageMask =
    (1u << static_cast<uint32>(PlumeScriptRole::ParticleSpawn)) |
    (1u << static_cast<uint32>(PlumeScriptRole::ParticleSpawnInterpolated)) |
    (1u << static_cast<uint32>(PlumeScriptRole::ParticleUpdate)) |
    (1u << static_cast<uint32>(PlumeScriptRole::ParticleEvent)) |
    (1u << static_cast<uint32>(PlumeScriptRole::ParticleSimulationStage));

// 스크립트 버전 하나의 데이터다(Docs/Design/Plume/04-AssetModel.ko.md 4.5·4.11.3절, UE
// FVersionedNiagaraScriptData). PlumeScript의 하위 객체로 산다. 모듈·함수·동적 입력만 버전을 둘
// 이상 가진다. 그래프 문서가 이 버전의 원본이다. 필드는 모두 편집 데이터다(UE도 이 struct 전체가
// WITH_EDITORONLY_DATA) — 실행은 시스템의 컴파일 결과(PlumeSystem::compiled)만 읽는다.
//
// 스레드: 자산 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_PLUME_API PlumeScriptVersion final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeScriptVersion(Allocator& allocator) noexcept
#if ROCKS_WITH_EDITOR_DATA
        : deprecationRecommendation(allocator), moduleDependencies(allocator),
          providedDependencies(allocator), inputRenames(allocator), inlineFormat(allocator),
          variables(allocator), graph(allocator), graphLayout(allocator), portDefaults(allocator)
#endif
    {
        (void)allocator;
    }

#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly) PlumeAssetVersion version;
    ROCKS_PROPERTY(EditorOnly) Text changeNote;
    ROCKS_PROPERTY(EditorOnly) bool deprecated = false;
    // 폐기된 모듈 대신 쓸 모듈이다(편집기 안내 — 쿠킹 의존이 아니므로 soft).
    ROCKS_PROPERTY(EditorOnly) SoftObjectRef<PlumeScript> deprecationRecommendation;
    ROCKS_PROPERTY(EditorOnly) Text category;
    ROCKS_PROPERTY(EditorOnly) Text description;
    ROCKS_PROPERTY(EditorOnly) Text keywords;
    ROCKS_PROPERTY(EditorOnly)
    PlumeLibraryVisibility libraryVisibility = PlumeLibraryVisibility::Unexposed;
    // 노드 메뉴 검색이 맨 위 'Suggested' 분류에 올리는가다(UE bSuggested — 편집 메뉴 표지, 컴파일
    // 결과와 무관).
    ROCKS_PROPERTY(EditorOnly) bool suggested = false;
    // 모듈이 들어갈 수 있는 단계(PlumeScriptRole bit)다.
    ROCKS_PROPERTY(EditorOnly) uint32 moduleUsageMask = PlumeDefaultModuleUsageMask;
    ROCKS_PROPERTY(EditorOnly) Array<PlumeModuleDependency> moduleDependencies;
    ROCKS_PROPERTY(EditorOnly) Array<Name> providedDependencies;
    // 버전 사이 입력 변환 hook의 등록 이름이다(16.9절 — 비면 inputRenames만 쓴다).
    ROCKS_PROPERTY(EditorOnly) Name conversionUtility;
    ROCKS_PROPERTY(EditorOnly) Array<PlumeInputRename> inputRenames;
    // 동적 입력을 한 줄 식으로 보이는 서식 토큰이다(UE InlineDynamicInputFormatTokens).
    ROCKS_PROPERTY(EditorOnly) Array<String> inlineFormat;
    ROCKS_PROPERTY(EditorOnly)
    PlumeNumericOutputTypeSelection numericOutputTypeSelection =
        PlumeNumericOutputTypeSelection::Largest;
    // 폐기 안내 글이다(UE DeprecationMessage — 9.21.14절 PUD392). deprecated일 때만 뜻이 있고,
    // 컴파일 경고 ScriptDeprecated가 붙여 보인다(PUD393).
    ROCKS_PROPERTY(EditorOnly) Text deprecationNote;
    // 실험 기능 표지와 그 안내 글이다(UE bExperimental·ExperimentalMessage — 편집 스택이 보인다).
    ROCKS_PROPERTY(EditorOnly) bool experimental = false;
    ROCKS_PROPERTY(EditorOnly) Text experimentalNote;
    // 모듈 쓰임 안내 글이다(UE NoteMessage — 모듈이 스택에 있으면 편집기가 정보로 보인다).
    ROCKS_PROPERTY(EditorOnly) Text usageNote;
    // 그래프 변수의 기본값 모드·binding이다(06.12.16절 PU4f2c1 — 열쇠 (name, type), 없는 변수는
    // Value).
    ROCKS_PROPERTY(EditorOnly) Array<PlumeScriptVariable> variables;
    // 스크립트 그래프(PlumeSchema 도메인)와 배치다.
    ROCKS_PROPERTY(EditorOnly) nodegraph::GraphDocument graph;
    ROCKS_PROPERTY(EditorOnly) nodegraph::GraphDocumentLayout graphLayout;
    // 포트 타입 Plume.Input 노드의 기본 포트 객체 표다(객체는 이 객체 아래 holder "PortDefaults"의
    // 하위 객체 — 09.7.4·09.9.5절, PUD246·PUD262).
    ROCKS_PROPERTY(EditorOnly) StructRefArray<PlumeGraphPortDefault> portDefaults;
#endif
};

} // namespace rocks
