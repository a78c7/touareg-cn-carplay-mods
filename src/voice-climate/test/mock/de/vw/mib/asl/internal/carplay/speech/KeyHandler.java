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
        if (!properties.isConnected() || speech == null) return;
        if (!speech.isCarplayActive()) speech.PrewarmSiri();
    }

    public void onReleased(int keyId) {
        if (!properties.isConnected() || speech == null) return;
        if (speech.isCarplayActive()) speech.StopSiri();
    }

    public void onLongPressed(int keyId) {
        if (!properties.isConnected() || speech == null) return;
        if (!speech.isCarplayActive()) speech.readActivationState();
    }

    public void onLongReleased(int keyId) {}
    public void onUltraLongPressed(int keyId) {}
    public void onMultiPressed(int keyId) {}
}
