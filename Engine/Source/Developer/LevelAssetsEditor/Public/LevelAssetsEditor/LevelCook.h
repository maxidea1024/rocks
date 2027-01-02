#pragma once

#include <AssetCooker/CookProcessor.h>
#include <LevelAssets/LevelBody.h>
#include <LevelAssetsEditor/LevelComponentDataCooker.h>
#include <LevelAssetsEditor/LevelPlacementCook.h>
#include <AssetNugget/ScriptClassCookSource.h>
#include <Base/NumericLimits.h>
#include <Core/Move.h>
#include <Navigation/NavSettingsFingerprint.h>
#include <WorldBodyEditor/WorldBodyCookKey.h>

// LevelAsset 쿠킹 처리기다(Docs/Design/LevelPackage/04-CookDuplicateReferences.ko.md 4.1절 LP4).
// 에디터 본문을 정책 없는 임시 Registry로 해석해 Cooked 구성으로 다시 인코딩하고, 본문 Soft 쓰임을
// 쿠킹 색인으로 다시 분류해(2.4절 — EditorOnly 쓰임은 빠진다) 쿠킹 LevelAsset을 쓴다:
// - assetReferences = Hard 대상(쿠커가 연 의존 패키지의 객체 — import), softReferences = 다른 레벨·
//   LazyLoad 값, entityLevels = Cooked 본문에 남은 다른 Level 값의 행만, bodyTypes·bodySubobjects =
//   Cooked 지문, 본문 bulk는 sidecar(프로필이 sidecar를 만들지 않으면 패키지 안 — 3.4절).
// - 쓰기는 에디터 객체의 필드를 잠깐 쿠킹 값으로 바꾸고 쓴 뒤 되돌린다(성공·실패 모두 — 에디터
// 객체는
//   그대로다).
// - 없는 대상은 쿠킹 경고 MissingDependency(Required 쓰임이면 오류).
// - 쿠킹 의존은 에디터 패키지 의존(색인 항목)의 부분집합이어야 한다(Hard 행은 에디터 Hard에,
//   Soft 행은 에디터 Hard·Soft에 — 아니면 저장한 의존 표가 낡았으므로 MissingDependency와 다시
//   저장하라는 오류 로그). 분류는 문맥의 hook 표(context.hooks — 저장·쓰기 검사와 같은 표)로 한다.
// - 에디터 객체 되돌리기가 실패하면 오류 로그를 내고 그 오류를 쓰기 오류보다 앞세운다.
// - cookKey 유도 입력(WriteDerivedKey)은 색인 태그 Level.BodyType의 타입마다 현재 스키마 버전·
//   Cooked 클래스 기본값 지문·선언 subobject 기본값 지문이다(기본값이 바뀌면 그 타입을 쓰는 레벨만
//   다시 쿠킹된다). 지문은 명령 동안 타입별로 기억한다. 그 뒤에 배치 쿠커마다 그 입력이 온다.
// - Strip 뒤·인코딩 전에 배치 원소를 그 타입의 배치 쿠커(AddPlacementCooker — Docs/Design/Prefab/
//   29-Pf8Cook.ko.md 16.37.3절 B1·B2)로 고친다. 쿠커가 없는 원소 타입은 그대로 쓰고 타입마다
//   Warning이다. 고친 원소 payload 안 Soft 값은 본문 Soft 쓰임과 함께 분류해 의존에 넣는다.
// - componentData 행(native 편집 데이터 — Docs/Design/LevelPackage/07-ComponentData.ko.md 7.4절)은
//   Cooked 인코딩 뒤 그 노드 형의 component 쿠커(AddComponentDataCooker — base 사슬로 찾는다)가
//   쿠킹 byte로 바꿔 본문과 같은 배치·codec 규칙으로 싣는다. Cooked 본문에 실리지 않은 노드의
//   행과 쿠커가 없는 형의 행(형마다 Info)은 싣지 않는다.
// - 스트리밍 레벨(LevelAsset::streaming)은 저장한 스트리밍 행으로 Actor와 배치를 셀로 나눠 셀마다
//   본문을 따로 싣는다(LevelAsset::streamingCells — Docs/Design/WorldStreaming 3장). 셀의 에셋은
//   Soft로 적어 레벨과 함께 상주하지 않는다.
// 해석과 인코딩 사이에 EditorOnly 클래스 객체를 뺀다(World StripEditorOnlyLevelObjects — LP-W6,
// Level actors·Actor components에서 순서를 지키며). 쿠킹 저장 검증(6.4절 — 소유 배열 밖 강한 참조
// 거부)은 World LP3w 나머지가 그 함수 안에 더한다.
//
// 사용 예(호스트 — 명령 동안 처리기를 쥔다):
//   LevelCookProcessor levelCook(allocator);
//   (void)RegisterLevelCookProcessor(&levelCook, table);   // table의 TypeRegistry를 건다
namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

