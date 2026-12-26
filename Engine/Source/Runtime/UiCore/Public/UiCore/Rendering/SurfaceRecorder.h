#pragma once

#include <Core/Memory/UniquePtr.h>
#include <UiCore/Element.h>
#include <UiCore/Rendering/UiRenderer.h>
#include <UiCore/WidgetSurface.h>

namespace rocks::ui {

// 그리기 대상 하나(창·오프스크린)의 Element 트리에서 보관 표면·post buffer·viewport를 찾아, 대상
// 앞에 그릴 pass를 draw buffer에 쌓는다(Docs/Design/UiToolkit 18.3절, UE SRetainerWidget의
// FWidgetRenderer 갱신과 SViewport 그리기). 그래픽 타입이 없고 게임 lane에서만 쓴다.
//
// - 트리를 자식 먼저 순회하므로 pass는 안쪽 표면부터 쌓인다(RetainedPanel 안 viewport의 장면 pass가
//   보관 pass보다 앞).
// - 표면의 렌더 타깃(보관·viewport·post buffer)은 이 객체가 UiRenderer로 만들고 크기를 바꾸며, 표면
//   Element에 id를 알린다(SetManagedSurface·SetPostBuffer). 트리에서 떨어진 표면의 타깃은 다음
//   Record나 소멸 때 돌려준다.
// - 보관 표면·흐림·post buffer 타깃은 대상과 같은 공간에서 섞는다(생성자의 blendSpace, 53.8절 3항).
//   3D 장면을 담는 표면은 장면이 선형 값을 내므로 늘 Linear다.
// - 보관 표면 내용은 다시 그릴 때만 pass를 쌓는다(바뀌지 않으면 지난 내용을 그대로 쓴다).
//
// 사용 예(대상 하나, 매 프레임):
//   auto changed = recorder.Record(root, frame, width, height, buffer);   // 표면 pass
//   // 바깥 보관 표면 안쪽만 바뀐 프레임은 changed가 false여도 pass가 쌓인다. 표면 상태는 이미
//   // 갱신됐으므로 그 pass를 버리면 타깃 내용이 비게 된다 — 쌓인 pass가 있으면 대상과 함께 그린다.
//   if (changed.Value() || windowDirty || buffer.PendingPassCount() > 0) {
//       buffer.AddWindow(surface, width, height, background, windowBatch);  // pass를 닫는다
//   }
//
// 수명: renderer는 이 객체보다 오래 산다. 쌓인 pass의 DrawBatch는 이 객체가 소유하므로
// DrawWindows가 끝날 때까지 이 객체를 부수거나 다시 Record하지 않는다.
class ROCKS_UICORE_API SurfaceRecorder {
public:
    // blendSpace는 이 트리를 그리는 대상의 혼합 공간이다(창·캡처 Gamma, 월드 위젯 Linear). 대상과
    // 다르면 표면을 거친 반투명 색이 바로 그린 것과 달라진다.
    SurfaceRecorder(Allocator& allocator, UiRenderer& renderer,
                    UiTargetBlendSpace blendSpace = UiTargetBlendSpace::Gamma) noexcept;
    ~SurfaceRecorder() noexcept;

    SurfaceRecorder(const SurfaceRecorder&) = delete;
    SurfaceRecorder& operator=(const SurfaceRecorder&) = delete;

    // 보관 표면 내용의 SVG brush를 풀 resolver다(Docs/Design/UiToolkit 17.2절). resolver는 이
    // 객체보다 오래 산다. nullptr이면 보관 표면 안의 벡터 brush는 그리지 않는다.
    void SetVectorImages(VectorImageResolver* resolver) noexcept;

    // 대상 수준(감싸는 보관 표면 없음) post buffer 채널의 렌더 타깃이다.
    UiTextureId GetPostBuffer(uint32 channel) const noexcept;

    // root 트리의 표면을 갱신하고 pass를 buffer에 쌓는다. true면 대상도 다시 그려야 한다(감싸는
    // 보관 표면 없는 표면이 바뀌었다). width·height는 대상 크기다(감싸는 보관 표면 없는 post buffer
    // 크기). 쌓인 pass는 버리지 말고 대상과 함께 그린다(위 사용 예). 실패하면 그때까지 쌓은 pass가
    // buffer에 남으므로 호출자가 DiscardPending한다(그 프레임의 표면 상태는 정해지지 않는다).
    Result<bool> Record(const SharedPtr<Element>& root, uint64 frame, uint32 width, uint32 height,
                        UiDrawBuffer& buffer) noexcept;

    // 다음 Record에서 보관 표면을 모두 다시 캡처하게 한다. Record가 성공한 뒤 호출자가 쌓인 pass를
    // DiscardPending으로 버렸으면 부른다(버린 pass의 타깃은 비어 있는데 요소는 캡처했다고 안다).
    // Record가 실패하면 스스로 부른다.
    void InvalidateCaptures() noexcept;

