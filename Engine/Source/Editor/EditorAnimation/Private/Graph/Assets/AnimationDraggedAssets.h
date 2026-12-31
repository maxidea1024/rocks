#pragma once

#include <AnimationGraphTools/AnimationGraphAssetEdits.h>
#include <AnimationGraphTools/AnimationGraphSignature.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>

namespace rocks {

class AnimationDocumentNodeRegistry;
class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class AnimationGraphSignatures;
class AssetDragOperation;
struct AssetDragItem;

// 끄는 에셋 하나다.
struct AnimationDraggedAsset {
    explicit AnimationDraggedAsset(Allocator& allocator) noexcept
        : name(allocator), signature(allocator) {
    }

    AnimationDroppedKind kind = AnimationDroppedKind::Other;
    AssetId asset{};
    TypeId type{};
    String name;
    // 클립은 놓을 때만 읽는다.
    bool loop = true;
    bool isComposition = false;
    // kind가 Graph면 적용한 서명이다.
    AnimationGraphSignature signature;
};

// 그래프 창으로 끌어 온 에셋들이다(Docs/Design/AnimationGraph 27.2.1절). 끌기를 처음 볼 때 한 번
// 읽는다: 종류와 이름, 블렌드가 메시 공간 가산인지, 그래프의 서명. 블렌드와 그래프는 그때 연다.
//
// 사용 예:
//   dragged.Read({.packages = &packages, ...}, *drag, AnimationDraggedAssets::Purpose::Judge);
//   if (dragged.Refusal().IsEmpty()) {
//       Array<AnimationDroppedAsset> assets(allocator);
//       auto collected = dragged.Collect(assets);
//   }
//
// UI 스레드 전용이다.
class AnimationDraggedAssets final {
public:
    struct Sources {
        EditorPackageSet* packages = nullptr;
        const AnimationDocumentNodeRegistry* nodes = nullptr;
        const AnimationGraphSignatures* signatures = nullptr;
        // 놓을 그래프다.
        AssetId graph{};
    };

    enum class Purpose : uint8 {
        // 끄는 동안의 판정이다. 클립은 열지 않는다.
        Judge,
        // 놓는 순간이다. 새 재생 노드에 옮길 값을 읽으려고 클립도 연다.
        Drop
    };

    explicit AnimationDraggedAssets(Allocator& allocator) noexcept
        : allocator_(allocator), items_(allocator) {
    }

    AnimationDraggedAssets(const AnimationDraggedAssets&) = delete;
    AnimationDraggedAssets& operator=(const AnimationDraggedAssets&) = delete;

    // 앞에 읽은 것을 버리고 drag의 항목을 읽는다. 놓을 수 없는 것이 있으면 Refusal이 까닭이다.
    void Read(const Sources& sources, const AssetDragOperation& drag, Purpose purpose) noexcept;
    void Clear() noexcept;

    // 어디에도 놓을 수 없는 까닭이다. 없으면 빈 Text다.
    const Text& Refusal() const noexcept {
        return refusal_;
    }

    // 끈 순서다. Refusal이 있으면 다 있지 않다.
    Span<const AnimationDraggedAsset> Items() const noexcept {
        return items_.View();
    }

    // 문서의 편집에 줄 모양으로 out 끝에 더한다. out은 이 객체의 글과 서명을 빌린다. 다음
    // Read까지다. 오류: 할당 실패.
    Result<void> Collect(Array<AnimationDroppedAsset>& out) const noexcept;

private:
    // 읽을 수 없으면 refusal_을 채우고 성공이다. 오류: 할당 실패.
    Result<void> ReadItem(const Sources& sources, const AssetDragItem& dragged,
                          Purpose purpose) noexcept;
    Result<void> OpenItem(const Sources& sources, Purpose purpose,
                          AnimationDraggedAsset& item) noexcept;

    Allocator& allocator_;
    Array<AnimationDraggedAsset> items_;
    Text refusal_{};
};

// blend의 표본이 메시 공간 가산 클립인지다. 표본이 없으면 거짓이다. blend가 닫혀 있으면 연다.
// 블렌드를 읽을 수 없으면 비어 있다.
Optional<bool> IsMeshAdditiveBlend(EditorPackageSet& packages, AssetId blend) noexcept;

} // namespace rocks::editor