// componentData 쿠킹 실패 진단의 detail 값이다. 실패가 행 하나에 매이지 않을 때 쓴다(테이블 위반,
// Actor 테이블 만들기, 할당 실패 등 — Docs/Design/LevelPackage/07-ComponentData.ko.md 7.4절). 행
// 실패의 detail은 그 행의 에디터 테이블 색인이다.
inline constexpr uint64 LevelComponentDataNoRow = NumericLimits<uint64>::Max();

// componentData 행 너겟의 bucket이다(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.5절 — 키는
// 처리기 머리·노드 형·쿠커 형·프로필 설정·쿠커의 WriteComponentKey, 값은 id 0 하나 = 쿠킹 byte).
inline constexpr char LevelComponentDataNuggetBucket[] = "level_component";

// 처리기 id와 판이다. 판 2: EditorOnly Component를 Outer 사슬 규칙으로 뺀다(Docs/Design/Prefab/
// 29-Pf8Cook.ko.md 16.37.2절 C5 3). 판 3: 배치 쿠커가 배치 원소를 고치고 payload Soft 값이 의존에
// 든다(16.37.3절 B2 — 쿠킹 출력 의미가 바뀌면 판을 올린다). 판 4: componentData 행을 component
// 쿠커로 쿠킹해 싣는다(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.4절). 판 5: 스트리밍
// 레벨을 셀로 나눠 싣는다(Docs/Design/WorldStreaming 3장). 판 6: 스트리밍 레벨에 층 종류를 싣는다
// (Docs/Design/WorldStreaming 3장 streamingLayerTypes). 판 10: 셀의 노드만 쓰는 파생 에셋을 셀의
// assets에 싣는다(3.6절 규칙 1). 판 11: 콘텐츠 해시를 준다(Docs/Design/GameNetworking 6.69절 —
// 판을 올려야 재사용한 항목도 해시를 갖는다). 판 12: 셀 표를 평평한 배열로 싣는다
// (Docs/Design/WorldStreaming 3.12절).
inline constexpr NuggetProcessorId LevelCookProcessorId{
    Guid{0x524f434b4c455643ull, 0x0000000000000001ull},
    Guid{0x524f434b4c455656ull, 0x000000000000000cull}};

// GeneratedType<LevelAsset>에 등록한다. 한 스레드에서 쓴다(쿠킹 실행기와 같다 — 지문 기억이
// 바뀐다). 등록이 건 TypeRegistry는 처리기보다 오래 산다. Cook 오류(진단은 context.failure):
// 색인·hook 표·의존 열기 없음 InvalidArgument, LevelAsset이 아님 TypeMismatch, 본문 해석 오류
// (CorruptPackage·UnsupportedVersion), Required 대상 없음·낡은 의존 표 MissingDependency, 의존 열기
// 오류, 배치 쿠커의 오류(그 진단), 배치 Soft 값 모으기 오류, componentData 오류(진단 detail = 행
// 색인 — 표 위반·행 읽기 실패·노드 형 다름은 진단 CorruptPackage, 쿠커 형에 런타임 hook 없음
// Unsupported, 쿠킹 byte 상한 초과 CapacityExceeded, 쿠커의 오류, 행 너겟 verify 불일치
// NuggetMismatch·required 너겟 실패), 쓰기 오류, 되돌리기 오류, 할당 실패.
class ROCKS_LEVELASSETSEDITOR_API LevelCookProcessor final : public CookProcessor {
public:
    explicit LevelCookProcessor(Allocator& allocator) noexcept
        : allocator_(&allocator), rows_(allocator), navigation_(allocator),
          placementCookers_(allocator), componentCookers_(allocator) {
    }