    // UI 기록은 그대로인데 화면이 바뀌는 내용을 담은 표면을 다음 Record에서 다시 캡처하게 한다:
    // UI 밖에서 다시 그려진 텍스처(UiRenderer::TextureContentRevision — 외부 장면 등)와,
    // materialsChanged면 머티리얼로 그린 상자다. 내용 변화를 따르는 표면(그림자 마스크,
    // OffscreenLayer 무효화 규칙)만 고른다. 위상만 쓰는 레이어는 자기 차례를 기다린다. 렌더러가 앞
    // 프레임의 대상을 그리지 못하고 버렸으면(UiRenderer::DroppedTargetCount) 모든 보관 표면을 다시
    // 캡처한다. 다시 그린 것도 계속 버려지면 다음 시도까지 두는 호출 수를 배로 늘린다(늘 실패하는
    // 대상이 쉬는 앱을 계속 돌리지 않게). Record 바로 앞에 한 번 부른다.
    //   materialsChanged: 이번에 값이 바뀐 머티리얼이
    //   있는지(UiRenderer::HasPendingMaterialUpdates).
    // 반환: 버려진 대상 때문에 다시 그리는 차례인지다. 바뀔 때만 자기 대상을 그리는 호출자는 true면
    //   그 대상도 다시 그린다(버려진 것이 그 대상일 수 있다).
    bool CaptureChangedContent(bool materialsChanged) noexcept;
    // 글리프·아이콘 올리기로 오른 내용 revision을 지난 것으로 친다(UI 밖 변경이 아니다).
    // beforeUpload는 올리기 전 UiRenderer::TextureContentRevision()이다.
    void AdvanceTextureContentSeen(uint64 beforeUpload) noexcept;

    // 렌더러가 대상을 버린 뒤 아직 다시 캡처하지 않았는지다(다음 CaptureChangedContent가 다시
    // 그리거나 그 차례를 기다린다). 바뀔 때만 기록하는 호출자가 다시 기록할지 정할 때 묻는다.
    bool HasDroppedTargets() const noexcept;
    // 바뀔 때만 기록하는 호출자가 이번 프레임을 기록하지 않고 넘긴다. 버려진 대상을 다시 그린 뒤의
    // 기다림도 프레임을 따라 줄어, 오래 쉰 뒤 버려진 대상을 늦추지 않고 다시 그린다. 그 프레임에는
    // CaptureChangedContent를 부르지 않는다.
    void SkipCapture() noexcept;

    // 이 객체가 가진 렌더 타깃 수다(시험·누수 확인).
    usize RenderTargetCount() const noexcept;
    // 마지막 Record가 다시 그린 보관 표면 수다(UI 통계 — 53.10.4절).
    usize LastCaptureCount() const noexcept;

private:
    struct PostBufferGroup;
    struct Entry;

    // 버려진 대상을 다시 그릴 차례인지다. CaptureChangedContent마다 한 번 부른다.
    bool AdvanceDroppedTargets() noexcept;
    // 기다리는 중이면 한 프레임 줄인다. 기다림이 끝나고 그사이 버려진 대상이 없으면 다음 기다림을
    // 처음 길이로 되돌린다. 반환: 기다림이 끝났고 버려진 대상이 있는지다.
    bool AdvanceDroppedHold() noexcept;
    // maskOwner는 가장 가까운 조상 마스크 표면(내용을 대신하지 않는 보관 표면 — 45.6절 2항)이다.
    Result<void> Discover(const SharedPtr<Element>& node,
                          const SharedPtr<Element>& enclosingRetainer,
                          const SharedPtr<Element>& maskOwner) noexcept;
    Result<bool> Update(Entry& entry, uint64 frame, uint32 width, uint32 height,
                        UiDrawBuffer& buffer) noexcept;
    Result<UiTextureId> PrepareTarget(UiTextureId current, uint32 currentWidth,
                                      uint32 currentHeight, uint32 width, uint32 height,
                                      UiTextureSampling sampling,
                                      UiTargetBlendSpace blendSpace) noexcept;
    void ReleaseTarget(Entry& entry) noexcept;
    // element의 표면 항목이다. 없으면 nullptr다.
    Entry* FindEntry(const Element* element) const noexcept;
    // entry가 pass를 쌓은 뒤, 그 텍스처를 담는 바깥 표면(마스크, 안쪽을 따라 캡처하는 보관 표면)도
    // 이번에 다시 캡처하게 한다.
    void NotifyOuterSurfaces(const Entry& entry) noexcept;
    // 지금 트리의 어느 요소도 요청하지 않는 post buffer 타깃을 놓는다.
    void ReleaseUnusedPostBuffers() noexcept;
    // entry를 감싸는 보관 표면이 이번 프레임에 다시 캡처하는지다(없으면 true).
    bool EnclosingCaptures(const Entry& entry, uint64 frame) const noexcept;

    Allocator& allocator_;
    UiRenderer& renderer_;
    const UiTargetBlendSpace blendSpace_;
    UniquePtr<PostBufferGroup> postBuffers_;
    Array<UniquePtr<Entry>> entries_;
    Array<Entry*> order_;
    WeakPtr<Element> root_;
    uint64 revision_ = 0;
    usize captures_ = 0;
    // 마지막 CaptureChangedContent가 본 텍스처 내용 revision이다.
    uint64 textureContentSeen_ = 0;
    // 마지막으로 본 UiRenderer::DroppedTargetCount다.
    uint64 droppedTargetsSeen_ = 0;
    // 버려진 수를 다시 볼 때까지 남은 프레임 수와, 다음에 다시 그린 뒤 둘 프레임 수다.
    uint32 droppedHold_ = 0;
    uint32 droppedNextHold_ = 0;
    // 이번 Record의 프레임 시각이다.
    FrameTime time_{};
    VectorImageResolver* vectorImages_ = nullptr;
};

} // namespace rocks::ui
