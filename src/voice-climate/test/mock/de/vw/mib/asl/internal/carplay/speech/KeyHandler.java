package de.vw.mib.asl.internal.carplay.speech;

import de.vw.mib.asl.api.system.KeyListener;
import de.vw.mib.asl.internal.carplay.common.CarPlayGlobalProperies;

public final class KeyHandler implements KeyListener {
    private final CarPlayGlobalProperies properties;
    private final SpeechApplicant speech;

    public KeyHandler(CarPlayGlobalProperies props, SpeechApplicant speech) {
        this.properties = props;
        this.speech = speech;
    }

    public void onPressed(int keyId) {
        if (speech != null) speech.setWasSiriStart(false);
        if (!properties.isConnected() || speech == null) return;
        if (!speech.isCarplayActive()) {
            speech.PrewarmSiri();
        } else {
            speech.pressWhileActiveCount++;
        }
    }

    public void onReleased(int keyId) {
        if (!properties.isConnected() || speech == null) return;
        if (speech.isCarplayActive()) {
            speech.StopSiri();
            // 模拟第二次主动按松后 iPhone 端结束本次 Siri 对话
            speech.siriActive = false;
        }
    }

    public void onLongPressed(int keyId) {
        if (!properties.isConnected() || speech == null) return;
        if (!speech.isCarplayActive()) speech.readActivationState();
    }

    public void onLongReleased(int keyId) {
        if (!properties.isConnected() || speech == null) return;
        if (speech.isCarplayActive() || speech.wasSiriStart()) {
            speech.longReleasedCount++;
            speech.StopSiri();
        }
    }
    public void onUltraLongPressed(int keyId) {}
    public void onMultiPressed(int keyId) {}
}
