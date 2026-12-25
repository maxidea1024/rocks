#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <ShaderCompiler/DevelopmentMaterialBundles.h>

namespace rocks::editor {

// 노드 그림 셰이더 묶음의 상태다.
enum class MaterialNodeShaderState : uint8 {
    // 아직 컴파일이 끝나지 않았다.
    Waiting,
    // 컴파일했지만 렌더러가 아직 새 셰이더로 바꾸지 않았다. 다음에 그리는 프레임이 바꾼다.
    Compiled,
    // 렌더러가 그릴 수 있다.
    Ready,
    Failed,
    // 컴파일을 취소했거나 끝내지 못했다. 같은 묶음을 다시 Add하면 다시 컴파일한다.
    Stopped
};

// 열린 머티리얼 창들의 노드 그림 셰이더를 개발 묶음 표의 노드 미리보기 칸에 모아 올린다
// (Docs/Design/MaterialEditor 12.5b절 MED44). 같은 셰이더를 쓰는 그림은 묶음 하나를 나눠 쓴다. 앞에
// 올린 것이 컴파일되는 동안 늘어난 묶음은 끝난 뒤 한 번에 올린다.
//
// 사용 예:
//   MaterialNodePreviewBundles bundles(allocator, shader::DevelopmentMaterialBundles(), isAdopted);
//   (void)bundles.Add(preview.bundle);
//   if (bundles.CanPublish()) { bundles.Publish(); }          // 프레임마다
//   if (bundles.StateOf(*preview.bundle) == MaterialNodeShaderState::Ready) { ... 그린다 ... }
//   bundles.Remove(*preview.bundle);
//
// 수명: table은 이 객체보다 오래 산다. 스레드: UI 스레드 전용이다.
class MaterialNodePreviewBundles final {
public:
    using Bundle = SharedPtr<const shader::DevelopmentMaterialBundle>;
    // 렌더러가 그 묶음 id의 셰이더로 바꾸었는지 답한다(render::ProjectBundlePublication::Contains).
    using IsAdopted = Delegate<bool(uint64)>;
    // 렌더러가 셰이더를 바꿀 때마다 달라지는 번호다(render::ProjectBundlePublication::Generation).
    using Adoptions = Delegate<uint64()>;

    MaterialNodePreviewBundles(Allocator& allocator, shader::DevelopmentMaterialBundleTable& table,
                               IsAdopted&& isAdopted, Adoptions&& adoptions = {}) noexcept;
    ~MaterialNodePreviewBundles() noexcept;

    MaterialNodePreviewBundles(const MaterialNodePreviewBundles&) = delete;
    MaterialNodePreviewBundles& operator=(const MaterialNodePreviewBundles&) = delete;

    // bundle을 쓴다. 같은 셰이더를 이미 쓰면 수만 는다. 오류: null InvalidArgument, 할당 실패.
    Result<void> Add(const Bundle& bundle) noexcept;
    // 실패한 묶음을 다음에 다시 올려 컴파일하게 한다(UE Force Refresh). 그때까지는 Waiting이다.
    // 실패하지 않았거나 Add하지 않은 묶음이면 무동작이다.
    void Retry(const shader::DevelopmentMaterialBundle& bundle) noexcept;
    // Add 한 번을 되돌린다. 아무도 쓰지 않는 묶음은 다음에 올릴 때 빠진다(그때까지는 다시 쓰면 바로
    // 그릴 수 있다). Add하지 않은 묶음이면 무동작이다.
    void Remove(const shader::DevelopmentMaterialBundle& bundle) noexcept;

    MaterialNodeShaderState StateOf(const shader::DevelopmentMaterialBundle& bundle) const noexcept;

    // 렌더러가 셰이더를 바꾼 번호다. 달라졌으면 같은 묶음도 다른 색을 낼 수 있다(셰이더 파일을
    // 고쳤을 때). adoptions를 주지 않았으면 0이다.
    uint64 AdoptionNumber() const noexcept {
        return adoptions_.IsBound() ? adoptions_.Execute() : 0;
    }

    // 올릴 새 묶음이 있고, 앞에 올린 것(머티리얼 포함)의 컴파일이 모두 끝났는가다.
    bool CanPublish() const noexcept;
    // 쓰는 묶음을 모두 올린다. 실패하면 Error를 한 번 남기고, 다음 Add가 다시 올리게 한다.
    void Publish() noexcept;
    // 쓰는 묶음이 없으면 표에서 모두 뺀다(머티리얼 창이 모두 닫혔을 때).
    void ReleaseUnused() noexcept;

    const shader::DevelopmentMaterialBundleTable& Table() const noexcept {
        return table_;
    }

private:
    struct Entry {
        Bundle bundle;
        uint32 users = 0;
        // 표에 올린 세대다. 0이면 아직 올리지 않았거나 다시 올려야 한다. 계속 올라 있으면 처음 올린
        // 세대 그대로다.
        uint64 since = 0;
    };

    Entry* Find(const shader::DevelopmentMaterialBundle& bundle) noexcept;
    const Entry* Find(const shader::DevelopmentMaterialBundle& bundle) const noexcept;
    Result<void> PublishUsed() noexcept;

    shader::DevelopmentMaterialBundleTable& table_;
    IsAdopted isAdopted_;
    Adoptions adoptions_;
    Array<Entry> entries_;
    // 마지막으로 올린 뒤 새로 컴파일할 묶음이 생겼다.
    bool changed_ = false;
    bool published_ = false;
    bool reported_ = false;
};

} // namespace rocks::editor
