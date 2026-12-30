#pragma once

#include <Base/Types.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <RenderData/RenderIds.h>

namespace rocks {

// 지형 component 하나를 대신 그리는 메시다(RenderSceneSubsystem의 지형 항목이 갖는다).
struct TerrainPolyteLink {
    // 메시 component다. null이면 heightmap으로만 그린다.
    ObjectHandle mesh;
    // 렌더러가 받아들인 인스턴스와 이번 packet에 실은 것이다.
    render::RenderInstanceId sent;
    render::RenderInstanceId inFlight;
    bool isLoaded = false;
};

// 지형 component와 그 묶음의 Polyte 메시를 잇는다(Docs/Design/Terrain 16.7절). 메시 component의
// 장면 인스턴스는 머티리얼이나 메시가 바뀔 때마다 새로 만들어지므로, packet마다 지금 인스턴스를
// 찾아 바뀐 것만 보낸다. 이은 메시와 인스턴스가 그대로면 지형 항목을 훑지 않는다.
//
// 사용 예(packet마다):
//   links.Resolve([&](ObjectHandle mesh) noexcept { return PacketInstanceOf(mesh); });
//   if (links.HasChanges()) { /* 항목마다 InstanceOf(link)와 link.sent를 견주고 Load한다 */ }
//   links.Commit(accepted);   // 항목마다 CommitLink도 부른다
//
// 스레드: 게임 lane 전용이다.
class TerrainPolyteLinks {
public:
    explicit TerrainPolyteLinks(Allocator& allocator) noexcept : meshes_(allocator) {
    }

    // link가 가리키는 메시를 바꾼다. null은 끊기다. 오류: 할당 실패(앞 메시 그대로).
    Result<void> Set(TerrainPolyteLink& link, ObjectHandle mesh) noexcept {
        if (link.mesh == mesh) {
            return Result<void>::Success();
        }

        if (!mesh.IsNull()) {
            if (Mesh* known = meshes_.Find(mesh)) {
                ++known->users;
            } else if (auto added = meshes_.Insert(mesh, Mesh{1, {}}); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        Release(link.mesh);
        link.mesh = mesh;
        hasChanges_ = true;
        return Result<void>::Success();
    }

    // 지우는 지형 항목의 link다.
    void Remove(TerrainPolyteLink& link) noexcept {
        Release(link.mesh);
        link = TerrainPolyteLink{};
    }

    // 메시마다 이번 packet 뒤에 렌더러에 있을 인스턴스를 구한다. 없으면 null이다.
    template <typename Find>
    void Resolve(Find&& find) noexcept {
        meshes_.ForEach([&](const ObjectHandle& mesh, Mesh& entry) noexcept {
            const render::RenderInstanceId instance = find(mesh);
            hasChanges_ = hasChanges_ || !(instance == entry.instance);
            entry.instance = instance;
        });
        isResolved_ = true;
    }

    // 받아들여진 마지막 packet 뒤로 이은 메시나 인스턴스가 바뀌었는가다.
    bool HasChanges() const noexcept {
        return hasChanges_;
    }

    render::RenderInstanceId InstanceOf(const TerrainPolyteLink& link) const noexcept {
        const Mesh* mesh = link.mesh.IsNull() ? nullptr : meshes_.Find(link.mesh);
        return mesh != nullptr ? mesh->instance : render::RenderInstanceId{};
    }

    // 이번 packet에 instance를 실었다.
    static void Load(TerrainPolyteLink& link, render::RenderInstanceId instance) noexcept {
        link.inFlight = instance;
        link.isLoaded = true;
    }

    static void CommitLink(TerrainPolyteLink& link, bool accepted) noexcept {
        if (accepted && link.isLoaded) {
            link.sent = link.inFlight;
        }

        link.isLoaded = false;
    }

    // 거부되거나 만들다 실패한 packet의 변경은 다음 packet에 다시 본다. 렌더 연결이 준비되지 않아
    // packet 없이 받아들인 프레임(Resolve를 부르지 않았다)도 변경을 지우지 않는다.
    void Commit(bool accepted) noexcept {
        hasChanges_ = hasChanges_ && !(accepted && isResolved_);
        isResolved_ = false;
    }

    // 렌더 연결이 떨어졌다. 지형 항목도 모두 사라진다.
    void Clear() noexcept {
        meshes_.Clear();
        hasChanges_ = false;
        isResolved_ = false;
    }

private:
    struct Mesh {
        uint32 users = 0;
        render::RenderInstanceId instance;
    };

    void Release(ObjectHandle mesh) noexcept {
        Mesh* entry = mesh.IsNull() ? nullptr : meshes_.Find(mesh);
        if (entry != nullptr && --entry->users == 0) {
            (void)meshes_.Erase(mesh);
        }
    }

    HashMap<ObjectHandle, Mesh> meshes_;
    bool hasChanges_ = false;
    // 마지막 Commit 뒤에 packet을 만들며 메시의 인스턴스를 구했다.
    bool isResolved_ = false;
};

} // namespace rocks
