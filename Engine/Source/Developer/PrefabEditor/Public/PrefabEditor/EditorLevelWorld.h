#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <Prefab/PrefabArchetypeCache.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabEditorArchetypes.h>
#include <World/World.h>

namespace rocks {

// EditorLevelWorld가 만들 World의 입력이다. 포인터가 가리키는 것은 EditorLevelWorld보다 오래 산다.
struct EditorLevelWorldDesc {
    // 레벨과 prefab 패키지를 여는 편집기 패키지 집합이다.
    EditorPackageSet* packages = nullptr;
    // World 객체의 타입과 이름 표다(패키지 집합이 쓰는 것과 같은 것).
    TypeRegistry* types = nullptr;
    NamePool* names = nullptr;
    // 설정 문맥이다(null이어도 된다).
    config::ConfigContext* settings = nullptr;
    // 새 Level에 만들 WorldSettings 클래스다(비면 기본 클래스).
    TypeId worldSettingsType{};
    // 진단용 이름과, 살아 있는 다른 World와 겹치지 않는 실행 문맥이다.
    StringView name;
    ContextId context;
};

// 도구가 저장된 레벨을 읽으려고 여는 편집 World다(조명 굽기, 레벨 메시 묶기). 에디터가 레벨을 여는
// 길(LevelEditing)을 그대로 쓰고, 레벨에 놓은 prefab을 에디터 패키지에서 펼친다. 컴포넌트의 값만
// 읽는 도구용이라 World subsystem은 만들지 않는다. 사용자가 편집 중인 World와 섞이지 않는다.
//
// 사용 예:
//   EditorLevelWorld world(allocator);
//   if (auto opened = world.Open(desc); !opened) { ... }
//   auto level = world.OpenLevel(levelId, true, &diagnostic);
//
// 스레드: 편집기 게임 스레드(EditorPackageSet 소유 스레드) 전용이다.
class ROCKS_PREFABEDITOR_API EditorLevelWorld {
public:
    explicit EditorLevelWorld(Allocator& allocator) noexcept;
    ~EditorLevelWorld();
    EditorLevelWorld(const EditorLevelWorld&) = delete;
    EditorLevelWorld& operator=(const EditorLevelWorld&) = delete;

    // 빈 World를 만든다. 한 번만 부른다. 오류: packages·types·names가 null이거나 이미 열었음
    // InvalidArgument, World·PrefabWorld·PrefabLevelPlacements를 만드는 오류.
    Result<void> Open(const EditorLevelWorldDesc& desc) noexcept;

    // 레벨 하나를 연다. isMain이면 주 Level이다. 배치가 미룬 일까지 끝낸 뒤 돌아온다. 오류:
    // rocks::OpenLevel의 오류, World::Settle의 오류(Level은 이미 편입됐다 — 이 World를 버린다).
    Result<LevelOpenResult> OpenLevel(AssetId level, bool isMain,
                                      AssetDiagnostic* failure) noexcept;

    // 레벨 하나를 레벨 인스턴스로 연다(패키지의 상태를 바꾸지 않는다). 오류:
    // rocks::OpenLevelInstance의 오류, World::Settle의 오류(위와 같이 이 World를 버린다).
    Result<LevelOpenResult> OpenLevelInstance(AssetId level, const LevelInstanceOpen& instance,
                                              AssetDiagnostic* failure) noexcept;

    // 레벨의 내용을 어느 패키지의 것도 아닌 Level로 연다(다른 에셋에 저장할 때). 오류:
    // rocks::OpenLevelDetached의 오류, World::Settle의 오류(위와 같이 이 World를 버린다).
    Result<LevelOpenResult> OpenLevelDetached(AssetId level, AssetDiagnostic* failure) noexcept;

    // 아래 둘은 Open이 성공한 뒤에 쓴다.
    World& Get() noexcept {
        return *world_;
    }

    PrefabLevelPlacements& Placements() noexcept {
        return *placements_;
    }

private:
    Result<LevelOpenResult> Settled(Result<LevelOpenResult> opened) noexcept;

    Allocator& allocator_;
    EditorPackageSet* packages_ = nullptr;
    UniquePtr<World> world_;
    PrefabArchetypeCache archetypes_;
    PrefabEditorArchetypes archetypeSource_;
    UniquePtr<PrefabWorld> prefabs_;
    UniquePtr<PrefabLevelPlacements> placements_;
};

} // namespace rocks
