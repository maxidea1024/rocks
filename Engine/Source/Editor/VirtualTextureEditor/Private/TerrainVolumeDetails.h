#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class Allocator;
class ObjectRegistry;

} // namespace rocks

namespace rocks::editor {

class EditorNotifications;
class EditorWorldServices;
class InspectorClassLayouts;

// 지형의 "Virtual Texture" 묶음에 Create Volumes 버튼을 더하는 Inspector 배치다
// (Docs/Design/VirtualTexture 9.1.4절). region을 골라도 그 지형의 주 Actor와 그 목록으로 한다. 서로
// 다른 지형을 함께 골랐거나, 주 Actor가 없거나, 편집 World 밖의 객체(prefab 원형 등)면 버튼이 없다.
//
// 사용 예(모듈의 Startup과 Shutdown):
//   auto details = SharedPtr<TerrainVolumeDetails>::TryMake(allocator, allocator, services,
//                                                           notifications);
//   (void)details.Value()->Register(inspector->ClassLayouts(), Move(isTryoutInProgress));
//   ...
//   details.Value()->Unregister();
//
// 수명: services, notifications, 등록부는 Unregister까지 산다. 행은 이 객체를 약하게 잡으므로
// 보기가 더 오래 살아도 된다. UI 스레드 전용이다.
class TerrainVolumeDetails final : public EnableSharedFromThis<TerrainVolumeDetails> {
public:
    TerrainVolumeDetails(Allocator& allocator, EditorWorldServices& services,
                         EditorNotifications& notifications) noexcept
        : allocator_(allocator), services_(services), notifications_(notifications) {
    }

    ~TerrainVolumeDetails() {
        Unregister();
    }

    TerrainVolumeDetails(const TerrainVolumeDetails&) = delete;
    TerrainVolumeDetails& operator=(const TerrainVolumeDetails&) = delete;

    // Tryout이 도는지다. 도는 동안에는 편집 World에 Actor를 놓지 않는다(RocksStrata 36.3절 16).
    using IsTryoutInProgress = Delegate<bool()>;

    // 배치를 layouts에 등록한다. isTryoutInProgress가 비었으면 Tryout이 없는 것이다. 오류:
    // InspectorClassLayouts::Register의 것. 실패하면 등록하지 않은 상태다.
    Result<void> Register(InspectorClassLayouts& layouts,
                          IsTryoutInProgress&& isTryoutInProgress) noexcept;
    // 등록하지 않았으면 아무 일도 없다.
    void Unregister() noexcept;

private:
    Result<void> Layout(InspectorLayoutBuilder& layout) noexcept;
    // registry가 열린 편집 World의 것인지다.
    bool IsOpen(const ObjectRegistry& registry) const noexcept;
    // registry의 World에 볼륨을 놓을 수 있는지다.
    bool CanSpawn(const ObjectRegistry& registry) const noexcept;
    bool CanPress(const ObjectRegistry& registry, ObjectHandle proxy) const noexcept;
    void Press(const ObjectRegistry& registry, ObjectHandle proxy) noexcept;

    Allocator& allocator_;
    EditorWorldServices& services_;
    EditorNotifications& notifications_;
    InspectorClassLayouts* layouts_ = nullptr;
    IsTryoutInProgress isTryoutInProgress_;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
