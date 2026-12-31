#pragma once

#include <Base/Compiler.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <World/Actor.h>
#include <World/Navigation/WorldNavigationSettings.h>
#include <World/Streaming/WorldStreamingSettings.h>
#include <World/WorldSettingsValues.h>
#include <Object/SoftObjectRef.h>
#include <StaticLightingTypes/LightBakeWorldSettings.h>
#include <WorldAudioTypes/WorldReverbSettings.h>
#include <WorldAudioTypes/ZoneInteriorSettings.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Object/EditChange.h>
#endif

namespace rocks {

// Level마다 하나 있는 World 설정 Actor다(UE AWorldSettings — Docs/Design/WorldSettings 2장).
// 저장되는 레벨 설정(Director override·중력·KillZ·굽기 설정 등 — 3장)을 담고, 실행 상태는 담지
// 않는다(WTD6). 필드는 그 값을 읽는 단계가 더한다(WTD9 — 3장 표의 단계 칸).
//
// World가 만들고 지킨다: persistent Level에 하나를 spawn하고, 편집 World의 CreateLevel·새 레벨은
// actors 0번에 하나를 두며, 편입하는 Level에서 찾아 기록한다(2.3절). DestroyActor로 지울 수
// 없다(2.5절). 프로젝트는 파생 클래스로 필드를 더하고 설정 WorldClassesSettings로 고른다(2.6절).
// 유효 WorldSettings는 World::WorldSettingsActor로 얻는다(예약 → 주 Level → persistent Level).
//
// root Component가 없어 Transform이 없다. 배치 목록에 나오지 않는다(NotPlaceable). Inspector는
// Actor 일반 범주(Actor·Activation)를 보이지 않는다(UE hidecategories — 2.2절, 파생은
// ShowCategories로 되살린다).
//
// 사용 예(유효 것 읽기):
//   auto value = world.WithWorldSettings<MyWorldSettings>(
//       [](MyWorldSettings& settings) noexcept { return settings.killZ; });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(WorldOnly, ScriptExtensible, NotPlaceable,
            HideCategories = "Actor;Activation;Actor Streaming")
class ROCKS_WORLD_API WorldSettings : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit WorldSettings(Allocator& allocator) noexcept
        : Actor(allocator), navigation(allocator), defaultReverb(allocator),
          defaultBaseSoundMix(allocator), streaming(allocator) {
        SetDefaultSpatiallyLoaded(false);
    }

    // 맵 전체 설정이라 늘 읽는다(UE AInfo).
    bool CanBeSpatiallyLoaded() const noexcept override {
        return false;
    }

#if ROCKS_WITH_EDITOR_DATA
    // 사용자는 World Settings 창에서 고친다.
    bool IsListedInOutliner() const noexcept override {
        return false;
    }
