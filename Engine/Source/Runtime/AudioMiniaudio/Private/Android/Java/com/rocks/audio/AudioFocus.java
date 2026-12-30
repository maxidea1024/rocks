package com.rocks.audio;

import android.content.Context;
import android.media.AudioAttributes;
import android.media.AudioFocusRequest;
import android.media.AudioManager;

/**
 * Android 오디오 포커스다(Docs/Design/AudioSystem 3.62.6절). 포커스가 바뀐 것을 듣는
 * OnAudioFocusChangeListener가 Java 인터페이스라 native 코드만으로는 구현할 수 없다.
 *
 * 만드는 곳은 AudioMiniaudio의 Private/Android/MiniaudioAudioFocus.cpp다. 이름과 시그니처를 바꾸면 그
 * 파일도 바꾼다. 모든 함수는 UI 스레드에서 불린다.
 */
public final class AudioFocus implements AudioManager.OnAudioFocusChangeListener {
    private final AudioManager manager;
    private final AudioFocusRequest request;

    public AudioFocus(Context context) {
        manager = (AudioManager) context.getSystemService(Context.AUDIO_SERVICE);
        // 줄이기(duck)는 Android 8부터 OS가 스스로 한다. 통화 중에 요청하면 거절 대신 나중에 받는다.
        request = new AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN)
                .setAudioAttributes(new AudioAttributes.Builder()
                        .setUsage(AudioAttributes.USAGE_GAME)
                        .setContentType(AudioAttributes.CONTENT_TYPE_UNKNOWN)
                        .build())
                .setAcceptsDelayedFocusGain(true)
                .setOnAudioFocusChangeListener(this)
                .build();
    }

    /** 포커스를 요청하고 AudioManager.AUDIOFOCUS_REQUEST_* 값을 돌려준다. */
    public int acquire() {
        return manager.requestAudioFocus(request);
    }

    /** 포커스를 놓는다. 갖고 있지 않으면 아무 일도 없다. */
    public void release() {
        manager.abandonAudioFocusRequest(request);
    }

    @Override
    public void onAudioFocusChange(int change) {
        nativeOnFocusChange(change);
    }

    private static native void nativeOnFocusChange(int change);
}