    LevelCookProcessor(const LevelCookProcessor&) = delete;
    LevelCookProcessor& operator=(const LevelCookProcessor&) = delete;

    NuggetProcessorId Identity() const noexcept override {
        return LevelCookProcessorId;
    }

    // entry의 Level.BodyType 태그 타입마다(Guid 순, 중복 하나) 타입 Guid와 상태를 쓴다: 지문을
    // 구했으면 0·스키마 버전·클래스 기본값 지문·subobject 지문 목록, 못 구했으면(미등록·기본값
    // 레코드 실패) 1·오류 코드다(키를 막지 않는다 — 쿠킹이 그 진단으로 실패한다 — 행은
    // WorldBodyCookKeyRows, prefab 처리기와 같다). 그다음 해석할 수 없는 태그 값 수, 배치 쿠커 수
    // (u32), 쿠커마다(원소 TypeId 순) TypeId 16 byte와 그 쿠커의 WritePlacementKey를 쓴다
    // (Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B5). 그다음 component 쿠커 수(u32)와 쿠커마다
    // (TypeId 순) TypeId 16 byte와 WriteLevelKey다(Docs/Design/LevelPackage/07-ComponentData.ko.md
    // 7.4절). 그다음 월드 층 에셋마다의 id와 패키지 지문이다(Docs/Design/WorldStreaming 3.6절
    // 규칙 6). 그다음 스트리밍 레벨이면 셀에 굽는 레벨(태그 Level.EmbeddedLevel의 닫힘)마다의
    // id·패키지 지문·쿠커 입력·층 입력이다(3.8절 7 — 그 레벨들의 본문 타입은 맨 앞 목록에 합친다).
    // 그다음 스트리밍 레벨이면 조명 자료의 id와 패키지 지문이다(Docs/Design/Ignis 14.17.4절).
    // 구운 HLOD가 있으면 HLOD 레벨을 굽는 레벨 목록에 더하고 HLOD 자료의 id와 지문도 쓴다
    // (Docs/Design/Hlod 5.5절).
    // 언제나 참이다. 오류: 등록 전 InvalidArgument, 굽는 레벨이 색인에 없음 NotFound, 쿠커의 오류,
    // 할당 실패.
    Result<bool> WriteDerivedKey(NuggetKeyWriter& writer, const AssetIndexEntry& entry,
                                 const AssetIndex& index) const noexcept override;

    // HLOD 자료를 가리키는 레벨(태그 LevelHlodDataTagKey)이면 failOnStaleHlod를 쓴다. 앞 쿠킹의
    // 결과를 그대로 쓰는 레벨은 낡음을 보지 않으므로, 설정을 켜면 다시 쿠킹해야 한다
    // (Docs/Design/Hlod 5.5절). 그 밖의 레벨은 아무것도 쓰지 않는다.
    void WriteSettingsKey(NuggetKeyWriter& writer,
                          const AssetIndexEntry& entry) const noexcept override;

    Result<void> Cook(CookContext& context) const noexcept override;

    // 서버와 클라이언트가 같은 레벨을 쿠킹했는지 접속할 때 견준다(GameNetworking 6.69절).
    bool HasContentHash() const noexcept override {
        return true;
    }

    // 레벨은 언어별 에셋 판을 가질 수 없다(Docs/Design/Localization 6.5절 LZ5d2c — 배치·스크립트가
    // 레벨 id로 맞물린다).
    bool AcceptsLocalizedVariants() const noexcept override {
        return false;
    }

