#pragma once

#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <PrefabEditor/EditorLevelWorld.h>

namespace rocks {

class AssetService;
class HlodBuilderTable;
class HlodSourceTable;
class World;
struct TargetProfile;

namespace platform {

class FileSystem;

} // namespace platform

// HlodLevelBake가 쓰는 것이다. 가리키는 것은 모두 그 객체보다 오래 산다.
struct HlodLevelBakeDesc {
    AssetService& assets;
    // 에셋 파일을 읽는 파일 시스템이다.
    platform::FileSystem& files;
    // 구울 레벨을 빠짐없이 연 편집 World와 그 주 Level이다. 굽기는 안쪽 레벨을 이 World에 더 연다.
    World& world;
    ObjectHandle level;
    AssetId levelAsset;
    const HlodSourceTable& sources;
    const HlodBuilderTable& builders;
    // 굽는 호스트의 것이다.
    const TargetProfile& profile;
    // 하던 일을 두는 파일 시스템과 폴더(`<Intermediate>/Hlod/<레벨 id>`)다.
    platform::FileSystem& jobFiles;
    StringView jobRoot;
    // HLOD 레벨을 만들 World의 재료다. context는 world의 것과 달라야 한다.
    EditorLevelWorldDesc draft;
};

} // namespace rocks
