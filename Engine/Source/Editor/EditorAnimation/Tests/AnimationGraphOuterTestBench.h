#pragma once

#include "../Private/Graph/Preview/AnimationGraphOuterState.h"
#include "../Private/Graph/Preview/AnimationGraphPreviewMessage.h"
#include "../Private/Graph/Preview/AnimationGraphPreviewOuter.h"
#include "../Private/Graph/Preview/AnimationGraphPreviewPart.h"
#include "AnimationGraphLayerTestBench.h"

#include <Base/InitializerList.h>

// 창의 그래프를 다른 그래프의 Layer에 끼워 보는 시험의 장면이다(Docs/Design/AnimationGraph 27.5절).
// 창의 그래프는 Aim이고 바깥 그래프는 Hero다.
namespace rocks::editor::animation_graph_editor_test_support {

struct OuterBench : LayerBench {
    static constexpr StringView AimPath = "/Game/Aim";
    static constexpr StringView HeroPath = "/Game/Hero";
    static constexpr StringView MiddlePath = "/Game/Middle";
    static constexpr StringView InnerLayerName = "Deep";
    static constexpr StringView OwnLayerName = "In";
    // 둘째 노드는 첫 노드와 겹치지 않는 자리에 둔다.
    static constexpr Vec2 SecondSpot{-300, 600};

    // 파라미터 parameter와, 기본 그래프가 graph인 Layer 노드들이 있는 그래프를 저장한다. 결과에는
    // 마지막 Layer가 이어진다. 실패하면 null이다.
    template <class... Layers>
    AssetId MakeOuter(StringView path, StringView parameter, AssetId graph,
                      const Layers&... names) noexcept {
        if (!OpenMembers(path) || AddParameter(parameter) == NoAnimationGraphMemberKey) {
            return {};
        }

        if (sizeof...(names) == 0 && AddClip(WalkId) == Guid{}) {
            return {};
        }

        Vec2 at = NodeSpot;
        const auto add = [&](StringView name) noexcept {
            const Guid node = Add("Layer", at);
            at = SecondSpot;
            return SetLayer(node, name, graph) &&
                   Connect(node, "/Pose", FindNode(AnimationOutputNodeKey), "Result");
        };
        if (!(add(names) && ...) || !Save() || !Settle()) {
            return {};
        }

        const AssetId made = graphAsset;
        CloseContent();
        return made;
    }

    // Hero의 Layer "Upper"는 기본이 Middle이고, Middle의 Layer "Deep"은 기본이 Idle이다. 창의
    // Aim에는 파라미터 Recoil과 클립 하나가 있다. 메시는 로드했다.
    bool OpenAim() noexcept {
        if (!ready || !MakePreviewMeshes(assets)) {
            return false;
        }

        idle = MakeGraph(IdlePath, "Speed");
        rifle = MakeGraph(RiflePath, "Recoil");
        middle = idle.IsNull() ? AssetId{} : MakeOuter(MiddlePath, "Lean", idle, InnerLayerName);
        hero = middle.IsNull() ? AssetId{} : MakeOuter(HeroPath, "Mood", middle, LayerName);
        if (hero.IsNull() || rifle.IsNull() || !OpenMembers(AimPath) || !Watch() ||
            AddParameter("Recoil") == NoAnimationGraphMemberKey) {
            return false;
        }

        clip = AddClip(WalkId);
        return !(clip == Guid{}) && Save() && Settle() && LoadMesh();
    }

    const AnimationGraphPreviewOuter& Outer() const noexcept {
        return Preview().Outer();
    }

    bool ChooseOuter(AssetId graph) noexcept {
        Preview().ChooseOuterGraph(graph);
        return Settle() && Step(0.0) && Step(0.0);
    }

    bool ChooseOuterLayer(StringView path) noexcept {
        Preview().ChooseOuterLayer(DocumentName(path));
        return Settle() && Step(0.0) && Step(0.0);
    }

    Name DocumentName(StringView text) noexcept {
        const auto name = assets.env.names.TryIntern(text);
        CHECK(name);
        return name ? name.Value() : Name{};
    }

    // Outer().Layers()가 차례까지 expected와 같은지다.
    template <class... Names>
    bool HasLayers(const Names&... expected) noexcept {
        const Span<const Name> layers = Outer().Layers();
        [[maybe_unused]] usize index = 0;
        return layers.Size() == sizeof...(Names) &&
               (animation_edits_test_support::ShowsAs(Preview().NameText(layers[index++]),
                                                      expected) &&
                ...);
    }

    bool HasOuterLayer(StringView expected) noexcept {
        return animation_edits_test_support::ShowsAs(Preview().NameText(Outer().Layer()), expected);
    }

    // 창의 그래프를 지금 문서대로 컴파일한 자료다. 미리 보기가 끼운 에셋의 것이다.
    SharedPtr<const AnimationGraphShared> MakeOwn() noexcept {
        const auto data = MakeData(graphAsset);
        if (data) {
            // 방금 만든 자료라 아직 아무도 읽지 않는다.
            const_cast<AnimationGraphShared&>(*data).asset = Sent(Preview().OuterPath());
        }

        return data;
    }

    // 바깥 그래프의 로드가 끝났다.
    bool LoadOuter() noexcept {
        return Load(MakeData(Preview().PlayedAsset())) && Step();
    }

    // Hero의 layer에서 창의 그래프가 돈다.
    bool PlayInside(StringView layer) noexcept {
        return ChooseOuter(hero) && ChooseOuterLayer(layer) && LoadOuter() &&
               LoadLayer(layer, MakeOwn()) && Settle();
    }

    // 창의 그래프에 기본이 idle인 Layer "In"을 두고 저장한다.
    bool AddOwnLayer() noexcept {
        layer = AddLayer(OwnLayerName, idle);
        return !(layer == Guid{}) && Save() && Settle() && Step(0.0);
    }

    AssetId middle{};
    AssetId hero{};
};

} // namespace rocks::editor::animation_graph_editor_test_support