    // 조명 자료 간선(태그 LevelLightingDataTagKey가 가리키는 Soft 간선)은 Follow다 — 조명 자료를
    // cookSoftReferences와 무관하게 레벨과 늘 함께 쿠킹한다(Docs/Design/Ignis 14.6.9절 IG1c2, UE
    // ULevel::MapBuildData). 스트리밍 레벨은 자료를 자기 패키지에 나눠
    // 싣으므로 Through다(자료의 텍스처만 대상 — 14.17.4절). 쿠킹 패키지의 참조는 Soft
    // 그대로다(자료 실패가 레벨 실패가 되지 않는다 — IGD25). HLOD 자료 간선(태그
    // LevelHlodDataTagKey)은 그리는 프로파일의 스트리밍 레벨이 자기 자료를 가리킬 때 Through이고
    // 아니면 Skip이다(Docs/Design/Hlod 5.5절). 그 밖은 Default다. 할당하지 않고 상태를 보지 않는다.
    CookDependencyRule
    ClassifyCookDependency(const AssetIndexEntry& entry, const TargetProfile& profile,
                           const PackageDependencyEntry& dependency) const noexcept override;

    // 본문 형(Level.BodyType 태그)의 Sparks 클래스가 함수에서 쓰는 하드 에셋이다(공급이 없으면
    // 없다 — Docs/Design/SparksRelease.ko.md 4.1절). 쿠킹은 본문·셀마다 자기 클래스의 것만
    // 상주 의존에 넣는다.
    Result<void> AppendCookDependencies(const AssetIndexEntry& entry,
                                        Array<AssetId>& out) const noexcept override;

    // elementType 배치 원소의 쿠커를 건다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B1 —
    // PrefabEditor RegisterPrefabPlacementCooker가 부른다). 쿠커는 처리기보다 오래 산다. 오류: 0
    // 타입 InvalidArgument, 이미 건 타입 AlreadyExists, 할당 실패.
    Result<void> AddPlacementCooker(TypeId elementType,
                                    const LevelPlacementCooker& cooker) noexcept;

    // nodeType 노드의 componentData 행 쿠커를 건다(Docs/Design/LevelPackage/07-ComponentData.ko.md
    // 7.4절 — 지형은 TerrainTools가 건다). 쿠킹은 노드 형부터 base 사슬로 올라가며 처음 걸린 쿠커를
    // 쓴다. 쿠커는 처리기보다 오래 산다. 오류: 0 타입 InvalidArgument, 이미 건 타입 AlreadyExists,
    // 할당 실패.
    //
    // 사용 예:
    //   if (auto added = levelCook.AddComponentDataCooker(TypeIdOf<MyComponent>(), cooker); !added)
    Result<void> AddComponentDataCooker(TypeId nodeType,
                                        const LevelComponentDataCooker& cooker) noexcept;

    // 레벨 cookKey의 Sparks 클래스 입력 공급을 건다(쿠킹 commandlet의 Sparks 쪽이 건다, null이면
    // 뗀다 — Docs/Design/LevelPackage/03-SaveLoad.ko.md 3.7절 LP8a). 공급은 처리기보다 오래 산다.
    // 공급이 없거나 본문에 Sparks 클래스가 없으면 cookKey는 공급이 없을 때와 같다. 공급은 클래스가
    // 쓰는 에셋도 답한다(AppendCookDependencies).
    void SetScriptClassCookSource(const ScriptClassCookSource* source) noexcept {
        scriptClasses_ = source;
        rows_.Clear(); // 앞 프로그램의 클래스 지문이다
    }

