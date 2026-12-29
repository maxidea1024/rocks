#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class PlumeParameterStore;
class World;
struct SkeletalMeshPortSettings;

// 찾기의 결과다(Docs/Design/Plume/09-DataPorts/09.21-Pu8g4SkeletalMeshPort.ko.md 9.21.4절 — UE
// GetSkinnedMesh의 (컴포넌트, 메시)). 메시는 에셋과 그 안 경로(비면 대표 객체)이고, 컴포넌트의
// 메시는 로드 사본이 있을 때만이다(없으면 meshAsset null). userObject는 찾기 1의 User 값이고,
// userTypeMismatch는 그 값이 Actor도 스킨 메시 컴포넌트도 아니라는 뜻이다(경고 — 메시 없음).
struct SkeletalMeshPortFound {
    explicit SkeletalMeshPortFound(Allocator& allocator) noexcept : meshPath(allocator) {
    }

    ObjectHandle component;
    AssetId meshAsset;
    String meshPath;
    ObjectHandle userObject;
    bool userTypeMismatch = false;
};

// 찾기의 입력이다. world·effectComponent는 인스턴스의 World와 효과 컴포넌트(없으면 null·빈
// handle), users는 인스턴스 User 저장소다.
struct SkeletalMeshPortResolveInput {
    const SkeletalMeshPortSettings* settings = nullptr;
    World* world = nullptr;
    ObjectHandle effectComponent;
    const PlumeParameterStore* users = nullptr;
};

// 9.21.4절 표 1–7 차례로 (컴포넌트, 메시)를 찾아 out에 둔다. handle과 참조만 보고 정점을 열지
// 않는다(매 tick 다시 부른다). 오류: 경로 복사·원천 Actor 참조 할당 실패. 스레드: World 소유
// 스레드.
Result<void> ResolveSkeletalMeshPortSource(const SkeletalMeshPortResolveInput& input,
                                           SkeletalMeshPortFound& out) noexcept;

} // namespace rocks