#endif

    // 이 맵을 열 때 쓸 GameDirector 클래스다(UE DefaultGameMode — WorldSettings 3장·4.4절). 비면
    // 프로젝트 기본(GameInstanceConfig defaultDirectorType)을 쓴다. 맵을 여는 쪽 지정
    // (MapDesc::directorType)이 이 값을 덮는다(엔진 런타임 19.3절).
    //
    // World는 Gameplay를 모르므로 형은 ClassRef<Actor>다. GameDirector 파생인지는 맵 열기가
    // 검사한다 — 아니면 Error 한 줄(InvalidDirectorType) 뒤 열기가 InvalidArgument로 실패한다
    // (다음 순위로 내려가지 않는다). 예:
    //   settings.directorOverride = ClassRef<Actor>(ObjectTypeIdOf<ArenaDirector>());
    ROCKS_PROPERTY(Edit, ScriptReadOnly, Category = "Director", DisplayName = "Director Override",
                   Help = "GameDirector class used when this map is opened. Empty uses the project "
                          "default; a director type given by the caller opening the map wins.")
    ClassRef<Actor> directorOverride;

    // --- 월드 경계·중력·시간(Docs/Design/WorldSettings 3.4절 — World가 프레임 시작에 다시 읽어
    // World::SettingsValues로 맡는다. 비유한 값은 기본, 음수 시간 값은 0으로 쓰고 Warning을 낸다)
    // ---

    // KillZ 아래로 떨어지거나 월드 경계를 넘은 Actor를 검사할지다(UE bEnableWorldBoundsChecks).
    ROCKS_PROPERTY(Edit, Advanced, ScriptReadOnly, Category = "World",
                   DisplayName = "Enable World Bounds Checks",
                   Help = "Checks whether actors fell below Kill Z or left the world bounds.")
    bool enableWorldBoundsChecks = true;
    // 이 높이(cm)보다 낮아진 Actor를 월드 밖으로 본다(UE KillZ).
    ROCKS_PROPERTY(Edit, ScriptReadOnly, Category = "World", DisplayName = "Kill Z",
                   EnableIf = "enableWorldBoundsChecks", Units = "Centimeters",
                   Help = "Actors that fall below this height are removed from the world.")
    double killZ = DefaultKillZ;
    // 켜면 globalGravityZ가 이 맵의 중력이다(UE bGlobalGravitySet). 끄면 프로젝트 물리 설정
    // defaultGravityZ다. 바뀌면 물리 장면이 다음 step부터 쓴다(잠든 body는 깨우지 않는다).
    ROCKS_PROPERTY(Edit, ScriptReadOnly, Category = "Physics",
                   DisplayName = "Override World Gravity",
                   Help = "Uses Global Gravity Z instead of the project physics gravity.")
    bool overrideWorldGravity = false;
    // overrideWorldGravity일 때의 중력 Z(cm/s², 보통 음수 — UE GlobalGravityZ)다.
    ROCKS_PROPERTY(Edit, ScriptReadOnly, Category = "Physics", DisplayName = "Global Gravity Z",
                   EnableIf = "overrideWorldGravity", Units = "CentimetersPerSecondSquared",
                   Help = "Gravity along Z used when Override World Gravity is on.")
    double globalGravityZ = 0.0;
    // 게임 시계 배율 setter(World::SetTimeDilation)가 자르는 범위다(UE Min/MaxGlobalTimeDilation).
    ROCKS_PROPERTY(Edit, Advanced, ScriptReadOnly, Category = "Tick",
                   DisplayName = "Min Global Time Dilation", Min = 0,
                   Help = "Smallest time dilation the game may set.")
    double minGlobalTimeDilation = DefaultMinGlobalTimeDilation;
    ROCKS_PROPERTY(Edit, Advanced, ScriptReadOnly, Category = "Tick",
                   DisplayName = "Max Global Time Dilation", Min = 0,
                   Help = "Largest time dilation the game may set.")
    double maxGlobalTimeDilation = DefaultMaxGlobalTimeDilation;
    // 게임 시계가 한 프레임에 나아가는 실제 시간의 범위(초 — UE Min/MaxUndilatedFrameTime,
    // FixupDeltaSeconds)다. max의 +∞는 자르지 않음이다.
    ROCKS_PROPERTY(Edit, Advanced, ScriptReadOnly, Category = "Tick",
                   DisplayName = "Min Undilated Frame Time", Min = 0, Units = "Seconds",
                   Help = "Shortest frame time the game clock advances by.")
    double minUndilatedFrameTime = DefaultMinUndilatedFrameTime;
    ROCKS_PROPERTY(Edit, Advanced, ScriptReadOnly, Category = "Tick",
                   DisplayName = "Max Undilated Frame Time", Min = 0, Units = "Seconds",
                   Help = "Longest frame time the game clock advances by.")
    double maxUndilatedFrameTime = DefaultMaxUndilatedFrameTime;

    // --- AI(Docs/Design/WorldSettings 3.5절 — 읽는 쪽은 Ai 모듈이다) ---

    // 끄면 이 맵에서 behavior tree·blackboard·perception·환경 질의가 시작되지 않는다(UE
    // bEnableAISystem). AI가 없는 맵(메뉴 등)에서 끈다. 플레이를 시작한 뒤 바꾼 값은 그 World에
    // 들어가지 않는다. AiController의 이동과 StateTree는 이 값을 보지 않는다. StateTree가 낸 환경
    // 질의는 실패한다.
    ROCKS_PROPERTY(Edit, Advanced, ScriptReadOnly, Category = "AI",
                   DisplayName = "Enable AI System",
                   Help = "Lets behavior trees, blackboards, perception and environment queries "
                          "run in this map.")
    bool enableAiSystem = true;

    // --- 내비게이션(Docs/Design/Navigation 12장 — 읽는 쪽은 Navigation 모듈이다) ---

    // 이 맵이 쓰는 agent와 갱신 방식이다(UE NavigationSystemConfig). 플레이를 시작한 뒤 바꾼 값은
    // 그 World에 들어가지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Navigation",
                   Help = "Navigation agents and navmesh generation of this map.")
    WorldNavigationSettings navigation;

    // --- 미리 계산한 조명(Docs/Design/WorldSettings 3.2절 IG3 행, Ignis 4.2·14.8.1절) ---

    // 참이면 이 맵은 미리 계산한 조명을 쓰지 않는다(UE bForceNoPrecomputedLighting). 굽기 추출이
    // 굽지 않고(Disabled·IGN027), 렌더러는 미구움 경고를 내지 않는다.
    ROCKS_PROPERTY(Edit, Advanced, ScriptReadOnly, Category = "Light Bake",
                   DisplayName = "Force No Precomputed Lighting",
                   Help = "The map uses no precomputed lighting. The bake is refused.")
    bool forceNoPrecomputedLighting = false;
    // 참이면 모든 메시가 라이트맵 없이 볼륨 라이트맵만 받는다(UE bForceVolumetricLightmapsOnly).
    // 굽기의 가림·반사에는 그대로 참여한다.
    ROCKS_PROPERTY(Edit, Advanced, ScriptReadOnly, Category = "Light Bake",
                   DisplayName = "Force Volumetric Lightmaps Only",
                   Help = "All meshes receive the volumetric lightmap instead of lightmaps.")
    bool forceVolumeLightmapsOnly = false;

    // --- 소리(Docs/Design/AudioSystem 3.63.11절 AU11e — 읽는 쪽은 AudioWorldSubsystem이다) ---

    // 리스너가 리버브 존 밖에 있을 때의 리버브다(UE DefaultReverbSettings).
    ROCKS_PROPERTY(Edit, Category = "Audio",
                   Help = "Reverb used while the listener is outside every reverb zone.")
    WorldReverbSettings defaultReverb;
    // 리버브 존 밖의 안팎 설정이다(UE DefaultAmbientZoneSettings). 분류의 applyAmbientVolumes가
    // 켜진 소리만 받는다.
    ROCKS_PROPERTY(Edit, Category = "Audio",
                   Help = "Interior settings used outside every reverb zone, for sounds whose "
                          "category applies ambient volumes.")
    ZoneInteriorSettings defaultAmbientZone;
    // 이 맵의 base 믹스다(MixSnapshot 에셋 — UE DefaultBaseSoundMix). 비었으면 엔진 기본 믹스다.
    // 게임과 Tryout에서만 건다.
    ROCKS_PROPERTY(Edit, Category = "Audio",
                   Help = "Mix snapshot asset active while the map is played. Empty uses the "
                          "engine default mix.")
    SoftObjectRef<Object> defaultBaseSoundMix;

    // --- 월드 스트리밍(Docs/Design/WorldStreaming 2.1절 — UE AWorldSettings의 UWorldPartition) ---

    // 이 맵의 격자와 월드 층이다. enabled면 맵을 셀로 나눠 읽는다. 저장·쿠킹 검증이 값을
    // 검사한다(LevelDiagnosticCode::InvalidStreamingSettings).
    ROCKS_PROPERTY(Edit, Category = "World Streaming",
                   Help = "Splits the map into cells that load around the players.")
    WorldStreamingSettings streaming;

#if ROCKS_WITH_EDITOR_DATA
    // 이 맵의 굽기 설정이다(EditorOnly — UE LightmassSettings, Ignis 4.2절 테이블). 굽기 추출이
    // 읽고 굽기 결과(LevelLightingData)가 snapshot을 남긴다. 범위는
    // ValidateLightBakeWorldSettings가 본다(위반은 굽기 진단 IGN026).
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Light Bake", DisplayName = "Light Bake Settings",
                   Help = "Settings of the light bake of this map.")
    LightBakeWorldSettings lightBakeSettings;

    // 편집 가능 판정 hook이다(Docs/Design/WorldSettings 2.2절 — UE bActorLabelEditable = false,
    // WorldSettings.cpp:152). 사용자·도구 편집의 label만 잠근다(Inspector 이름 칸·경로 쓰기 거부).
    // 그 밖의 필드와 undo·복사는 참이다. 편집 진입점(EditObjects·EditField·InteractiveEdit)이
    // 부른다 — 직접 부를 일은 시험뿐이다. 예:
    //   bool editable = settings.CanEdit(EditQuery{labelField, path, EditOrigin::User});
    bool CanEdit(const EditQuery& query) const noexcept;
#endif
};

} // namespace rocks