    // 프로젝트 agent 지문 표를 둔다(Docs/Design/Navigation 5.6절 NV5b2 —
    // ConfigureLevelCookNavigation이 부른다). 표가 있으면 쿠킹이 옮기는 navigation 데이터를 열어
    // 런타임에 버려질 agent(열 수 없음· 모르는 이름·지문 다름)를 Warning과 실행 진단으로 알린다.
    // 표가 없으면 보지 않는다(Debug 로그).
    void SetNavigationFingerprints(Array<NavAgentFingerprint>&& expected) noexcept {
        navigation_ = Move(expected);
        navigationChecked_ = true;
    }

    // 프로젝트의 갱신 방식이 DynamicModifiersOnly인지다(ConfigureLevelCookNavigation이 정한다).
    // 참이면 tile 표면이 없는 navigation 데이터를 Warning으로
    // 알린다(Docs/Design/Navigation 14.5절).
    void SetNavigationFollowsModifiers(bool value) noexcept {
        navigationFollowsModifiers_ = value;
    }

    // 참이면 낡은 HLOD 굽기 결과가 경고가 아니라 오류다(CookSettings::failOnStaleHlod). 등록이 쿠킹
    // 설정에서 옮긴다.
    void SetFailOnStaleHlod(bool value) noexcept {
        failOnStaleHlod_ = value;
    }

private:
    friend ROCKS_LEVELASSETSEDITOR_API Result<void>
    RegisterLevelCookProcessor(void* state, CookProcessorTable& table) noexcept;
    friend ROCKS_LEVELASSETSEDITOR_API Result<void>
    ConfigureLevelCookNavigation(LevelCookProcessor& processor,
                                 const config::ConfigContext* settings) noexcept;

    // 레벨 하나의 배치 쿠커·componentData 쿠커·월드 층 입력을 쓴다(WriteDerivedKey — 이 레벨과 굽는
    // 레벨마다).
    Result<void> WriteLevelInputs(NuggetKeyWriter& writer, const AssetIndexEntry& entry,
                                  const AssetIndex& index) const noexcept;

    Allocator* allocator_;
    // 등록이 건다(처리기 표의 등록소 — 바뀌면 지문 기억을 비운다).
    TypeRegistry* types_ = nullptr;
    // 본문 타입 지문 행이다(명령 동안 타입별로 기억한다).
    WorldBodyCookKeyRows rows_;
    // 프로젝트 agent 지문 표와 검사 여부다.
    Array<NavAgentFingerprint> navigation_;
    bool navigationChecked_ = false;
    bool navigationFollowsModifiers_ = false;
    bool failOnStaleHlod_ = false;

    // 원소 타입별 배치 쿠커다(TypeId 순).
    Array<LevelPlacementCookerRow> placementCookers_;
    // 노드 형별 componentData 쿠커다(TypeId 순).
    Array<LevelComponentDataCookerRow> componentCookers_;
    // Sparks 클래스 cookKey 입력 공급이다(없으면 null).
    const ScriptClassCookSource* scriptClasses_ = nullptr;
};

// 쿠킹 처리기 등록이다(state = LevelCookProcessor*, 명령 동안 산다). table의 TypeRegistry를
// 처리기에 걸고, table에 쿠킹 설정이 있으면 failOnStaleHlod를 옮긴다. 오류: null state
// InvalidArgument, CookProcessorTable::Register의 오류.
ROCKS_LEVELASSETSEDITOR_API Result<void>
RegisterLevelCookProcessor(void* state, CookProcessorTable& table) noexcept;

// settings의 NavigationSettings로 프로젝트 agent 지문 표를 만들어 processor에 둔다(Docs/Design/
// Navigation 5.6절 NV5b2 — 제품 쿠킹 처리기 등록이 부른다). 오류(Error 로그): settings null
// InvalidArgument, NavigationSettings 미등록 NotFound, 이름 pool 없음 NotReady,
// NavSettingsFingerprints의 오류.
//
// 사용 예:
//   if (auto set = ConfigureLevelCookNavigation(processors.level, processors.settings); !set) ...
ROCKS_LEVELASSETSEDITOR_API Result<void>
ConfigureLevelCookNavigation(LevelCookProcessor& processor,
                             const config::ConfigContext* settings) noexcept;

} // namespace rocks
