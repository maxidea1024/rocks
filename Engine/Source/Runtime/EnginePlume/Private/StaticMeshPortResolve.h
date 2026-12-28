#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AssetManager;
class PlumeParameterStore;
class World;
struct StaticMeshPortSettings;

// 메시 찾기의 결과다(Docs/Design/Plume/09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md 9.20.4절 —
// UE ResolveStaticMesh의 (컴포넌트, 메시)). 메시는 에셋과 그 안 경로(비면 대표 객체)이고, User 에셋
// 값에서 왔으면 그 객체 handle(에셋 Registry)이다. 메시가 없으면 meshAsset이 null이다.
struct StaticMeshPortFound {
    explicit StaticMeshPortFound(Allocator& allocator) noexcept : meshPath(allocator) {
    }

    ObjectHandle component;
    AssetId meshAsset;
    String meshPath;
    ObjectHandle meshObject;
};

// 찾기의 입력이다. world·effectComponent는 인스턴스의 World와 효과 컴포넌트(없으면 null·빈
// handle), users는 인스턴스 User 저장소, manager는 World의 에셋 매니저(없으면 null — User 에셋 값을
// 메시로 풀지 못한다)다.
struct StaticMeshPortResolveInput {
    const StaticMeshPortSettings* settings = nullptr;
    World* world = nullptr;
    ObjectHandle effectComponent;
    const PlumeParameterStore* users = nullptr;
    AssetManager* manager = nullptr;
};

// sourceMode 차례로 (컴포넌트, 메시)를 찾아 out에 둔다(9.20.4절 표 1–5). 찾기는 handle과 참조만
// 보고 정점을 열지 않는다(매 tick 다시 부른다). 컴포넌트의 메시는 로드 사본이 있을 때만이다.
// 오류: 경로 복사 할당 실패 OutOfMemory. 스레드: World 소유 스레드.
Result<void> ResolveStaticMeshPortSource(const StaticMeshPortResolveInput& input,
                                         StaticMeshPortFound& out) noexcept;

} // namespace rocks
